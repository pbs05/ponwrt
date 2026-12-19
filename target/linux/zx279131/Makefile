include $(TOPDIR)/rules.mk

ARCH:=aarch64
BOARD:=zx279131
BOARDNAME:=ZTE ZX279131 (Cortex-A53)
FEATURES:=squashfs nand usb gpio ramdisk fpu pcie
CPU_TYPE:=cortex-a53
SUBTARGETS:=generic
KERNELNAME:=Image dtbs

KERNEL_PATCHVER:=6.18

include $(INCLUDE_DIR)/target.mk

DEFAULT_PACKAGES += \
	uboot-envtools \
	zx-bootweb-ctl

$(eval $(call BuildTarget))
