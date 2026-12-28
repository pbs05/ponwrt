# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_NAME:=airoha-ifc-qos-kmod
PKG_VERSION:=1.0.0
PKG_RELEASE:=1

include $(INCLUDE_DIR)/kernel.mk
include $(INCLUDE_DIR)/package.mk

define KernelPackage/airoha-ifc-qos
  SUBMENU:=Airoha SoC
  TITLE:=Airoha IFC VIP cage and QoS classifier driver
  DEPENDS:=@TARGET_airoha
  MAINTAINER:=Airoha Open SoC Clean-Room Project
  FILES:=$(PKG_BUILD_DIR)/airoha_ifc_qos.ko
  AUTOLOAD:=$(call AutoProbe,airoha_ifc_qos)
endef

define KernelPackage/airoha-ifc-qos/description
 Clean-room IFC 64-TCAM driver: slots 0..7 + FE_VIP 0..7 form the
 non-removable control-plane cage pointing at QDMA1 RX ring 15 with
 nodrop; slots 8..63, 16 UDF extractors, 64 hardware counters, DPI
 marking, QDMA WRR and the airoha_qos Generic Netlink family are exposed
 to user space.
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)/include/airoha-soc $(PKG_BUILD_DIR)/include/kshim $(PKG_BUILD_DIR)/include/dp
	$(CP) ./src/* $(PKG_BUILD_DIR)/
	$(CP) ../../airoha-soc-specs/include/*.h $(PKG_BUILD_DIR)/include/airoha-soc/
	$(CP) ../include/kshim/*.h $(PKG_BUILD_DIR)/include/kshim/
	$(CP) ../include/airoha_dp_local.h $(PKG_BUILD_DIR)/include/dp/
endef

define Build/Compile
	$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)" \
		EXTRA_CFLAGS="-I$(PKG_BUILD_DIR)/include/airoha-soc -I$(PKG_BUILD_DIR)/include/kshim -I$(PKG_BUILD_DIR)/include/dp" \
		modules
endef

$(eval $(call KernelPackage,airoha-ifc-qos))
