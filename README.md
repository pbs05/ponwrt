# PonWrt AN7581 增强版固件 (Linux 6.18)

简体中文 | [English](README_en.md)

[![GitHub Actions Build Status](https://img.shields.io/github/actions/workflow/status/wuziwei/ponwrt-AN7581/build-zn504.yml?branch=master&style=flat-square&logo=github)](https://github.com/wuziwei/ponwrt-AN7581/actions)
[![Latest Release](https://img.shields.io/github/v/release/wuziwei/ponwrt-AN7581?style=flat-square&logo=github)](https://github.com/wuziwei/ponwrt-AN7581/releases)
[![Target](https://img.shields.io/badge/SoC-Airoha%20AN7581-blue?style=flat-square)](https://github.com/wuziwei/ponwrt-AN7581)
[![Kernel](https://img.shields.io/badge/Kernel-Linux%206.18-informational?style=flat-square)](https://github.com/wuziwei/ponwrt-AN7581)
[![License](https://img.shields.io/badge/License-GPL--2.0-orange?style=flat-square)](LICENSE)

> [!IMPORTANT]
> **项目定位与测试范围声明**
> 本项目基于上游 [pbs05/ponwrt](https://github.com/pbs05/ponwrt)（ImmortalWrt / Linux `6.18`）定制增强。**所有调优与固件主要围绕 FiberHome HG5585F-CT（电信版）实机编译、调优与验证；其余 11 款 AN7581 PON 型号由多机型配置同批打包提供，均无实机测试。**
> 刷机前请务必自行备份原厂分区、Wi-Fi 校准（EEPROM）以及 PON / 宽带认证配置。

以下仅聚焦列出本项目相比上游 PonWrt 的核心差异与现已支持的全量型号。

---

## 一、支持的所有 AN7581 型号

每次 CI 编译基于 `CONFIG_TARGET_MULTI_PROFILE=y` 与独立 RootFS 自动生成全部 **12 款 AN7581 PON 机型镜像**，均同时包含 `-squashfs-sysupgrade.itb`（系统升级）、`-initramfs-recovery.itb`（U-Boot 恢复）、单文件 `.sha256`、`ponwrt-airoha-an7581.manifest` 及汇总 `sha256sums.txt`：

| 厂商 | 型号 | 镜像 Profile 前缀 | 硬件概况 | 测试状态 |
| :--- | :--- | :--- | :--- | :--- |
| **FiberHome** | **HG5585F-CT（电信版）** | `ponwrt-airoha-an7581-fiberhome_hg5585f-ct` | AN7581 + MT7916D Wi-Fi 6 + 2.5G + USB | **主力实机编译与验证** |
| **FiberHome** | HG5585F-CU（联通版） | `ponwrt-airoha-an7581-fiberhome_hg5585f-cu` | AN7581 + MT7916D Wi-Fi 6 + USB | 同批出包，无实机测试 |
| **FiberHome** | HG5382A | `ponwrt-airoha-an7581-fiberhome_hg5382a` | AN7581 + 2.5G 有线光猫 | 同批出包，无实机测试 |
| **FiberHome** | AN4475-G2 | `ponwrt-airoha-an7581-fiberhome_an4475-g2` | AN7581 + 10G xPON / FTTR 平台（注：未默认编入 MT7990 Wi-Fi 7 驱动） | 同批出包，无实机测试 |
| **ZNXT** | ZN504XG-D | `ponwrt-airoha-an7581-znxt_zn504xg-d` | AN7581 + EN8811H 2.5G 纯有线光猫 | 同批出包（当前以 HG5585F-CT 验证为主） |
| **ZNXT** | ZN515XG-D | `ponwrt-airoha-an7581-znxt_zn515xg-d` | AN7581 + MT7916D Wi-Fi 6 + 2.5G + USB | 同批出包，无实机测试 |
| **H3C** | HM2004-DU | `ponwrt-airoha-an7581-h3c_hm2004-du` | AN7581 + MT7916D Wi-Fi 6 + 2.5G + USB | 同批出包，无实机测试 |
| **Gemtek** | XG2010G | `ponwrt-airoha-an7581-gemtek_xg2010g` | AN7581 + 2.5G / 10G 有线光猫 | 同批出包，无实机测试 |
| **Nokia** | XG-040G-MD (UBI) | `ponwrt-airoha-an7581-nokia_xg-040g-md-ubi` | AN7581 + 2.5G + USB 光猫 | 同批出包，无实机测试 |
| **Nokia** | XG-040G-MD (UBI-USB-SFP) | `ponwrt-airoha-an7581-nokia_xg-040g-md-ubi-usb-sfp` | AN7581 + USB-SFP 变体 | 同批出包，无实机测试 |
| **Nokia** | XG-040G-TF (UBI) | `ponwrt-airoha-an7581-nokia_xg-040g-tf-ubi` | AN7581 有线光猫 | 同批出包，无实机测试 |
| **Unionman** | UNG00A | `ponwrt-airoha-an7581-unionman_ung00a` | AN7581 + 2.5G 有线光猫 | 同批出包，无实机测试 |

> [!NOTE]
> `configs/an7581.config` 刻意保持关闭了 3 款无 PON 的海外路由器（`quantum_q1000k-ubi`、`gemtek_w1700k-ubi`、`nokia_valyrian`）。

---

## 二、与上游 PonWrt 的核心差异

### 差异速览

| 模块 | 上游 `pbs05/ponwrt` 默认状态 | 本项目增强与修复 |
| :--- | :--- | :--- |
| **Wi-Fi 硬件卸载与稳定性** | 无 WED v1 TX + MT7916 98K NPU 双核快路径及自愈闭环，Rekey 易断流、SER 后 NPU 退役或 WED 卡死 | **WED v1 TX + 98K NPU 双核快路径 + 三防微补丁 + `138/139` Rekey/SER/L2 自愈 + `hostapd` OOM 保护 + 四核零撞核调度** |
| **XG-PON / OLT 兼容与参数防丢** | `O5` 稳态偶发 `RX MBI FIFO overrun` 断流（Issue #17）；升级易丢 `/etc/config/pon`；缺冷机激光防抖 | **`patches/05` 自动 `restart_mac` 自愈 + EN7572 冷机防抖 + Web LOID 补零/Wire Bytes + 升级自动防丢** |
| **以太网、PPE 双栈卸载与底层稳定** | `eth0` 存在 RXCSUM 误杀丢包；缺 E2 芯片校准与 2.5G HSGMII 失锁恢复；跨口 L2 漫游易撞表；PCI 关钟原子睡眠；仅走 `aes-generic` | **`952`+`eth0 rx off` 零丢包 + `609-03`/`745`/`746`/`998-07`/`998-08` + PR `#68/#74/#78/#140` + `fw4 005/006` + ARM64 NEON AES（剔除 EIP-93）** |
| **512MB 内存工程与透明代理** | 未集成 Honk eBPF/BTF；无 cgroup/jemalloc 精细治理，高负载易触发 ZRAM 换页抖动或常驻冗余组件吃内存 | **原生 `Honk` eBPF + 父/子 cgroup `high=max / max=288M` & jemalloc `narenas:1,tcache_max:4096` + `4MB` Socket / `swappiness=10` + 停空转 `ttyd`/删 `ovpn`/精简 Tailscale 核心（保留依赖）** |
| **IPTV 1302 与组播代理** | 无单线复用网桥 FDB 防翻转与 `br-iptv` 代理开箱支持 | **`patches/03` 关闭组播口学习 + BNG MAC 静态固化 + 预置 `br-iptv` & `rtp2httpd`（4MB UDP 缓冲）** |
| **LuCI 主题与运维观测** | 默认 Bootstrap 主题，缺 AN7581 NPU / HQoS / 三温与多核 CPU 遥测 | **默认 MaoFan `v1.3.0`（含 `maofan-stun` 与 `patches/06`）+ `Vantage`/`Footstrap` + NPU / 三温 / 4 核 CPU 看板** |
| **CI 构建流水线** | 独立 Release 构建，未聚合三合一构建缓存，全架构编译 host Rust 极慢且受 `ci-llvm` 404 影响 | **`.ccache` + `staging_dir/host*` + `tool*` 三合一缓存轮转 + Rust `download-ci-llvm=false` & `AArch64;X86` 裁剪（冷编提速 ~75%）+ 全 12 款镜像归档** |

### 1. Wi-Fi 6 硬件加速（WED v1 TX + 98K NPU RX）与长稳自愈
* **完整 98K NPU + WED v1 卸载栈**：引入内核补丁 `990–998`、`948` 与 `mt76` 补丁 `130–139`，默认启用 WED1 TX 卸载（`wed_enable=Y`、`wed_red_enable=Y`）与 MT7916 98K NPU 双核快路径 RX（`npu_enable=Y`、`npu_fast_flag=Y`），支持 HG5585F / ZN515XG-D / HM2004-DU（带 NPU 初始化失败平滑回退）并将 Non-Cacheable DMA 替换为逐描述符 Cacheable `GFP_DMA32` 页；上述 4 个开关均可在 `/etc/modules.d/mt7915e` 免重刷切换。
* **98K NPU 固件三防补齐与多核死锁加固**：内核 `948` 补丁开启 PSE Port 7 共享缓冲池（清零 `REG_FE_PSE_FC_CFG BIT(23)`）；`package/firmware/airoha-en7581-mt7916-npu-firmware/patch_tdma_lock.py` 为 98K 固件注入 `lock_id=10` 硬件互斥锁、持锁后 `fence iorw, iorw`、`0x5B50` 原地 `tdma_length_guard` 与 `pkt_idx`/`len` 边界检查，与上游 PR #140 工具链产物逐比特一致。
* **Rekey 不清 BA 窗口与 L1/L2 SER 全链路自愈**：
  * `139` 补丁新增 `mt7915_npu_is_98k()` 判定，修复周期性 GTK 密钥重协商（`SET_KEY`）清空 98K NPU BA 重排窗口导致的「Wi-Fi 满格假死/断流」，支持与硬件 RX BA 锁步同步并在客户端真正离开 `STA_ASSOC` 时安全清理；
  * `997`、`137`、`138` 补丁回移上游 `mt7915` SER / `PS_SYNC v2` 修复，保留 SER 期间 `MT_INT_MCU_CMD` 透传与 WDMA `RX_INFO{1,2,3}_PRERES`，修复 `mtk_wed_tx_ring_setup()` 误覆写环基址问题，取消 SER 永久置 `retired=true` 限制，并在 L2 全复位时串行停 WED、排空 98K PCIe 事务后再对称恢复；
  * `ponwrt-net-tuning.sh` 为 `hostapd` 设置 `oom_score_adj=-500` 防极端内存压力误杀；`99-custom-settings` 不再强制覆写用户无线配置，并自动清理旧版遗留的 `max_inactivity=60` 以恢复官方默认 `300s`。
* **免配置校准与四核零撞核中断亲和**：`10-mt7916-an-eeprom`（`START=08`）自动提取并校验 `factory` 校准，`mt7916-cpu-affinity.sh` 与 `ponwrt-net-tuning.sh` 实行 `board_name` 机型白名单隔离（不误伤其余型号），将 `mt7915e`+2.4G NPU+PON / `airoha_eth` / 5G NPU / `mt76-tx` 隔离至 CPU0–CPU3，并对 `phy1-ap0` 精准启用 `rps_cpus=3`。

### 2. XG-PON / EPON 链路自愈、OLT 兼容与参数防丢
* **XG-PON `O5` MBI Overrun 自愈（`patches/05`）**：针对上游 `openwrt-pon-drivers` Issue #17，在 `O5` 稳态下监控持续超过 5s 且累计 >= 10 次的 `RX MBI FIFO overrun` 自动执行 `restart_mac`（带 60s 冷却与 `xgpon_rx_overrun_recovery` 模块参数开关）。
* **OLT 认证与多厂商兼容增强（`patches/01`, `02`, `07`, `08`）**：集成 EN7572 激光冷启动采样防抖保护；LuCI 支持切换 24 字节 LOID 补零方向并直显 16 进制 Wire Bytes 报文；`patches/07` 保留 OLT 下发的全部 CTC OAM VLAN 实例（上限 32 条，解决多业务 VLAN 丢弃）；`patches/08` 补充华为 GPON/XG-PON OLT 私有 ME（`0xfff9`/`0xffb1`/`65330`/`65346`）与 `ANI-G` 实例 `1` 响应；同步补齐 Nokia XG-040G-MD `lan1` 默认 LED 规则与保配置升级迁移脚本。
* **认证参数自动守护**：内置 `/usr/sbin/backup-fiberhome-pon.sh` 与 `/usr/sbin/restore-fiberhome-pon.sh`，自动将 `/etc/config/pon`、Honk 及按需安装的 Tailscale 配置目录写入 `/etc/sysupgrade.conf` 白名单。

### 3. 以太网零丢包、PPE 双栈硬件流卸载与底层加固
* **`eth0` (`GDM1`) 丢包根治与多机型硬件底层修复**：
  * 补丁 `952` 打通 `airoha_eth` `NETIF_F_RXCSUM` 真开关（联动 `REG_GDM_FWD_CFG` 硬件校验掩码与软件回退），默认对挂接内置 MT7530 交换机的 `eth0` 执行 `ethtool -K eth0 rx off`，彻底消除 `GDM_TCP_CKSUM_MASK` 误杀合法 LAN TCP 帧（`pon0` 与 `lan1` 仍保持硬件校验卸载）；
  * 补丁 `953` 修复 `airoha_qdma_rx_process()` 在分片 RX 续描述符 `msg1 == 0` 时静默丢包的问题（保留 `922` 穿插 PON 控制帧优先级，仅在续片解析失败时复用 `q->skb->dev`）；
  * 底层稳定性补丁：`609-03` 修复 `en7581_pci_disable()` 在 CCF 原子上下文睡眠（`usleep_range` → `mdelay(2)`）；`745` 将 AN7581 PCS 手动 RX 校准扩展至 **E2 步进芯片**（消除冷启 RX 卡死）；`746` 在 MT7530 MDIO 扫描前预先释放子 PHY `reset-gpios`；`998-08` 为无出厂 MAC 分区（全 `0xff`）的裸板在同控制器多 GDM 间共享随机 OUI 前 3 字节，避免触发 `-EINVAL` 禁用硬件转发；
  * 合并上游精选补丁：`946-04`（PR #78 PSE 预留页显式写选择器）、`940-05`（PR #74 UDP GRO fraglist 保留 DSCP/ECN/TTL）、`998-05`/`998-06`（PR #68 PCS 错误传播与 2.5G HSGMII RX 失锁自动恢复），开启 `CONFIG_WATCHDOG_SYSFS=y` 配合 `procd` 看门狗补丁自动对齐 AN7581 28s 硬件上限，并默认开启 `pon0 gro off` 规避 PPPoE IPv6 聚合拖动卡顿。
* **双栈 PPE 硬件加速、漫游防撞表与重拨自愈**：通过 `931`、`932`、`991`、`996`、`997`、`998-01~03` 等内核补丁修复 WAN IPv6 PPPoE、双 PPE MTU/UPDMEM 同步、网桥从端口、上行 `IB2_FAST_PATH`、缓存流重绑定与 QDMA0 硬件 WRED；新增 **`998-07`** 跨入向口 L2 碰撞防护（10s 窗口内检测到同一 MAC 对从不同口切换——如 Wi-Fi 主路由与副 AP 漫游切换——时自动拆除冲突硬件 L2 子流回退软件桥，10s 后恢复硬件卸载）；默认开启 `flow_offloading=1`、`flow_offloading_hw=1`，保持 `fullcone=0` 与 `packet_steering=0` 确保稳定硬件直转；配合 `firewall4` `003`/`004`/`005`/`006` 补丁（排除 L3 TUN 与组播、sysfs `devtype` 回退、以太网/PPP 白名单、逐设备隔离防整表降级及 `macvlan` 下层口流表支持）与 `fw4-offload-check.sh` 热插拔校准脚本，确保 PPPoE 重拨后 `flowtable ft` 与 `flags offload` 持续生效。
* **剔除 EIP-93 负优化 + 开启 ARM64 NEON 位切片 AES**：关闭 `kmod-crypto-hw-eip93` 与 `cryptodev` 避免 DMA 刷脏和优先级倒挂，同时在 `target/linux/airoha/an7581/config-6.18` 开启 `CONFIG_CRYPTO_AES_ARM64` / `CONFIG_CRYPTO_AES_ARM64_BS` / `CONFIG_CRYPTO_AES_ARM64_NEON_BLK` 等主线 ARM64 NEON AES 加速（`prio=250/225/200` 全面替代 `aes-generic`），充分释放 4 核 Cortex-A53 `asimd` 算力。
* **多机型 USB 供电兜底**：内置 `kmod-regulator-userspace-consumer=y`，防止 Nokia XG-040G-MD 等使用 `regulator-output` 的机型在开机 ~34s 内核 regulator 清理阶段意外断电。
* **Honk eBPF、512MB 内存精细治理与轻量 VPN 依赖**：
  * 内核开启 `DEBUG_INFO_BTF`、`KPROBES`、`BPF_EVENTS`、`nfnetlink_queue`、`veth`，原生集成 `honk`、`luci-app-honk` 与 `/usr/libexec/honk-ppe-gate.sh`（按 mark 门控防止劫持流被 PPE 误接管）；
  * **512MB 内存工程优化**：在 `honk.init` 与 `ponwrt-net-tuning.sh` 中将 `honk` 父+子 cgroup 统一设为 `memory.high=max`、`memory.max=288 MiB`（彻底取消软限流引起的 ZRAM 换页抖动，同时保留硬 OOM 保险丝防拖垮整机），并将 `honk-core` jemalloc 参数收紧为 `narenas:1,tcache_max:4096`（抑制多线程内存碎片滞留与定时 reload 膨胀）；默认停用空转的 `ttyd` 开机自启（保留 LuCI 入口按需开启）、关闭闲置 `kmod-ovpn-backports`，并移除预装的 `tailscale` 核心与 LuCI（完整保留 `kmod-tun`/`ca-bundle`/`ip-full`/`nftables-json`、`firewall4` TUN 流表排除与 `tailscale0` 调优护栏，按需 `apk add tailscale` 即装即用）；
  * 预装 `ddns-scripts-cloudflare`、`zram-swap` (`lzo-rle`)；网络栈采用 `4MB`（`4194304`）Socket 缓冲上限（放行 `rtp2httpd` 4MB UDP 缓冲并抑制 4K 代理突发膨胀）、`vm.swappiness=10`、`bbr + fq_codel`、`netdev_max_backlog=4096`、`nf_conntrack_max=32768` + `nf_conntrack_tcp_be_liberal=1`、SSDP/WSD 组播幂等 `NOTRACK`、禁用 `br-lan` IGMP Snooping 保护 mDNS/HomeKit、局域网 NTP 重定向与 SoC 满频 `performance` (1.2GHz) 调度。

### 4. IPTV 1302 根治与 `rtp2httpd` 代理
* **FDB 翻转黑洞根治（`patches/03`）**：强制组播端口关闭 MAC 学习（`learning=0` + `isolate=1`），并在业务口探测锁定上游 BNG MAC 写入静态 FDB 条目，消除单线复用下组播覆写业务 FDB 导致的 Error 1302。
* **开箱即用代理网桥**：预置 `br-iptv`（`pon0.45` + `pon0.50`）与 `rtp2httpd`（监听 `4022` 端口、默认 4MB UDP 接收缓冲，内置 `/www/iptv.m3u` 并由热插拔脚本随 LAN IP 自动同步）。

### 5. LuCI 主题与运维观测增强
* **默认 MaoFan（猫点饭）`v1.3.0` 仪表盘**：集成 `maofan-data`、`maofan-stun`（RFC 5780 精准 NAT 探测）、`luci-theme-maofan`、`luci-app-maofan` 并设为默认主题（含零正则 conntrack 快路径补丁 `patches/06` 与 `/etc/init.d/maofan-collector` 自启权限加固），支持 SVG 实时连接流向图、3 秒级单设备速率与配置一键备份恢复，同时保留 **Vantage** 与 **Footstrap** 主题可选。
* **硬件状态与实用工具**：集成 `luci-app-airoha-npu`（修正 NPU 回送计数误报）、增强版 `/sbin/tempinfo`（聚合 CPU / Wi-Fi / PON 光模块三温）与 `/sbin/cpuusage`（LuCI 概览页展示 `USR/SYS` 及 4 核 200ms 实时分核占用）、`luci-app-hqos`、`luci-app-cpufreq`、`luci-app-diskman`、`luci-app-ttyd`（保留入口、默认停用开机自启省 ~4 MiB 常驻内存）、uHTTPd `443` HTTPS 监听、`kmod-mtd-rw`、`ethtool`/`iperf3`，以及 `rpcd` 异步扫描（`133`）与刷机断连等待修复（`patches/04`）。

### 6. CI/CD 构建增强
* 工作流 [build-zn504.yml](.github/workflows/build-zn504.yml) 采用 Ubuntu 24.04 + `.ccache` + `staging_dir/host*` + `tool*` 三合一缓存及 `cache-rollover` 旧缓存轮转，在 `scripts/customize.sh` 中禁用上游 Rust `download-ci-llvm` 404 并将 `aarch64` host Rust LLVM 后端裁剪为 `AArch64;X86`（冷编耗时缩短 ~75%），单次自动输出并校验全部 12 款 AN7581 PON 机型镜像。

---

## 三、刷机与源码编译要点

### 保留配置命令行升级（推荐，切勿加 `-n`）
> 上传必须带 `-O`（OpenWrt Dropbear 默认无 SFTP），请先根据设备型号核对下载的 `.itb` 文件名及 `.sha256` 校验值。

```bash
scp -O <firmware-name>-squashfs-sysupgrade.itb root@192.168.1.1:/tmp/sysupgrade.itb
ssh root@192.168.1.1 "sysupgrade -T /tmp/sysupgrade.itb"
ssh root@192.168.1.1 "/sbin/sysupgrade /tmp/sysupgrade.itb"
```

Web 升级可在 **系统 -> 备份/升级** 上传对应机型的 `-squashfs-sysupgrade.itb` 并保持勾选 **保留配置**；救砖可通过 U-Boot Web 刷入对应机型的 `-initramfs-recovery.itb`。

### 源码编译（Ubuntu 22.04 / 24.04）

```bash
git clone https://github.com/wuziwei/ponwrt-AN7581.git
cd ponwrt-AN7581

./scripts/feeds update -a
./scripts/feeds install -a
bash ./scripts/customize.sh

./scripts/kconfig.pl + configs/an7581.config configs/release.config > .config
make defconfig
make download -j$(nproc)
make -j$(nproc) || make -j1 V=s
```

输出目录位于 `bin/targets/airoha/an7581/`。

---

## 四、致谢 (Acknowledgements)

- **[pbs05/ponwrt](https://github.com/pbs05/ponwrt)**：上游源码底座与 Airoha AN7581/AN7583 驱动基础。
- **[Enceka/ponwrt](https://github.com/Enceka/ponwrt)**（[pbs05/ponwrt#140](https://github.com/pbs05/ponwrt/pull/140)）：AN7581 Wi-Fi 上行 PPE `IB2_FAST_PATH` 修复、缓存流重绑定状态重置、WED v1 `txfree_tbit` 中断掩码、QDMA0 硬件 WRED 与 98K NPU 双核 RX 交接访存排序（`pipeline_order`）修复。
- **[excelwang](https://github.com/excelwang)**（[pbs05/ponwrt#60](https://github.com/pbs05/ponwrt/pull/60)、[#66](https://github.com/pbs05/ponwrt/pull/66)、[#68](https://github.com/pbs05/ponwrt/pull/68)、[#74](https://github.com/pbs05/ponwrt/pull/74)、[#76](https://github.com/pbs05/ponwrt/pull/76)、[#78](https://github.com/pbs05/ponwrt/pull/78)、[#93](https://github.com/pbs05/ponwrt/pull/93)）：UBI 升级卷非空校验、QDMA TX 环满重试头部保护与软件丢包计数修复、Airoha PCS 错误传播与 2.5G HSGMII 失锁恢复、UDP GRO fraglist DSCP/TTL 传递、IPv4 组播 GSO 分段 MTU 校验、PSE 预留页显式写修复及 Nokia XG-040G-MD `lan1` LED 规则。
- **[shb110119](https://github.com/shb110119)**（[openwrt-pon-userspace#14](https://github.com/pbs05/openwrt-pon-userspace/pull/14)）& **[yomiel-s](https://github.com/yomiel-s)**（[openwrt-pon-userspace#17](https://github.com/pbs05/openwrt-pon-userspace/pull/17)）：CTC OAM 全量 VLAN 实例保留与华为 OLT 私有 OMCI ME / `ANI-G` 兼容修复。
- **[LazuliKao / qwe-qaq](https://github.com/qwe-qaq)**（[pbs05/ponwrt#123](https://github.com/pbs05/ponwrt/pull/123)）：FiberHome AN4475-G2 `u-boot,env-redundant-bool-layout` 与 `spi_nand` ECC 引擎对齐修复。
- **[huladabang/luci-theme-maofan](https://github.com/huladabang/luci-theme-maofan)**：MaoFan（猫点饭）LuCI 主题与统计仪表盘组件。
- **[OpenONU/OpenONU](https://github.com/OpenONU/OpenONU)**（含原 [OpenONU/AN758x](https://github.com/OpenONU/AN758x)）：`airoha_eth` 分片 RX 续描述符复用 `q->skb->dev` 防静默丢包（`953`）、`procd` 看门狗默认超时对齐 AN7581 28s 上限、`en7581_pci_disable` 原子上下文防睡眠（`609-03`）、AN7581 E2 芯片 PCS 手动 RX 校准（`745`）、MT7530 扫描前释放 PHY 复位（`746`）、跨入向口 L2 碰撞回退保护（`998-07`）、无 MAC 分区共享随机 OUI 兜底（`998-08`）、`firewall4` `macvlan` 下层口流表支持（`006`）以及 host Rust LLVM 目标裁剪（`AArch64;X86`）。
- **[ztb666ai/Actions-OpenWrt-AN758X](https://github.com/ztb666ai/Actions-OpenWrt-AN758X)**：AN7581 内核 ARM64 NEON 位切片 AES 配置、聚合 PON 光模块温度的 `/sbin/tempinfo`、多核 CPU 使用率采集 `/sbin/cpuusage` 与 `patch-luci-cpuusage.sh`，以及 `kmod-regulator-userspace-consumer` 防 `regulator-output` USB 断电参考。
- **[1018ji/build-ponwrt-daily](https://github.com/1018ji/build-ponwrt-daily)** & **[legna05](https://github.com/legna05)**：CI Ccache 与工具链缓存架构实践。
- **[LeoooChen/PonWRT-TYFZA1](https://github.com/LeoooChen/PonWRT-TYFZA1)** & **[Kahen/PonWrt-CI-UBI](https://github.com/Kahen/PonWrt-CI-UBI)**：网络缓冲/流卸载参考、SoC 温度 RPC 与分区工具经验。
- **[NNdroid](https://github.com/NNdroid)** & **[oenhu](https://github.com/oenhu)**：激光防抖/LOID 补丁及网口优化参考。
- **[daeuniverse/honk](https://github.com/daeuniverse/honk)**、**[stackia/rtp2httpd](https://github.com/stackia/rtp2httpd)**、**[rchen14b/luci-app-airoha-npu](https://github.com/rchen14b/luci-app-airoha-npu)**、**[VizzleTF/luci-theme-footstrap](https://github.com/VizzleTF/luci-theme-footstrap)**、**[ImmortalWrt](https://github.com/immortalwrt/immortalwrt)** & **[OpenWrt](https://github.com/openwrt/openwrt)**。
