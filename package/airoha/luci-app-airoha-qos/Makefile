# SPDX-License-Identifier: GPL-2.0-only
#
# LuCI cockpit for Airoha AN7581 / AN7583 Smart Hardware SQM, DPI, and Offload.

include $(TOPDIR)/rules.mk

PKG_NAME:=luci-app-airoha-qos
PKG_VERSION:=1.0.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only
PKG_MAINTAINER:=Airoha Open SoC Enablement Stack

LUCI_TITLE:=LuCI Airoha Smart Hardware SQM & Live Cockpit
LUCI_DESCRIPTION:=Airoha AN7581/AN7583 hardware SQM cockpit featuring first-packet L7 DPI (TLS/QUIC SNI, HTTP Host, OpenAppFilter custom rules, anti-BT), 8-queue QDMA WRR weights and shapers, live conntrack inspection, per-device and per-app rate limiting, RTT autorate, behavior audit with WebDAV NAS / Syslog exporters, and SoC offload/crypto diagnostics.
LUCI_DEPENDS:=@TARGET_airoha +kmod-airoha-dpi +kmod-airoha-ifc-qos +luci-base +luci-lib-airoha-ui +tc +kmod-sched-core +kmod-sched-ets +kmod-sched-flower +kmod-sched-act-police +rpcd-mod-ucode +ucode-mod-fs +ucode-mod-uci +ucode-mod-socket +airoha-soc-ctl +curl +ethtool
LUCI_PKGARCH:=all
LUCI_MAINTAINER:=Airoha Open SoC Enablement Stack

define Package/luci-app-airoha-qos/conffiles
/etc/config/airoha_qos
/etc/config/airoha_audit_syslog
/etc/config/airoha_audit_nas
/etc/airoha-qos/custom_oaf.cfg
/etc/airoha-qos/app_signatures.json
endef

define Package/luci-app-airoha-qos/postinst
#!/bin/sh
if [ -z "$${IPKG_INSTROOT}" ]; then
	for f in /usr/bin/airoha-qos-probe \
		 /usr/share/rpcd/ucode/luci.airoha-qos \
		 /usr/libexec/airoha-qos-apply \
		 /usr/libexec/airoha-qos-scheduler \
		 /usr/libexec/airoha-qos-autorate \
		 /usr/libexec/airoha-qos-fw4-include \
		 /usr/libexec/airoha-audit-logger \
		 /usr/libexec/airoha-audit-syslog \
		 /etc/init.d/airoha-audit-syslog \
		 /usr/libexec/airoha-audit-nas \
		 /etc/init.d/airoha-audit-nas \
		 /etc/init.d/airoha-qos \
		 /etc/init.d/airoha-qos-sched \
		 /etc/hotplug.d/iface/90-airoha-qos \
		 /etc/hotplug.d/firewall/90-airoha-qos; do
		[ -f "$$f" ] && chmod 0755 "$$f"
	done
	[ -f /etc/config/airoha_audit_nas ] && chmod 0600 /etc/config/airoha_audit_nas
	for f in qos.uc qos_hw.uc qos_probe.uc audit_event.uc qos_syslog.uc qos_nas.uc; do
		[ -f "/usr/share/ucode/airoha/$$f" ] && chmod 0644 "/usr/share/ucode/airoha/$$f"
	done
	[ -f /usr/share/airoha-qos/app_signatures.json ] && chmod 0644 /usr/share/airoha-qos/app_signatures.json
	[ -f /usr/share/airoha-qos/custom_oaf.cfg ] && chmod 0644 /usr/share/airoha-qos/custom_oaf.cfg
	rm -f /usr/libexec/airoha-qos-dpi-apply
	rm -f /tmp/luci-indexcache.*
	rm -rf /tmp/luci-modulecache/
	/etc/init.d/rpcd reload 2>/dev/null || true
	/etc/init.d/airoha-qos enable 2>/dev/null || true
	/etc/init.d/airoha-qos reload 2>/dev/null || true
fi
exit 0
endef

define Package/luci-app-airoha-qos/prerm
#!/bin/sh
if [ -z "$${IPKG_INSTROOT}" ] && [ "$${PKG_UPGRADE}" != 1 ]; then
	/etc/init.d/airoha-qos stop 2>/dev/null || true
	rm -f /etc/nftables.d/90-airoha-qos.nft
	uci -q delete firewall.airoha_qos && uci commit firewall 2>/dev/null || true
	/etc/init.d/firewall reload 2>/dev/null || true
fi
exit 0
endef

include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
