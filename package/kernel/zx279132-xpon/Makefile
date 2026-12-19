# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=zx279132-xpon
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define KernelPackage/zx279132-xpon
  SUBMENU:=Network Devices
  TITLE:=ZTE ZX279132 xPON MAC and GN28L95 optical frontend
  DEPENDS:=@TARGET_zx279132 +kmod-i2c-core
  PROVIDES:=kmod-airoha-xpon
  FILES:=$(PKG_BUILD_DIR)/zx279132-xpon.ko
  AUTOLOAD:=$(call AutoProbe,zx279132-xpon)
endef

define KernelPackage/zx279132-xpon/description
  ZTE ZX279132 xPON MAC controller and GN28L95 BOSA optical frontend driver
  exposing PonWrt-compatible pon0/omci0/oam0 netdevs and xpon Generic Netlink.
endef

define Build/Compile
	$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)" modules
endef

$(eval $(call KernelPackage,zx279132-xpon))
