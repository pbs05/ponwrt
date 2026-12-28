# SPDX-License-Identifier: GPL-2.0-only
#
# Airoha SoC/xPON/PPE/NPU diagnostics CLI, vendored from
# https://github.com/crysister/airoha-758x-packages (airoha-pon-control).
# Trimmed to the C-only airoha-soc-ctl binary used by luci-app-airoha-qos:
# the upstream Rust OMCI/OAM daemons are intentionally not packaged here.
include $(TOPDIR)/rules.mk

PKG_NAME:=airoha-soc-ctl
PKG_VERSION:=1.0.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only
PKG_MAINTAINER:=Airoha Open SoC Enablement Team <airoha-open-soc@example.invalid>

include $(INCLUDE_DIR)/package.mk

PKG_BUILD_DEPENDS:=airoha-soc-specs

define Package/airoha-soc-ctl
  SECTION:=net
  CATEGORY:=Network
  TITLE:=Airoha SoC/xPON/PPE/NPU diagnostics CLI
  DEPENDS:=@TARGET_airoha
endef

define Package/airoha-soc-ctl/description
  JSON-capable diagnostic and control CLI for the airoha_xpon, airoha_qos,
  airoha_npu and airoha_soc Generic Netlink families. It implements the
  COMMON_CONTRACT CLI commands plus human-readable PPE/IFC/QDMA/NPU/BOSA
  formatting without libnl.
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)/src $(PKG_BUILD_DIR)/common
	$(CP) ./src/main.c $(PKG_BUILD_DIR)/src/
	$(CP) ./common/airoha_nl.h ./common/airoha_nl.c $(PKG_BUILD_DIR)/common/
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) -std=c11 -Wall -Wextra \
		-I$(PKG_BUILD_DIR)/common \
		-I$(STAGING_DIR)/usr/include/airoha-soc \
		-o $(PKG_BUILD_DIR)/airoha-soc-ctl.bin \
		$(PKG_BUILD_DIR)/src/main.c \
		$(PKG_BUILD_DIR)/common/airoha_nl.c \
		$(TARGET_LDFLAGS)
endef

define Package/airoha-soc-ctl/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/airoha-soc-ctl.bin $(1)/usr/sbin/airoha-soc-ctl
endef

$(eval $(call BuildPackage,airoha-soc-ctl))