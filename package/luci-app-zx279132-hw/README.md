# luci-app-zx279132-hw

面向 **ZTE ZX279132**（如 ZXHN G7615 CMCC）OpenWrt 平台的独立 LuCI 硬件状态监控页面。

安装后自动出现在 LuCI 网页端的 **状态 → 硬件状态**（`Status → Hardware Status`）菜单中。

## 功能概览

- **SoC / 四核 CPU 负载与温度**：实时展示 `CPU0`~`CPU3` 占用率、总占用率、系统平均负载（`/proc/stat`、`/proc/loadavg`）以及可用的 SoC / Wi-Fi 温度传感器。
- **接收光功率 / 温度摘要**：读取 BOSA 光前端（`/sys/kernel/debug/zx279132-xpon/status`，不可用时自动回退 `ponctl`）的 RX/TX 光功率、温度、供电电压、BOSA 型号与 ONU 在线状态（O5）。
- **NP 硬件流卸载摘要**：读取 `/sys/kernel/debug/zx279132-np/offload`，展示 SPA 加速状态、PPU 微码指令数、ERAM（256 桶 × 8 路 = 2048 槽位）活跃流数、累计与实时上/下行硬加速吞吐（Mbps）及 PPU / SE_SMMU0 引擎计数。
- **物理内存摘要**：展示已用/总内存、保留内存与可用内存（`/proc/meminfo`）。
- **物理网口实时速率（Mbps）**：展示 `PON0`、`LAN1`（支持 2.5G 高亮）~`LAN4`（自动兼容更多 LAN 口）的连接速率/双工、实时 `↓ 接收 / ↑ 发送（Mbps）` 与含 NP 硬加速路径在内的累计流量。
- **轻量高性能后端**：采用 OpenWrt 原生 `rpcd-mod-ucode` 插件（`ubus call luci.zx279132-hw status`），3 秒轮询几乎零开销，自适应浅色/深色 LuCI 主题。

## 在 OpenWrt 中集成使用

### 方式一：直接放入 `package/` 目录

```bash
cd /path/to/openwrt
git clone https://github.com/czghzh/luci-app-zx279132-hw.git package/luci-app-zx279132-hw
```

### 方式二：通过 `feeds.conf` 引入

在 `feeds.conf` 中添加：

```text
src-git zx279132_hw https://github.com/czghzh/luci-app-zx279132-hw.git
```

然后更新并安装 feed：

```bash
./scripts/feeds update zx279132_hw
./scripts/feeds install -a -p zx279132_hw
```

### 勾选编译

运行 `make menuconfig`，在菜单中勾选：

- `LuCI` → `3. Applications` → `luci-app-zx279132-hw`
- `LuCI` → `3. Applications` → `luci-i18n-zx279132-hw-zh-cn`（简体中文语言包）

或在机型的 `DEVICE_PACKAGES` 中直接加入：

```makefile
luci-app-zx279132-hw luci-i18n-zx279132-hw-zh-cn
```

## 目录结构

```text
luci-app-zx279132-hw/
├── Makefile
├── LICENSE
├── README.md
├── htdocs/luci-static/resources/view/zx279132-hw/
│   ├── status.js
│   └── status.css
├── po/
│   ├── templates/zx279132-hw.pot
│   └── zh_Hans/zx279132-hw.po
└── root/usr/share/
    ├── luci/menu.d/luci-app-zx279132-hw.json
    └── rpcd/
        ├── acl.d/luci-app-zx279132-hw.json
        └── ucode/zx279132-hw.uc
```
