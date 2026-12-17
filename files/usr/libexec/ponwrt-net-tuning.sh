#!/bin/sh
# PonWrt (Airoha AN7581) 单一网络调优配置源（对齐 Telegram 原版 + Honk/IPTV 兼容）

# 若无线接口未开启 AP 隔离与 M2U，同步关闭网桥端口 m2u 与 hairpin，消除 mDNS/组播双份空口回环
tune_wlan_brport() {
    local dev="$1" brif iso_sysfs iso_hostapd
    brif="/sys/devices/virtual/net/br-lan/brif/$dev"
    [ -d "$brif" ] || return 0
    iso_sysfs=$(cat "$brif/isolated" 2>/dev/null || echo 0)
    [ "$iso_sysfs" = "1" ] && return 0
    # 若 hostapd 已为该 BSS 开启 ap_isolate / multicast_to_unicast / proxy_arp，保留 hairpin
    iso_hostapd=$(awk -v bss="$dev" '
        $0 ~ "^(interface|bss)=" bss "$" { found=1; next }
        /^(interface|bss)=/ { found=0 }
        found && /^(ap_isolate|multicast_to_unicast|proxy_arp)=1$/ { print "1"; exit }
    ' /var/run/hostapd-*.conf 2>/dev/null)
    [ "$iso_hostapd" = "1" ] && return 0
    [ -w "$brif/multicast_to_unicast" ] && echo 0 > "$brif/multicast_to_unicast" 2>/dev/null || true
    [ -w "$brif/hairpin_mode" ] && echo 0 > "$brif/hairpin_mode" 2>/dev/null || true
}

tune_netdev() {
    local dev="$1" q eth_port wlan_port
    [ -n "$dev" ] && [ -d "/sys/class/net/$dev" ] || return 0

    case "$dev" in
        eth0|pon0|lan1|lan2|lan3|lan4|phy0-ap0|pppoe-wan|dae0|pon0.*|br-iptv|tailscale0|br-lan)
            # 其余接口保持关闭软件 RPS，避免跨核分发破坏 NPU/WED/PPE 缓存亲和性
            for q in /sys/class/net/"$dev"/queues/rx-*; do
                [ -f "$q/rps_cpus" ] && echo "0" > "$q/rps_cpus" 2>/dev/null || true
                [ -f "$q/rps_flow_cnt" ] && echo 0 > "$q/rps_flow_cnt" 2>/dev/null || true
            done
            ;;
        phy1-ap0)
            # 5GHz NPU RX 独占 CPU2，对未硬件卸载至本机/代理的软包启用 RPS/RFS 分摊至 CPU0/CPU1，释放单核瓶颈
            for q in /sys/class/net/"$dev"/queues/rx-*; do
                [ -f "$q/rps_cpus" ] && echo "3" > "$q/rps_cpus" 2>/dev/null || true
                [ -f "$q/rps_flow_cnt" ] && echo 4096 > "$q/rps_flow_cnt" 2>/dev/null || true
            done
            ;;
    esac

    case "$dev" in
        eth0|pon0|lan1|lan2|lan3|lan4)
            # 恢复有线端口默认 multicast_router=1，避免配合 br-lan snooping 触发硬件组播异常老化
            [ -w "/sys/devices/virtual/net/br-lan/brif/$dev/multicast_router" ] && \
                echo 1 > "/sys/devices/virtual/net/br-lan/brif/$dev/multicast_router" 2>/dev/null || true
            if [ "$dev" = "pon0" ]; then
                # 关闭 pon0 GRO，避免 nf_flow_table PPPoE IPv6 直发路径因超长聚合包触发重传/拖动转圈（不影响 PPE 硬件线速转发）
                ethtool -K pon0 gro off 2>/dev/null || true
            elif [ "$dev" = "eth0" ]; then
                # 关闭 eth0 (GDM1/MT7530 STAG) 硬件 RX 校验卸载并转交内核软件校验，消除 GDM_TCP_CKSUM_MASK 误杀合法 LAN TCP 帧导致的 1s/3s 重传闭环
                ethtool -K eth0 rx off 2>/dev/null || true
            fi
            ;;
        phy*-ap*)
            tune_wlan_brport "$dev"
            ;;
        br-lan)
            # 禁用家用内网桥 IGMP/MLD Snooping 与 Querier（IPTV 已独立隔离在 br-iptv），确保 mDNS (224.0.0.251/ff02::fb) 全端口直通
            echo 0x4000 > /sys/devices/virtual/net/br-lan/bridge/group_fwd_mask 2>/dev/null || true
            echo 0 > /sys/devices/virtual/net/br-lan/bridge/multicast_snooping 2>/dev/null || true
            echo 0 > /sys/devices/virtual/net/br-lan/bridge/multicast_querier 2>/dev/null || true
            for eth_port in /sys/devices/virtual/net/br-lan/brif/lan* /sys/devices/virtual/net/br-lan/brif/eth*; do
                [ -w "$eth_port/multicast_router" ] && echo 1 > "$eth_port/multicast_router" 2>/dev/null || true
            done
            for wlan_port in /sys/devices/virtual/net/br-lan/brif/phy*-ap*; do
                [ -d "$wlan_port" ] && tune_wlan_brport "$(basename "$wlan_port")"
            done
            ;;
        tailscale0)
            ethtool -K tailscale0 rx-udp-gro-forwarding on rx-gro-list off 2>/dev/null || true
            ;;
    esac
}

