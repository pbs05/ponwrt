#!/bin/sh
# PPPoE 重拨后自动校准 firewall4 flowtable ft，防止竞态导致 pppoe-* 丢失或硬件卸载静默回退
# 依赖 /var/lock/fw4-offload-check.lock 合并并发事件，延迟 3s 避让 20-firewall，健康时零重载
DEV="$1"
IFACE="$2"

case "$DEV" in
	pppoe-*) ;;
	*) exit 0 ;;
esac

/etc/init.d/firewall enabled 2>/dev/null || exit 0
[ "$(uci -q get firewall.@defaults[0].flow_offloading)" = "1" ] || exit 0

if [ -n "$IFACE" ]; then
	fw4 -q network "$IFACE" >/dev/null 2>&1 || exit 0
fi

(
	exec 9>/var/lock/fw4-offload-check.lock
	flock -n 9 || exit 0

	# 等待正常 20-firewall 热插拔重载完成，避免制造并发冲突
	sleep 3
	[ -d "/sys/class/net/$DEV" ] || exit 0

	ft_out=$(nft list flowtable inet fw4 ft 2>/dev/null)
	need_reload=0

	if [ -z "$ft_out" ]; then
		need_reload=1
	elif ! printf '%s\n' "$ft_out" | grep -qw "\"${DEV}\""; then
		need_reload=1
	elif [ "$(uci -q get firewall.@defaults[0].flow_offloading_hw)" = "1" ] && \
	     ! printf '%s\n' "$ft_out" | grep -qw "flags offload"; then
		need_reload=1
	fi

	[ "$need_reload" = "1" ] || exit 0

	logger -t fw4-offload "flowtable ft missing ${DEV} or hw offload flag; reloading firewall"
	/etc/init.d/firewall reload >/dev/null 2>&1
) </dev/null >/dev/null 2>&1 &

exit 0
