RAMFS_COPY_BIN='nandwrite flash_erase'

REQUIRE_IMAGE_METADATA=1

CI_UBIPART="kernel2"
CI_KERNPART="kernel"
CI_ROOTPART="rootfs"
CI_SKIP_KERNEL_MTD=1

platform_check_image() {
	[ "$#" -gt 1 ] && return 1
	return 0
}

platform_do_upgrade() {
	local board=$(board_name)

	case "$board" in
		zte,g7615-cmcc|\
		zte,g7615-ct|\
		zte,hx5-fm1pro)
			nand_do_upgrade "$1"
			;;
		*)
			nand_do_upgrade "$1"
			;;
	esac
}
