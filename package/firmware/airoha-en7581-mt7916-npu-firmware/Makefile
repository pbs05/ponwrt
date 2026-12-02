include $(TOPDIR)/rules.mk

PKG_NAME:=airoha-en7581-mt7916-npu-firmware
PKG_RELEASE:=2

PKG_CONFIG_DEPENDS:=CONFIG_AIROHA_MT7916_TDMA_LENGTH_GUARD

include $(INCLUDE_DIR)/package.mk

define Package/airoha-en7581-mt7916-npu-firmware
  SECTION:=firmware
  CATEGORY:=Firmware
  TITLE:=Airoha EN7581 MT7916 NPU firmware
  DEPENDS:=@TARGET_airoha_an7581
endef

define Package/airoha-en7581-mt7916-npu-firmware/description
  Vendor 98K Airoha EN7581 NPU RV32 firmware (npu_rv32.bin + npu_data.bin)
  for MT7916 WiFi RX hardware offload.
endef

define Package/airoha-en7581-mt7916-npu-firmware/config
	config AIROHA_MT7916_TDMA_LENGTH_GUARD
		bool "Reject invalid MT7916 NPU TDMA packet lengths (experimental)"
		default n
		help
		  Drop packets whose RX length is at most the parsed header length
		  plus two bytes, before the vendor NPU can submit a wrapped TDMA
		  length. The original firmware files remain unchanged.
endef

define Build/Compile
	$(if $(CONFIG_AIROHA_MT7916_TDMA_LENGTH_GUARD),$(STAGING_DIR_HOST)/bin/python3 \
		./tools/tdma_length_guard.py ./files/en7581_MT7916_npu_rv32.bin \
		$(PKG_BUILD_DIR)/en7581_MT7916_npu_rv32.bin)
endef

define Package/airoha-en7581-mt7916-npu-firmware/install
	$(INSTALL_DIR) $(1)/lib/firmware/airoha
	$(INSTALL_DATA) $(if $(CONFIG_AIROHA_MT7916_TDMA_LENGTH_GUARD),$(PKG_BUILD_DIR),./files)/en7581_MT7916_npu_rv32.bin \
		$(1)/lib/firmware/airoha/en7581_MT7916_npu_rv32.bin
	$(INSTALL_DATA) ./files/en7581_MT7916_npu_data.bin \
		$(1)/lib/firmware/airoha/en7581_MT7916_npu_data.bin
endef

$(eval $(call BuildPackage,airoha-en7581-mt7916-npu-firmware))
