#!/bin/sh
# Re-apply the feed patches after "./scripts/feeds update -a" (which resets feeds).
# Usage: sh board/apply-feeds-patches.sh
set -e
TOP=$(cd "$(dirname "$0")/.." && pwd)

apply_feed() {
	local feed="$1" pattern="$2"
	local dir="$TOP/feeds/$feed"
	[ -d "$dir" ] || return 0
	cd "$dir"
	for p in "$TOP"/board/$pattern; do
		[ -f "$p" ] || continue
		if patch -p1 --dry-run -R -s -f < "$p" >/dev/null 2>&1; then
			echo "already applied: $(basename "$p")"
		else
			patch -p1 < "$p"
			echo "applied: $(basename "$p")"
		fi
	done
}

apply_feed pon_drivers 'airoha-paged-bosa-*.patch'
apply_feed pon_userspace 'airoha-ponctl-*.patch'
apply_feed pon_userspace 'airoha-pond-*.patch'
