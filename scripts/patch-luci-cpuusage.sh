#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# 将 LuCI getCPUUsage RPC 改指向 /sbin/cpuusage（显示 USR/SYS 与各核占用）
# 参考自 ztb666ai/Actions-OpenWrt-AN758X

set -uo pipefail

PONWRT_DIR="${PONWRT_DIR:-.}"
OLD_FIX="popen('top -n1"
NEW_FIX="popen('sh /sbin/cpuusage')"
NEW_CALL="${NEW_FIX};"

if ! cd "$PONWRT_DIR" 2>/dev/null; then
	echo "Warning: invalid PONWRT_DIR ($PONWRT_DIR), skipping LuCI cpuusage patch"
	exit 0
fi

if [ ! -f files/sbin/cpuusage ]; then
	echo "Warning: files/sbin/cpuusage not found, skipping LuCI cpuusage patch"
	exit 0
fi

TARGETS=()
while IFS= read -r f; do
	[ -n "$f" ] && TARGETS+=("$f")
done < <(find -L feeds -type f -path '*rpcd/ucode/luci' 2>/dev/null | sort)

if [ "${#TARGETS[@]}" -eq 0 ]; then
	echo "Warning: no *rpcd/ucode/luci found under feeds/, skipping LuCI cpuusage patch"
	exit 0
fi

patched=0
for f in "${TARGETS[@]}"; do
	grep -q 'getCPUUsage' "$f" 2>/dev/null || continue

	if grep -qF "$NEW_FIX" "$f"; then
		echo "[OK] Already patched getCPUUsage in $f"
		patched=$((patched + 1))
		continue
	fi

	if ! grep -qF "$OLD_FIX" "$f"; then
		echo "Warning: getCPUUsage in $f does not match expected pattern, skipping"
		continue
	fi

	sed -i "s@popen('top -n1[^;]*;@${NEW_CALL}@" "$f"
	if grep -qF "$NEW_FIX" "$f"; then
		echo "[OK] Patched getCPUUsage -> /sbin/cpuusage in $f"
		patched=$((patched + 1))
	else
		echo "Warning: sed replacement did not take effect on $f"
	fi
done

echo "LuCI cpuusage patch completed ($patched file(s) updated)."
exit 0
