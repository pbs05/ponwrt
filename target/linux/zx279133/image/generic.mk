ZX279133_USB_PACKAGES := \
	block-mount usbutils \
	kmod-usb3 kmod-usb-ledtrig-usbport \
	kmod-usb-storage kmod-usb-storage-uas \
	kmod-fs-ext4 kmod-fs-vfat kmod-fs-exfat kmod-fs-ntfs3 \
	kmod-nls-cp437 kmod-nls-iso8859-1 kmod-nls-utf8 kmod-nls-cp936

define Device/zte_g7611v2
  $(call Device/FitImage)
  DEVICE_VENDOR := ZTE
  DEVICE_MODEL := ZXHN G7611V2
  SOC := zx279133
  BLOCKSIZE := 128k
  PAGESIZE := 2048
  KERNEL_IN_UBI := 1
  IMAGES := sysupgrade.bin factory-ubi.bin
  IMAGE/sysupgrade.bin := sysupgrade-tar | append-metadata
  IMAGE/factory-ubi.bin := append-ubi
  DEVICE_PACKAGES += kmod-gpio-button-hotplug $(ZX279133_USB_PACKAGES) \
	mtd nand-utils ubi-utils \
	kmod-mt7915e kmod-mt7916-firmware wpad-basic-mbedtls \
	kmod-nft-bridge kmod-nf-conntrack-bridge kmod-nft-offload \
	kmod-zx279133-xpon airoha-ponctl airoha-pond
endef
TARGET_DEVICES += zte_g7611v2

define Device/zte_g7615av5
  $(call Device/FitImage)
  DEVICE_VENDOR := ZTE
  DEVICE_MODEL := ZXHN G7615AV5
  SOC := zx279133
  BLOCKSIZE := 128k
  PAGESIZE := 2048
  KERNEL_IN_UBI := 1
  IMAGES := sysupgrade.bin factory-ubi.bin
  IMAGE/sysupgrade.bin := sysupgrade-tar | append-metadata
  IMAGE/factory-ubi.bin := append-ubi
  DEVICE_PACKAGES += kmod-gpio-button-hotplug $(ZX279133_USB_PACKAGES) \
	mtd nand-utils ubi-utils \
	kmod-mt7915e kmod-mt7916-firmware wpad-basic-mbedtls \
	kmod-nft-bridge kmod-nf-conntrack-bridge kmod-nft-offload \
	kmod-zx279133-xpon airoha-ponctl airoha-pond
endef
TARGET_DEVICES += zte_g7615av5
