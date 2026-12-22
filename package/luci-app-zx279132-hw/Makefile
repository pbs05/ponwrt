# SPDX-License-Identifier: Apache-2.0

include $(TOPDIR)/rules.mk

LUCI_NAME:=luci-app-zx279132-hw
LUCI_TITLE:=LuCI ZX279132 Hardware Status
LUCI_DESCRIPTION:=Real-time hardware monitor for ZTE ZX279132 (quad-core CPU, 8-core NP PPU + dual WOE, thermal sensors, BOSA optical power/temp, 2.5G/1G per-port Mbps, and NP PPU hardware flow offload).
LUCI_DEPENDS:=+luci-base +rpcd-mod-ucode +ucode-mod-fs
LUCI_PKGARCH:=all
LUCI_URL:=https://github.com/czghzh/luci-app-zx279132-hw

PKG_VERSION:=1.1.0
PKG_RELEASE:=5
PKG_LICENSE:=Apache-2.0
PKG_MAINTAINER:=czghzh <czghzh@users.noreply.github.com>

include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