if [ "$1" = "netdev" ] && [ -n "$2" ]; then
    sysctl -w net.core.rps_sock_flow_entries=4096 >/dev/null 2>&1 || true
    tune_netdev "$2"
    exit 0
fi

# 1. 硬中断分核：四核零冲突排布，避免 5GHz NPU RX 与 mt76-tx 抢占 CPU3
#    - 有 Wi-Fi 机型: CPU0: mt7915e(WED1) + 2.4G NPU RX + PON; CPU1: airoha_eth.0 + airoha_eth.4;
#                    CPU2: 5GHz NPU RX 独占;                  CPU3: mt76-tx 独占 (mt7916-cpu-affinity.sh)
#    - 无 Wi-Fi 机型: CPU0: PON; CPU1: airoha_eth.0(LAN); CPU2: airoha_eth.4(WAN)
pin_irq() {
    local irq_num
    irq_num=$(awk -v name="$1" '$NF == name { gsub(":", "", $1); print $1; exit }' /proc/interrupts)
    [ -n "$irq_num" ] && [ -w "/proc/irq/$irq_num/smp_affinity_list" ] && \
        echo "$2" > "/proc/irq/$irq_num/smp_affinity_list" 2>/dev/null || true
}
has_wlan_hw() {
    local bname="" p
    [ -r /tmp/sysinfo/board_name ] && read -r bname < /tmp/sysinfo/board_name 2>/dev/null || true
    case "$bname" in
        fiberhome,hg5585f-*|znxt,zn515xg-d|h3c,hm2004-du|fiberhome,an4475-g2)
            return 0
            ;;
    esac
    for p in /sys/class/ieee80211/phy*; do
        [ -e "$p" ] && return 0
    done
    grep -qE 'mt7915|mt7996' /proc/interrupts 2>/dev/null
}
pin_irq "airoha_eth.0" 1
if has_wlan_hw; then
    pin_irq "airoha_eth.4" 1
else
    pin_irq "airoha_eth.4" 2
fi
pin_irq "mt7915e" 0
pin_irq "1fb64000.ethernet" 0
pin_irq "airoha-xpon-phy" 0

