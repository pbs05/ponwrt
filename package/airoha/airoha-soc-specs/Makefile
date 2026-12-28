# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_NAME:=airoha-soc-specs
PKG_VERSION:=1.0.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only OR MIT
PKG_MAINTAINER:=Airoha Open SoC Clean-Room Project

include $(INCLUDE_DIR)/package.mk

define Package/airoha-soc-specs
  SECTION:=libs
  CATEGORY:=Libraries
  TITLE:=Airoha Open SoC clean-room hardware contracts
  DEPENDS:=@TARGET_airoha
  PKGARCH:=all
endef

define Package/airoha-soc-specs/description
  Clean-room C11 hardware headers and Generic Netlink ABI for
  Airoha AN7581, AN7583 and AN7552 Open SoC enablement.
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Build/Compile
endef

define Build/InstallDev
	$(INSTALL_DIR) $(1)/usr/include/airoha-soc
	$(CP) ./include/*.h $(1)/usr/include/airoha-soc/
endef

define Package/airoha-soc-specs/install
	$(INSTALL_DIR) $(1)/usr/include/airoha-soc
	$(CP) ./include/*.h $(1)/usr/include/airoha-soc/
endef

$(eval $(call BuildPackage,airoha-soc-specs))