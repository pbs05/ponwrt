#!/usr/bin/env bash
set -euo pipefail

# PonWrt-ZN504 Custom Package & Architecture Integration Script
# Integrates:
# - QWRT Recommended: Airoha PPE / EIP-93, CPUFreq, RAMFree, Diskman, TTYD, FileTransfer
# - QWRT Optional: Samba4, GecoosAC, WOL Ultra
# - Kahen Essence: Temperature RPC (/sbin/tempinfo), Footstrap Theme, Clean Feeds
# - LeoooChen Essence: Line-rate PPPoE / XG-PON offload & High Throughput Buffers
# - Honk eBPF & Tailscale: Zero-copy transparent proxy & secure mesh VPN

echo "=== [PonWrt-ZN504] Preparing build dependencies and custom packages ==="

# 1. 确保 luci-app-airoha-npu (NPU/PPE SoC 状态监控) 处于可用状态
if [ ! -d "./package/luci-app-airoha-npu" ]; then
    echo "--> Cloning luci-app-airoha-npu..."
    git clone --depth 1 https://github.com/rchen14b/luci-app-airoha-npu.git ./package/luci-app-airoha-npu
else
    echo "[OK] luci-app-airoha-npu is present"
fi

# 2. 清理历史遗留 Momo 组件
rm -rf ./package/luci-app-momo 2>/dev/null || true
echo "[OK] Momo package removed, Honk & Tailscale ready"

# 3. 集成 Kahen 精华：luci-theme-footstrap (轻量响应式主题)
if [ ! -d "./package/luci-theme-footstrap" ]; then
    echo "--> Importing luci-theme-footstrap..."
    tmp_theme="$(mktemp -d)"
    git clone --depth 1 https://github.com/VizzleTF/luci-theme-footstrap.git "$tmp_theme/footstrap"
    if [ -d "$tmp_theme/footstrap/luci-theme-footstrap" ]; then
        cp -a "$tmp_theme/footstrap/luci-theme-footstrap" ./package/luci-theme-footstrap
    elif [ -f "$tmp_theme/footstrap/Makefile" ]; then
        cp -a "$tmp_theme/footstrap" ./package/luci-theme-footstrap
    fi
    rm -rf "$tmp_theme"
fi

