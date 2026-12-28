# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_NAME:=airoha-dpi-kmod
PKG_VERSION:=1.0.0
PKG_RELEASE:=1

include $(INCLUDE_DIR)/kernel.mk
include $(INCLUDE_DIR)/package.mk

define KernelPackage/airoha-dpi
  SUBMENU:=Airoha SoC
  TITLE:=Airoha clean-room first-packet L7 DPI & audit engine
  DEPENDS:=@TARGET_airoha +kmod-nf-conntrack +kmod-nf-flow
  MAINTAINER:=Airoha Open SoC Clean-Room Project
  FILES:=$(PKG_BUILD_DIR)/airoha_dpi.ko
  AUTOLOAD:=$(call AutoLoad,65,airoha_dpi)
endef

define KernelPackage/airoha-dpi/description
 Clean-room Netfilter first-packet L7 DPI engine supporting TLS SNI,
 HTTP Host, QUIC v1/v2 Initial SNI decryption, OpenAppFilter byte/literal/port
 signatures, anti-BT/DHT/uTP/WebRTC P2P swarm detection, elephant-flow and
 game-PPS guards, blocked-MAC blackholing, flow reclassification, and a
 4096-entry audit ring under /proc/airoha_dpi/*.
 Strictly isolates classification state in the top byte of nf_conn->mark
 (0xff000000), preserving MultiWAN bits [23:16].
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)/include/airoha-soc $(PKG_BUILD_DIR)/include/kshim
	$(CP) ./src/* $(PKG_BUILD_DIR)/
	$(CP) ../../airoha-soc-specs/include/*.h $(PKG_BUILD_DIR)/include/airoha-soc/
	$(CP) ../include/kshim/*.h $(PKG_BUILD_DIR)/include/kshim/
endef

define Build/Compile
	$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)" \
		EXTRA_CFLAGS="-I$(PKG_BUILD_DIR)/include/airoha-soc -I$(PKG_BUILD_DIR)/include/kshim" \
		modules
endef

$(eval $(call KernelPackage,airoha-dpi))
