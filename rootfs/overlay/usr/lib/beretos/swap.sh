#!/bin/sh
# swap.sh plus : la memoire manque, ajouter un swap compresse (zstd) de la moitie de la RAM. Lance par gardien (PSI).
# swap.sh moins : il est vide et la memoire est revenue, le retirer. Lance par beretos-veille garde.
. /usr/lib/beretos/common.sh
Z=/run/beretos/swap-plus
case $1 in
plus)
	mkdir "$Z" 2>/dev/null || exit 0 # un seul a la fois
	n=$(cat /sys/class/zram-control/hot_add) || { rmdir "$Z"; exit 1; }
	b=/sys/block/zram$n
	echo zstd > "$b/comp_algorithm"
	if echo "$(($(awk '/^MemTotal/ {print $2}' /proc/meminfo) / 2))K" > "$b/disksize" && mkswap "/dev/zram$n" > /dev/null && swapon -p 50 "/dev/zram$n"; then
		echo "$n" > "$Z/n"; log "memoire : swap compresse agrandi"
	else echo 1 > "$b/reset"; echo "$n" > /sys/class/zram-control/hot_remove; rmdir "$Z"; log "memoire : swap non agrandi"; fi ;;
moins)
	read -r n 2>/dev/null < "$Z/n" || exit 0
	u=$(awk -v d="/dev/zram$n" '$1 == d {print $4}' /proc/swaps)
	[ "${u:-1}" -lt 65536 ] && awk '/^MemTotal/ {t = $2} /^MemAvailable/ {a = $2} END {exit !(a > t / 2)}' /proc/meminfo || exit 0
	swapoff "/dev/zram$n" && echo 1 > "/sys/block/zram$n/reset" && echo "$n" > /sys/class/zram-control/hot_remove && rm -r "$Z" && log "memoire : swap compresse reduit" ;;
esac
