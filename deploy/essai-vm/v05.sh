# 0.5 dans la VM : logiciels, multi-coeurs de squashfs, connexion directe chiffree, prechargement.
v() { echo "--- $*"; }
until [ -e /run/beretos/storage.ready ]; do sleep 1; done
v atelier; atelier vim --version | head -1; atelier sh -c 'cat /etc/hosts; cat /etc/machine-id; gcc --version | head -1'
v tls; SSH_CONNECTION="127.0.0.1 1 127.0.0.1 22" beretos-bureau --direct > /tmp/d 2> /tmp/d.err & sleep 2
cut -c1-30 /tmp/d; p=$(cut -d' ' -f3 /tmp/d); atelier python3 -c "import socket,time; s=socket.create_connection(('127.0.0.1',$p)); time.sleep(2)"; cat /tmp/d.err; cat /proc/net/tls_stat | head -4
v wifi; cat /etc/modprobe.d/beretos.conf | tail -1; modprobe iwlmvm; cat /sys/module/iwlmvm/parameters/power_scheme
v precharge; i=0; until grep -q precharge /var/log/messages || [ $i -gt 60 ]; do sleep 2; i=$((i+1)); done; grep precharge /var/log/messages; free -m | head -2
v sante; cat /run/beretos/health /run/beretos/boot_ms; dmesg | grep -iE "oops|bug:|call trace" | head
