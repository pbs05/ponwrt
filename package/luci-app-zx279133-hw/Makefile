# SPDX-License-Identifier: Apache-2.0

include $(TOPDIR)/rules.mk

LUCI_NAME:=luci-app-zx279133-hw
LUCI_TITLE:=LuCI ZX279133 Hardware Status
LUCI_DESCRIPTION:=Real-time hardware monitor for ZTE ZX279133 (dual-core 1.1GHz A53, 8-core 1GHz NP PPU + WOE v2, Chip_201 2.5G, thermal sensors, and BOSA optical diagnostics).
LUCI_DEPENDS:=+luci-base +rpcd-mod-ucode +ucode-mod-fs
LUCI_PKGARCH:=all
LUCI_URL:=https://github.com/czghzh/luci-app-zx279133-hw

PKG_VERSION:=1.1.0
PKG_RELEASE:=1
PKG_LICENSE:=Apache-2.0
PKG_MAINTAINER:=czghzh <czghzh@users.noreply.github.com>

include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
