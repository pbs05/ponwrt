# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=zx-bootweb-ctl
PKG_VERSION:=1.1
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

PKG_BUILD_PARALLEL:=1

include $(INCLUDE_DIR)/package.mk

define Package/zx-bootweb-ctl
  SECTION:=utils
  CATEGORY:=Utilities
  TITLE:=ZTE BootWeb dual-slot control utility
  DEPENDS:=@(TARGET_zx279131||TARGET_zx279132||TARGET_zx279133)
endef

define Package/zx-bootweb-ctl/description
  Controls ZTE BootWeb dual-slot boot flags and recovery metadata on
  ZX279131, ZX279132 and ZX279133 platforms.
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/zx_bootweb_ctl.c $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_CPPFLAGS) $(TARGET_LDFLAGS) \
		-Wall -Wextra -o $(PKG_BUILD_DIR)/zx_bootweb_ctl $(PKG_BUILD_DIR)/zx_bootweb_ctl.c
endef

define Package/zx-bootweb-ctl/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/zx_bootweb_ctl $(1)/usr/sbin/zx_bootweb_ctl
	$(INSTALL_BIN) ./files/zx-boot $(1)/usr/sbin/zx-boot
endef

$(eval $(call BuildPackage,zx-bootweb-ctl))
