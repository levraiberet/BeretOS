#!/bin/sh
# Essais natifs sur un PC Linux x86-64 : protection thermique (faux sysfs) et cout CPU de
# l'ecran d'etat, avec le busybox de l'image (chroot dans un espace de noms).
set -u
T=$HOME/beretos/rootfs/test/native
R=$HOME/beretos/rootfs/work/root
BB="$R/lib/ld-musl-x86_64.so.1 --library-path $R/lib:$R/usr/lib $R/bin/busybox"
mkdir -p "$T/pstate" "$T/hwmon/hwmon0" "$T/hwmon/hwmon1"
echo 0 > "$T/pstate/no_turbo"
echo 100 > "$T/pstate/max_perf_pct"
echo coretemp > "$T/hwmon/hwmon0/name"
echo 70000 > "$T/hwmon/hwmon0/temp1_input"
echo acpitz > "$T/hwmon/hwmon1/name"
echo -263000 > "$T/hwmon/hwmon1/temp1_input"
: > "$T/thermal.log"
rm -f -- "$HOME/beretos/rootfs/test/native/state.turbo"
sed "s|^\. /usr/lib/beretos/common.sh|. $R/usr/lib/beretos/common.sh|" "$R/usr/lib/beretos/thermal.sh" > "$T/thermal.sh"

mkdir -p "$T/rapl" "$T/memo"; rm -f "$T/memo/puissance"
echo 28000000 > "$T/rapl/constraint_0_max_power_uw"; echo 28000000 > "$T/rapl/constraint_0_power_limit_uw"
echo 35000000 > "$T/rapl/constraint_1_power_limit_uw"; echo 27983872 > "$T/rapl/constraint_0_time_window_us"
echo 1000000 > "$T/rapl/energy_uj"; mkdir -p "$T/run"; : > "$T/run/storage.ready"
sed -i "s|/run/beretos/storage.ready|$T/run/storage.ready|" "$T/thermal.sh"
lance() { RAPL=$T/rapl MEMO=$T/memo/puissance PSTATE=$T/pstate HWMON=$T/hwmon STATE=$T/state THERMAL_LOG=$T/thermal.log PERIOD=1 CHAUFFE=${CHAUFFE:-0} $BB sh "$T/thermal.sh" 2>/dev/null & P=$!; }
show() { echo "$1 : no_turbo=$(cat "$T/pstate/no_turbo") max=$(cat "$T/pstate/max_perf_pct") limite=$(($(cat "$T/rapl/constraint_0_power_limit_uw") / 1000000)) W garde=$(cat "$T/memo/puissance" 2>/dev/null) | $(cat "$T/state")"; }
tire() { for _ in $(seq $(($2 * 10))); do echo $(($(cat "$T/rapl/energy_uj") + $1 * 100000)) > "$T/rapl/x"; mv "$T/rapl/x" "$T/rapl/energy_uj"; sleep 0.1; done; } # tire <watts> <secondes>
t() { echo $1 > "$T/hwmon/hwmon0/temp1_input"; }
lance
sleep 2; show "70 C, au repos : reste a 15 W"
tire 40 6; show "70 C, pleine charge : monte"
t 93000; sleep 3; show "93 C : baisse vite, secours"
t 87000; sleep 8; show "87 C : jusqu'au plancher de 7 W"
t 89000; sleep 9; show "89 C au plancher : secours jusqu'a 30 %"
t 80000; sleep 3; show "80 C (hysteresis, inchange)"
t 72000; sleep 10; show "72 C au repos : vitesse rendue, limite gardee"
kill $P; lance; sleep 2; show "redemarrage : limite retenue"
t 60000; tire 60 26; show "ventilateur nettoye, en charge : remonte a 28 W"
kill $P
echo 20 > "$T/memo/puissance"; t 100000; CHAUFFE=6; lance; sleep 4; show "demarrage brulant : limite baissee, rien d'appris"
t 70000; sleep 4; show "apres la premiere minute : 20 W retrouves"
kill $P
tail -5 "$T/thermal.log"

echo "== cout CPU de l'ecran (100 rafraichissements natifs, sans attente)"
cat > "$T/inner.sh" <<EOF
mount --rbind /proc $R/proc
mount --rbind /sys $R/sys
mount --rbind /dev $R/dev
mount -t tmpfs run $R/run
mkdir -p $R/run/beretos
echo ok > $R/run/beretos/health
echo lo > $R/run/beretos/iface
: > $R/run/out
TIMEFORMAT='%R s reel, %U s user, %S s sys'
time chroot $R /bin/sh -c 'SCREEN_TTY=/run/out SCREEN_ITER=100 SCREEN_PERIOD=0 /bin/sh /usr/lib/beretos/screen.sh'
tail -c 700 $R/run/out
echo
EOF
unshare -Urmpf --mount-proc bash "$T/inner.sh"