# 3.1 集成 MaoFan（猫点饭）v1.3.0 主题与仪表盘 (maofan-data + maofan-stun + luci-theme-maofan + luci-app-maofan)
MAOFAN_COMMIT="721ab754242ca4e39cacb31aaa04b3aae6328709"
MAOFAN_STAMP="./package/maofan-data/.maofan-commit"
if [ ! -d "./package/maofan-data" ] || [ ! -d "./package/maofan-stun" ] || [ ! -d "./package/luci-theme-maofan" ] || [ ! -d "./package/luci-app-maofan" ] || [ "$(cat "$MAOFAN_STAMP" 2>/dev/null || true)" != "$MAOFAN_COMMIT" ]; then
    echo "--> Importing huladabang/luci-theme-maofan@${MAOFAN_COMMIT} (v1.3.0) packages..."
    tmp_maofan="$(mktemp -d)"
    git clone --depth 1 https://github.com/huladabang/luci-theme-maofan.git "$tmp_maofan/maofan"
    if ! git -C "$tmp_maofan/maofan" cat-file -e "${MAOFAN_COMMIT}^{commit}" 2>/dev/null; then
        git -C "$tmp_maofan/maofan" fetch --depth 1 origin "$MAOFAN_COMMIT"
    fi
    git -C "$tmp_maofan/maofan" checkout --detach "$MAOFAN_COMMIT"
    for pkg in maofan-data maofan-stun luci-theme-maofan luci-app-maofan; do
        if [ ! -f "$tmp_maofan/maofan/packages/$pkg/Makefile" ]; then
            echo "Error: missing packages/$pkg in luci-theme-maofan" >&2
            rm -rf "$tmp_maofan"
            exit 1
        fi
        rm -rf "./package/$pkg"
        cp -a "$tmp_maofan/maofan/packages/$pkg" "./package/$pkg"
    done
    printf '%s\n' "$MAOFAN_COMMIT" > "$MAOFAN_STAMP"
    chmod 0755 ./package/maofan-data/root/etc/init.d/maofan-collector \
        ./package/maofan-data/root/usr/libexec/maofan-run \
        ./package/maofan-data/root/usr/libexec/maofan-upgrade.sh \
        ./package/maofan-data/root/usr/libexec/rpcd/maofan 2>/dev/null || true
    chmod 0755 ./package/luci-theme-maofan/root/etc/uci-defaults/* 2>/dev/null || true
    rm -rf "$tmp_maofan"
    rm -f ./tmp/.packageinfo ./tmp/.config-package.in 2>/dev/null || true
fi
if [ -d "./package/maofan-data/root" ] && [ -f "./patches/06-maofan-collector-fast-conntrack-accounting.patch" ]; then
    if ! grep -q "fast_canon_ct_ip" "./package/maofan-data/root/usr/share/maofan/collector.uc" 2>/dev/null; then
        echo "--> Applying fast conntrack accounting patch to maofan-data..."
        patch -d ./package/maofan-data/root -p1 -N --fuzz=0 --no-backup-if-mismatch < "./patches/06-maofan-collector-fast-conntrack-accounting.patch"
    fi
fi

# 4. 集成 Kahen 精华：自动连接 autocore 温度检测至 LuCI 状态界面
if [ -f "./scripts/integrate-temperature.py" ]; then
    echo "--> Running temperature integration..."
    python3 ./scripts/integrate-temperature.py . || true
fi

# 4.1 确保 /sbin/tempinfo 与 /sbin/cpuusage 可执行权限，并将 LuCI getCPUUsage 指向分核采集脚本
chmod 0755 ./files/sbin/tempinfo ./files/sbin/cpuusage 2>/dev/null || true
if [ -f "./scripts/patch-luci-cpuusage.sh" ]; then
    echo "--> Patching LuCI getCPUUsage to per-core /sbin/cpuusage..."
    bash ./scripts/patch-luci-cpuusage.sh || true
fi

# 5. 集成 NNdroid 关键优化：EN7572 激光冷启动防抖 & LOID 补零方向与原始报文字节展示
TOP_DIR="$(pwd)"
if [ -d "./feeds/pon_drivers" ] && [ -f "$TOP_DIR/patches/01-pon-drivers-epon-laser-recovery.patch" ]; then
    echo "--> Applying EN7572 burst laser latch recovery patch to pon_drivers..."
    (cd feeds/pon_drivers && git apply --check "$TOP_DIR/patches/01-pon-drivers-epon-laser-recovery.patch" 2>/dev/null && git apply "$TOP_DIR/patches/01-pon-drivers-epon-laser-recovery.patch") || true
    ./scripts/feeds install -p pon_drivers -f || true
fi

if [ -d "./feeds/pon_drivers" ] && [ -f "$TOP_DIR/patches/05-pon-drivers-xgpon-rx-mbi-recovery.patch" ]; then
    if ! grep -q "xgpon_rx_overrun_recovery" "./feeds/pon_drivers/airoha-xpon/src/airoha-xpon-xgpon.c" 2>/dev/null; then
        echo "--> Applying XG-PON O5 RX MBI FIFO overrun recovery patch to pon_drivers..."
        (cd feeds/pon_drivers && git apply --check "$TOP_DIR/patches/05-pon-drivers-xgpon-rx-mbi-recovery.patch" && git apply "$TOP_DIR/patches/05-pon-drivers-xgpon-rx-mbi-recovery.patch")
    fi
    ./scripts/feeds install -p pon_drivers -f
fi

if [ -d "./feeds/pon_userspace" ] && [ -f "$TOP_DIR/patches/02-pon-userspace-loid-padding-wire-view.patch" ]; then
    echo "--> Applying LOID padding & wire byte preview patch to pon_userspace..."
    (cd feeds/pon_userspace && git apply --check "$TOP_DIR/patches/02-pon-userspace-loid-padding-wire-view.patch" 2>/dev/null && git apply "$TOP_DIR/patches/02-pon-userspace-loid-padding-wire-view.patch") || true
    ./scripts/feeds install -p pon_userspace -f || true
fi

if [ -d "./feeds/pon_userspace" ] && [ -f "$TOP_DIR/patches/03-pon-userspace-iptv-bridge-mac-fix.patch" ]; then
    echo "--> Applying IPTV bridge MAC flipping root-fix patch to pon_userspace..."
    (cd feeds/pon_userspace && git apply --check "$TOP_DIR/patches/03-pon-userspace-iptv-bridge-mac-fix.patch" 2>/dev/null && git apply "$TOP_DIR/patches/03-pon-userspace-iptv-bridge-mac-fix.patch") || true
    ./scripts/feeds install -p pon_userspace -f || true
fi

if [ -d "./feeds/pon_userspace" ] && [ -f "$TOP_DIR/patches/07-pon-userspace-ctc-preserve-all-vlans.patch" ]; then
    if ! grep -q "MAX_VLAN_OBJECTS" "./feeds/pon_userspace/airoha-pon-daemons/src/src/oam/ctc.rs" 2>/dev/null; then
        echo "--> Applying CTC OAM preserve-all-VLANs patch (upstream pon-userspace PR #14)..."
        (cd feeds/pon_userspace && git apply --check "$TOP_DIR/patches/07-pon-userspace-ctc-preserve-all-vlans.patch" && git apply "$TOP_DIR/patches/07-pon-userspace-ctc-preserve-all-vlans.patch")
    fi
    ./scripts/feeds install -p pon_userspace -f
fi

if [ -d "./feeds/pon_userspace" ] && [ -f "$TOP_DIR/patches/08-pon-userspace-huawei-omci-me.patch" ]; then
    if ! grep -q "CLASS_VENDOR_65346" "./feeds/pon_userspace/airoha-pon-daemons/src/src/omci/schema.rs" 2>/dev/null; then
        echo "--> Applying Huawei OLT OMCI vendor ME & ANI-G patch (upstream pon-userspace PR #17)..."
        (cd feeds/pon_userspace && git apply --check "$TOP_DIR/patches/08-pon-userspace-huawei-omci-me.patch" && git apply "$TOP_DIR/patches/08-pon-userspace-huawei-omci-me.patch")
    fi
    ./scripts/feeds install -p pon_userspace -f
fi

# 6. 升级 tailscale 核心至最新稳定版 1.104.7 (安全网状互联)
TAILSCALE_MK="./feeds/packages/net/tailscale/Makefile"
if [ -f "$TAILSCALE_MK" ] && ! grep -q "PKG_VERSION:=1.104.7" "$TAILSCALE_MK"; then
    echo "--> Updating tailscale to 1.104.7..."
    sed -i -E \
        -e 's/^PKG_VERSION:=.*$/PKG_VERSION:=1.104.7/' \
        -e 's/^PKG_HASH:=.*$/PKG_HASH:=fa1c922b33d0f6db6b073800d7a62fa84081323d247b21547c63a98ed7ecac14/' \
        "$TAILSCALE_MK"
    rm -f ./tmp/.packageinfo ./tmp/.config-package.in 2>/dev/null || true
fi

# 7. 修复 ttyd 1.7.7 与 libwebsockets 5.1.0 外部 libuv 事件循环兼容问题（监听即退出）
if [ -d "./feeds/packages/utils/ttyd" ] && [ -f "$TOP_DIR/patches/ttyd-101-run-libuv-loop-directly-for-lws-5.1.patch" ]; then
    echo "--> Installing ttyd libwebsockets 5.1.0 event loop patch..."
    mkdir -p ./feeds/packages/utils/ttyd/patches
    cp -f "$TOP_DIR/patches/ttyd-101-run-libuv-loop-directly-for-lws-5.1.patch" \
        ./feeds/packages/utils/ttyd/patches/101-run-libuv-loop-directly-for-lws-5.1.patch
    ./scripts/feeds install -p packages -f ttyd || true
fi

# 7.1 修复 LuCI Web 刷写系统在大配置保留压缩超过 5 秒时过早重连刷新页面问题
if [ -d "./feeds/luci" ] && [ -f "$TOP_DIR/patches/04-luci-flash-wait-offline-before-reconnect.patch" ]; then
    if ! grep -q "waitOfflineThenReconnect" "./feeds/luci/modules/luci-mod-system/htdocs/luci-static/resources/view/system/flash.js" 2>/dev/null; then
        echo "--> Applying LuCI flash wait-offline-before-reconnect patch..."
        (cd feeds/luci && git apply --check "$TOP_DIR/patches/04-luci-flash-wait-offline-before-reconnect.patch" && git apply "$TOP_DIR/patches/04-luci-flash-wait-offline-before-reconnect.patch")
    fi
    ./scripts/feeds install -p luci -f luci-mod-system
fi

# 7.2 修复 rtp2httpd init 脚本在未设置可选布尔字段时触发 BusyBox ash "out of range" 警告
RTP2HTTPD_INIT="./feeds/packages/net/rtp2httpd/files/rtp2httpd.init"
if [ -f "$RTP2HTTPD_INIT" ] && grep -q '\[ "\$val" -eq "1" \]' "$RTP2HTTPD_INIT"; then
    echo "--> Patching rtp2httpd init boolean comparisons..."
    sed -i \
        -e 's/\[ "\$val" -eq "1" \]/[ "${val:-0}" = "1" ]/' \
        -e 's/\[ "\$enabled" -eq "1" \]/[ "${enabled:-0}" = "1" ]/' \
        "$RTP2HTTPD_INIT"
    ./scripts/feeds install -p packages -f rtp2httpd || true
fi

# 7.3 禁用 Rust host 编译期 download-ci-llvm，规避 ci-artifacts.rust-lang.org 预编译包 404
RUST_MAKEFILE="./feeds/packages/lang/rust/Makefile"
if [ -f "$RUST_MAKEFILE" ] && grep -q 'llvm\.download-ci-llvm=true' "$RUST_MAKEFILE"; then
    echo "--> Disabling rust download-ci-llvm to avoid upstream CI artifact 404..."
    sed -i 's/llvm\.download-ci-llvm=true/llvm.download-ci-llvm=false/g' "$RUST_MAKEFILE"
fi

# 8. 规避 Airoha 架构下非必要 feed 循环依赖 (如无用的 squeezelite 音频)
if [ -L "./package/feeds/packages/squeezelite" ]; then
    rm -f "./package/feeds/packages/squeezelite"
fi

echo "=== [PonWrt-ZN504] Build preparation complete ==="
