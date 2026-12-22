# luci-app-zx279133-hw

面向 **ZTE ZX279133**（如 ZXHN G7615AV5）OpenWrt / PonWrt 平台的独立 LuCI 硬件状态监控页面。

安装后自动出现在 LuCI 网页端的 **状态 → 硬件状态**（`Status → Hardware Status`）菜单中。

## 功能概览

- **SoC / 双核 1.1GHz A53 负载与温度**：实时展示 `CPU0`~`CPU1` 占用率、总占用率、系统平均负载（`/proc/stat`、`/proc/loadavg`）以及 SoC PVT 与双频 Wi-Fi（`phy0`/`phy1`）温度传感器。
- **接收光功率 / 温度摘要**：读取 BOSA 光前端（`/sys/kernel/debug/zx279133-xpon/status`，不可用时自动回退 `ponctl`）的 RX/TX 光功率、温度、供电电压、BOSA 型号与 ONU 在线状态（O5）。
- **8 核 NPU 微引擎与 NP 硬件流卸载**：读取 `/sys/kernel/debug/zx279133-np/offload`，实时展示 8 颗 1GHz PPU 微引擎（`NPU0`~`NPU7`）负载与转发包率（pps）、SPA 加速状态、PPU 微码指令数、ERAM（256 桶 × 8 路 = 2048 槽位）活跃流数、WAN 上/下行及 LAN/Wi-Fi 硬加速吞吐（Mbps），以及 `Chip_201` 10GBASE-R 级联通道状态。
- **WOE v2 Wi-Fi 硬件加速监控**：读取 `/sys/kernel/debug/zx279133-np/woe`，展示 `WOE0`（2.4G，NP Port 49）与 `WOE1`（5G，NP Port 50）+ MT7916 WFDMA 硬件发送计数、32 MiB 专用 DDR 与 TKPLA Token 池状态。
- **物理内存摘要**：展示已用/总内存、保留内存与可用内存（`/proc/meminfo`）。
- **物理网口实时速率（Mbps）**：展示 `PON0`、`LAN1`（经 `Chip_201` 支持 2.5G 高亮）与 `LAN2`~`LAN4` 千兆网口的连接速率/双工、实时 `↓ 接收 / ↑ 发送（Mbps）` 与含 NP 硬加速路径在内的累计流量。
- **轻量高性能后端**：采用 OpenWrt 原生 `rpcd-mod-ucode` 插件（`ubus call luci.zx279133-hw status`），3 秒轮询几乎零开销，自适应浅色/深色 LuCI 主题。

## 在 OpenWrt 中集成使用

### 方式一：直接放入 `package/` 目录

```bash
cd /path/to/openwrt
git clone https://github.com/czghzh/luci-app-zx279133-hw.git package/luci-app-zx279133-hw
```

### 方式二：通过 `feeds.conf` 引入

在 `feeds.conf` 中添加：

```text
src-git zx279133_hw https://github.com/czghzh/luci-app-zx279133-hw.git
```

然后更新并安装 feed：

```bash
./scripts/feeds update zx279133_hw
./scripts/feeds install -a -p zx279133_hw
```

### 勾选编译

运行 `make menuconfig`，在菜单中勾选：

- `LuCI` → `3. Applications` → `luci-app-zx279133-hw`
- `LuCI` → `3. Applications` → `luci-i18n-zx279133-hw-zh-cn`（简体中文语言包）

或在机型的 `DEVICE_PACKAGES` 中直接加入：

```makefile
luci-app-zx279133-hw luci-i18n-zx279133-hw-zh-cn
```

## 目录结构

```text
luci-app-zx279133-hw/
├── Makefile
├── LICENSE
├── README.md
├── htdocs/luci-static/resources/view/zx279133-hw/
│   ├── status.js
│   └── status.css
├── po/
│   ├── templates/zx279133-hw.pot
│   └── zh_Hans/zx279133-hw.po
└── root/usr/share/
    ├── luci/menu.d/luci-app-zx279133-hw.json
    └── rpcd/
        ├── acl.d/luci-app-zx279133-hw.json
        └── ucode/zx279133-hw.uc
```
