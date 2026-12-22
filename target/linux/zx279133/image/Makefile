include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/image.mk

define Device/Default
  PROFILES := Default
  KERNEL_LOADADDR := 0x80200000
  DEVICE_DTS = $$(SOC)-$(lastword $(subst _, ,$(1)))
  DEVICE_DTS_CONFIG := config-1
  DEVICE_DTS_DIR := ../dts
  IMAGES := sysupgrade.bin
  IMAGE/sysupgrade.bin := sysupgrade-tar | append-metadata
endef

define Build/fit-zx133
	$(call Build/fit-its,$(1))
	sed -i -E 's/#address-cells = <1>;/#address-cells = <2>;/g' $@.its
	sed -i -E 's/(load|entry) = <(0x[0-9a-fA-F]+)>;/\1 = <0x0 \2>;/g' $@.its
	$(call Build/fit-image,$(1))
endef

define Device/FitImage
  KERNEL_SUFFIX := -uImage.itb
  KERNEL = kernel-bin | libdeflate-gzip | fit-zx133 gzip $$(KDIR)/image-$$(DEVICE_DTS).dtb
  KERNEL_INITRAMFS = kernel-bin | libdeflate-gzip | fit-zx133 gzip $$(KDIR)/image-$$(DEVICE_DTS).dtb
  KERNEL_NAME := Image
endef

include $(SUBTARGET).mk

$(eval $(call BuildImage))
