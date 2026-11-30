#!/bin/sh
# Re-apply the feed patches after "./scripts/feeds update -a" (which resets feeds).
# Usage: sh board/apply-feeds-patches.sh
set -e
TOP=$(cd "$(dirname "$0")/.." && pwd)
F="$TOP/feeds/pon_drivers"
cd "$F"
for p in "$TOP"/board/airoha-paged-bosa-*.patch; do
	[ -f "$p" ] || continue
	if patch -p1 --dry-run -R -s -f < "$p" >/dev/null 2>&1; then
		echo "already applied: $(basename "$p")"
	else
		patch -p1 < "$p"
		echo "applied: $(basename "$p")"
	fi
done
