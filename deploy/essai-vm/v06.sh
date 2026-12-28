# 0.6 dans la VM : son en boucle, gel des applications, prechargement bride, connexion directe chiffree.
v() { echo "--- $*"; }
until [ -e /run/beretos/storage.ready ]; do sleep 1; done
v version; cat /etc/beretos-version /run/beretos/boot_ms
v son; i=0; until lsmod | grep -q snd_aloop || [ $i -gt 30 ]; do sleep 1; i=$((i+1)); done; cat /proc/asound/cards
v prechargement; i=0; until [ -d /sys/fs/cgroup/precharge ] || [ $i -gt 30 ]; do sleep 1; i=$((i+1)); done
cat /sys/fs/cgroup/precharge/cpu.max; echo "processus : $(wc -l < /sys/fs/cgroup/precharge/cgroup.procs)"; cat /sys/fs/cgroup/precharge/cpu.stat | head -1
v groupes; ls -d /sys/fs/cgroup/*/
v atelier; atelier vim --version | head -1; atelier sh -c 'cat /etc/hosts | head -2; gcc --version | head -1'
v tls; SSH_CONNECTION="127.0.0.1 1 127.0.0.1 22" beretos-bureau --direct > /tmp/d 2> /tmp/d.err & sleep 2; cut -c1-22 /tmp/d; cat /tmp/d.err
v bureau; ps | grep '[b]eretos-bureau'; tail -5 /var/log/bureau.log; cat /data/beretos/bureau.conf 2>/dev/null
v podman; podman info > /dev/null && echo ok
v sante; cat /run/beretos/health; free -m | head -2; dmesg | grep -iE "oops|bug:|call trace|segfault" | head