npu_idx=0
for irq_num in $(awk '$NF == "mt7915-npu-rx" { gsub(":", "", $1); print $1 }' /proc/interrupts); do
    if [ "$npu_idx" -eq 0 ]; then
        [ -w "/proc/irq/$irq_num/smp_affinity_list" ] && echo 0 > "/proc/irq/$irq_num/smp_affinity_list" 2>/dev/null || true
    elif [ "$npu_idx" -eq 1 ]; then
        [ -w "/proc/irq/$irq_num/smp_affinity_list" ] && echo 2 > "/proc/irq/$irq_num/smp_affinity_list" 2>/dev/null || true
    fi
    npu_idx=$((npu_idx + 1))
done

# 2. 对齐 Telegram 原版 MT7916 四核分离：mt76-tx -> CPU3，6 路 napi/phy0-0 -> CPU0/1/2
[ -x /usr/libexec/mt7916-cpu-affinity.sh ] && /usr/libexec/mt7916-cpu-affinity.sh || true

# 3. 加载统一 sysctl 并执行全部现存网卡参数调优
sysctl -p /etc/sysctl.d/99-ponwrt-optimized.conf >/dev/null 2>&1 || true
sysctl -w net.core.rps_sock_flow_entries=4096 >/dev/null 2>&1 || true
for d in /sys/class/net/*; do
    tune_netdev "$(basename "$d")"
done

# 4. CPU performance、光猫进程 OOM 免疫及 cgroup 内存护栏
for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
    [ -w "$g" ] && echo performance > "$g" 2>/dev/null || true
done
for p in $(pgrep airoha-pond 2>/dev/null); do
    echo -1000 > "/proc/$p/oom_score_adj" 2>/dev/null || true
done
for p in $(pgrep hostapd 2>/dev/null); do
    echo -500 > "/proc/$p/oom_score_adj" 2>/dev/null || true
done
# 先确保 cgroup v2 memory 控制器已沿 services 层级逐级激活（避免 S95done 早于 S99honk 执行时写 memory.* 报错）
if grep -qsw memory /sys/fs/cgroup/cgroup.controllers 2>/dev/null; then
    mkdir -p /sys/fs/cgroup/services
    for cg in /sys/fs/cgroup /sys/fs/cgroup/services; do
        echo +memory > "$cg/cgroup.subtree_control" 2>/dev/null || true
    done
    if command -v tailscale >/dev/null 2>&1; then
        mkdir -p /sys/fs/cgroup/services/tailscale
        echo +memory > /sys/fs/cgroup/services/tailscale/cgroup.subtree_control 2>/dev/null || true
    fi
fi
# 若用户按需安装了 tailscale，仅施加软内存高水位 (40MiB) 并取消激进硬杀限制，兼顾低占用与远程接入稳定性
if command -v tailscale >/dev/null 2>&1; then
    if [ -d /sys/fs/cgroup/services/tailscale ]; then
        echo 41943040 > /sys/fs/cgroup/services/tailscale/memory.high 2>/dev/null || true
        echo max > /sys/fs/cgroup/services/tailscale/memory.max 2>/dev/null || true
        if [ -d /sys/fs/cgroup/services/tailscale/instance1 ]; then
            echo 41943040 > /sys/fs/cgroup/services/tailscale/instance1/memory.high 2>/dev/null || true
            echo max > /sys/fs/cgroup/services/tailscale/instance1/memory.max 2>/dev/null || true
        fi
    fi
    tailscale set --accept-routes=false 2>/dev/null || true
fi
if [ -d /sys/fs/cgroup/services/honk ]; then
    echo 201326592 > /sys/fs/cgroup/services/honk/memory.high 2>/dev/null || true
    echo 268435456 > /sys/fs/cgroup/services/honk/memory.max 2>/dev/null || true
    if [ -d /sys/fs/cgroup/services/honk/honk ]; then
        echo 201326592 > /sys/fs/cgroup/services/honk/honk/memory.high 2>/dev/null || true
        echo 268435456 > /sys/fs/cgroup/services/honk/honk/memory.max 2>/dev/null || true
    fi
fi
exit 0
