<!-- SPDX-License-Identifier: GPL-2.0-only -->
# luci-app-airoha-qos

Native LuCI Smart Hardware SQM suite and rpcd/ucode backend for Airoha AN7581
and AN7583 platforms, integrating:

- **First-packet L7 DPI, per-group metering & per-host limiting** via `kmod-airoha-dpi` (`/proc/airoha_dpi/{status,apps,flows,audit_log,config,rules,reclassify,blocked_macs,group_stats,host_limits}`)
- **QDMA1 WRR & Shapers + IFC 64-slot / 32-host mirror** via `kmod-airoha-ifc-qos`, `airoha-soc-ctl` (`qdma queues`, `fe status`, `pcs`, `ppe overview`), `/proc/net/airoha_qos_stats`, and `/proc/net/airoha_qos_hosts`
- **MT7530 DSA hardware port mirroring** via `tc qdisc clsact` + `matchall skip_sw action mirred egress mirror`
- **Live nftables DoS protection counters** across 8 rules (`null_scan`, `xma_scan`, `syn_fin_scan`, `blat_attacks`, `icmp_fragment`, `syn_flood`, `fin_flood`, `icmp_flood` + IPv6)
- **Dual-PPE hardware offload telemetry** via `airoha-soc-ctl --json ppe overview`, `/proc/net/airoha_ppe_srcmac`, and `fw4` flowtable status
- **EIP-93 hardware crypto telemetry** via `/sys/bus/platform/devices/1fb70000.crypto/*`, `/proc/crypto`, and `/proc/interrupts`
- **378-app curated L7 signature catalog** (`/usr/share/airoha-qos/app_signatures.json`) and OpenAppFilter-compatible custom signatures (`/usr/share/airoha-qos/custom_oaf.cfg`)
- **Per-device & per-app policies** with weekly/overnight schedules, silent MAC blackholes (`airoha_qos_host_block` + `bridge airoha_qos_br`), and nftables rate limiting / DoS protection
- **RTT EWMA autorate**, **USB audit logger**, **Syslog forwarder**, and **memory-adaptive RAM spool / WebDAV NAS archiver**

## Menu & Views

Under **Network → Smart Hardware SQM** (`admin/network/airoha_qos`):

- Live SQM Cockpit (`airoha-qos/cockpit`)
- Live Connections (`airoha-qos/conntrack`)
- DPI & Priority Rules (`airoha-qos/rules`)
- Per-Device Rate Limiting (`airoha-qos/hosts`)
- App & Domain Rate Limiting (`airoha-qos/applimit`)
- Port Shaping & Autorate (`airoha-qos/ports`)
- WRED & Hardware Policers (`airoha-qos/te`)

Standalone **Network** entries:

- Hardware Offload (`admin/network/airoha_offload`, alias `admin/network/airoha-offload`)
- VPN Hardware Offload (`admin/network/airoha_vpn`)
- Hardware DoS Protection (`admin/network/airoha_dos`)
- Hardware Traffic Mirroring (`admin/network/airoha_mirror`)
- Hardware Behavior Audit (`admin/network/airoha_audit`)

## Services & Helpers

- `/etc/init.d/airoha-qos` — applies DPI, host policies, DoS rules, nftables mangle chain, QDMA WRR weights/shapers, and manages `autorate` / `audit_logger`
- `/etc/init.d/airoha-qos-sched` — procd watcher for scheduled `app_limit` and `host` rules
- `/etc/init.d/airoha-audit-nas` — procd supervisor for RAM spool and WebDAV NAS archival
- `/etc/init.d/airoha-audit-syslog` — procd supervisor for RFC5424/RFC3164 Syslog forwarding
- `/usr/libexec/airoha-qos-apply` — unified transactional applier
- `/usr/libexec/airoha-qos-autorate` — RTT autorate daemon targeting `airoha-soc-ctl qos set-shaper` or `tc tbf`
- `/usr/libexec/airoha-qos-fw4-include` — fw4 reload hook keeping the DPI offload gate armed
- `/usr/bin/airoha-qos-probe` — read-only CLI diagnostic probe

ASIC-specific debugfs blocks that are not exposed on Airoha AN7581 / AN7583
return structured `{ "available": false, "supported": false, "reason": "Not exposed on Airoha AN7581 hardware" }`
responses rather than probing nonexistent paths.

## Package Dependencies

`luci-app-airoha-qos` depends on `kmod-airoha-dpi` and `kmod-airoha-ifc-qos`
from `airoha-dataplane-core` plus `airoha-soc-ctl`, `luci-lib-airoha-ui`, `tc`,
`kmod-sched-ets`, `curl`, `ethtool`, and ucode modules. Build `luci-i18n-airoha-qos-zh-cn` via `feeds/luci/luci.mk`.
