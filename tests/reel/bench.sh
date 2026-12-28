#!/bin/bash
# Mesures identiques sous BeretOS (chroot) et sous Ubuntu (demarrage reel) : memes binaires, noyau et reglages differents.
# usage : bench.sh <nom>   -> /banc/<nom>.txt, lignes « mesure valeur »
R=/banc/$1.txt; W=/banc/travail; mkdir -p $W; : > $R
T=$(for z in /sys/class/thermal/thermal_zone*; do [ "$(cat $z/type)" = x86_pkg_temp ] && echo $z/temp; done)
E=/sys/class/powercap/intel-rapl:0
frais() { for _ in $(seq 60); do [ "$(cat $T)" -le 46000 ] && break; sleep 1; done; }
note() { echo "$1 $2" >> $R; }
fois() { local n=$1 nom=$2; shift 2; for _ in $(seq $n); do frais; note "$nom" "$("$@")"; done; }
duree() { local a=$(date +%s.%N); "$@" > /dev/null 2>&1 || echo ECHEC >> $R; echo "$(date +%s.%N) - $a" | bc; }
note noyau "$(uname -r)"; for f in $E/constraint_[01]_power_limit_uw; do note limite "$(cat $f)"; done
z7() { 7z b 1 -mmt4 | awk '/^Tot/{print $NF}'; }
cpu1() { sysbench cpu --threads=1 --time=5 run | awk '/events per second/{print $4}'; }
cpu4() { sysbench cpu --threads=4 --time=8 run | awk '/events per second/{print $4}'; }
mem() { sysbench memory --threads=4 --memory-block-size=1M --memory-total-size=1T --time=4 run | sed -n 's/.*(\([0-9.]*\) MiB.*/\1/p'; }
sng() { stress-ng --$1 $2 -t 5 --metrics-brief 2>&1 | awk -v n=$1 '$4==n{print $9}'; }
hack() { hackbench -g 8 -l 3000 | awk '/Time/{print $2}'; }
compil() { cd /src/zstd && make -s clean > /dev/null 2>&1; sync; local a; a=$(duree make -s -j4 -C programs zstd BACKTRACE=0); echo $a; cd /; }
sql() { valkey-benchmark -q --csv -t $1 -n 400000 -c 50 | awk -F'"' -v t=$2 '$2==t{print $4}'; }
io() { fio --name=x --filename=$W/fio --size=1G --direct=1 --ioengine=libaio --runtime=8 --time_based --output-format=json "$@" | python3 -c 'import json,sys; j=json.load(sys.stdin)["jobs"][0]; r=j["read"] if j["read"]["io_bytes"] else j["write"]; print(round(r["iops"]), round(r["bw"]/1024))'; }
fois 2 7zip_mips z7
fois 3 cpu_1coeur cpu1
fois 3 cpu_4fils cpu4
fois 3 memoire_mio_s mem
fois 3 compilation_s compil
fois 5 hackbench_s hack
fois 3 creation_processus_s sng fork 2
fois 3 changements_contexte_s sng switch 2
fois 3 appels_get_s sng get 4
fois 3 fautes_page_s sng fault 4
valkey-server --save '' --appendonly no --daemonize yes > /dev/null; sleep 1
fois 3 valkey_set_s sql set SET; fois 3 valkey_get_s sql get GET; valkey-cli shutdown nosave > /dev/null 2>&1
io --rw=write --bs=1M --iodepth=8 > /dev/null
fois 2 disque_lecture_4k io --rw=randread --bs=4k --iodepth=32
fois 2 disque_lecture_4k_1 io --rw=randread --bs=4k --iodepth=1
fois 2 disque_lecture_suite io --rw=read --bs=1M --iodepth=8
fois 2 disque_ecriture_fsync io --rw=randwrite --bs=4k --iodepth=1 --fsync=1
# Etape qui a fige BeretOS le 27/12 : decoupee, chaque debut est ecrit sur le disque avant d'essayer
rm -rf $W/fio
etape() { note essai "$1"; sync; }
lat() { cyclictest -q -m -p 80 -t4 -i 1000 -D 15 | awk '{for(i=1;i<=NF;i++){if($i=="Avg:"){a+=$(i+1)} if($i=="Max:"&&$(i+1)>m)m=$(i+1)}} END{print a/NR, m}'; }
frais; etape latence_seule; note latence_seule_us "$(lat)"
frais; etape charge_seule; stress-ng --cpu 4 -t 20 > /dev/null 2>&1; note charge_seule ok
frais; etape les_deux; stress-ng --cpu 4 -t 19 > /dev/null 2>&1 & sleep 1; note latence_charge_us "$(lat)"; wait
note fin "$(cat $T)"; sync
