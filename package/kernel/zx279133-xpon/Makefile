# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=zx279133-xpon
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define KernelPackage/zx279133-xpon
  SUBMENU:=Network Devices
  TITLE:=ZTE ZX279133 xPON MAC and GN28L95 optical frontend
  DEPENDS:=@TARGET_zx279133 +kmod-i2c-core
  PROVIDES:=kmod-airoha-xpon
  FILES:=$(PKG_BUILD_DIR)/zx279133-xpon.ko
  AUTOLOAD:=$(call AutoProbe,zx279133-xpon)
endef

define KernelPackage/zx279133-xpon/description
  ZTE ZX279133 xPON MAC controller and GN28L95 BOSA optical frontend driver
  exposing PonWrt-compatible pon0/omci0/oam0 netdevs and xpon Generic Netlink.
endef

define Build/Compile
	if [ -f "$(PKG_BUILD_DIR)/zx279133-xpon.ko" ] && [ "$(LINUX_DIR)/Module.symvers" -nt "$(PKG_BUILD_DIR)/zx279133-xpon.ko" ]; then \
		$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)" clean; \
	fi
	$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)" modules
endef

$(eval $(call KernelPackage,zx279133-xpon))
