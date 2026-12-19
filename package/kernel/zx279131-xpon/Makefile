# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=zx279131-xpon
PKG_RELEASE:=2
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define KernelPackage/zx279131-xpon
  SUBMENU:=Network Devices
  TITLE:=ZTE ZX279131 xPON MAC and GN28L97 optical frontend
  DEPENDS:=@TARGET_zx279131 +kmod-i2c-core
  PROVIDES:=kmod-airoha-xpon
  FILES:=$(PKG_BUILD_DIR)/zx279131-xpon.ko
  AUTOLOAD:=$(call AutoProbe,zx279131-xpon)
endef

define KernelPackage/zx279131-xpon/description
  ZTE ZX279131 xPON MAC controller and GN28L97 BOSA optical frontend driver
  exposing PonWrt-compatible pon0/omci0/oam0 netdevs and xpon Generic Netlink.
endef

define Build/Compile
	$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)" modules
endef

$(eval $(call KernelPackage,zx279131-xpon))
