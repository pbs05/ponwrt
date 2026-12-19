# SPDX-License-Identifier: Apache-2.0

include $(TOPDIR)/rules.mk

LUCI_NAME:=luci-app-zx279131-hw
LUCI_TITLE:=LuCI ZX279131 Hardware Status
LUCI_DESCRIPTION:=Real-time hardware monitor for ZTE ZX279131 (dual-core CPU, BOSA optical power/temp, per-port Mbps, and PP hardware flow offload).
LUCI_DEPENDS:=+luci-base +rpcd-mod-ucode +ucode-mod-fs
LUCI_PKGARCH:=all
LUCI_URL:=https://github.com/czghzh/luci-app-zx279131-hw

PKG_VERSION:=1.1.0
PKG_RELEASE:=2
PKG_LICENSE:=Apache-2.0
PKG_MAINTAINER:=czghzh <czghzh@users.noreply.github.com>

include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
