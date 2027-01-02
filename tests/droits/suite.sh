#!/bin/sh
# Dans la VM d'essai (deploy/essai-vm.sh, SUITE=) : les services tournent-ils vraiment avec leurs droits limites ?
D=$(dirname "$0"); R=0
dit() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "RATE $2"; R=1; fi; }
etat() { awk -v c="$2:" '$1==c{print $2}' "/proc/$1/status"; }
droits() { # nom compte capacites : chaque processus de ce nom
	l=$(pidof "$1"); [ -n "$l" ]; dit $? "$1 tourne"
	for p in $l; do echo "     $1 : compte $(etat $p Uid) droits $(etat $p CapEff)"; [ "$(etat $p Uid)" = "$2" ] && [ "$(etat $p CapEff)" = "$3" ] && [ "$(etat $p Seccomp)" = 2 ] && [ "$(etat $p NoNewPrivs)" = 1 ]; dit $? "$1 : compte et droits"; done
}
droits udhcpc 101 0000000000003400
droits syslogd 0 0000000000000000
i=0; while [ -z "$(pidof ntpd)" ] && [ $i -lt 40 ]; do sleep 1; i=$((i + 1)); done
droits ntpd 0 0000000002000000
ip -4 addr show dev eth0 | grep -q 'inet '; dit $? "adresse obtenue par le service sans root"
ip route | grep -q '^default'; dit $? "route"
grep -q nameserver /etc/resolv.conf; dit $? "serveur de noms"
[ -s /run/beretos/server ]; dit $? "serveur lisible au nom habituel"
logger essai-droits; sleep 0.3; grep -q essai-droits /var/log/messages; dit $? "journal"
kill "$(pidof syslogd)"; sleep 3; [ -n "$(pidof syslogd)" ]; dit $? "service relance"
sh "$D/services.sh" || R=1
grep -hi 'borne\|refus\|denied' /var/log/*.log | sort | uniq -c | head
exit $R
