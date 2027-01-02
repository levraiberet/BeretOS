#!/bin/sh
# Every subcommand of `beretos`, in the test VM (deploy/essai-vm.sh, SUITE=): expected text, exit code, and no French left.
R=0 N=0 PATH=$(cd "$(dirname "$0")" && pwd):$PATH T=$(mktemp -d)
ok() { # expected-code "expected text" command...
	c=$1 t=$2; shift 2; timeout 40 "$@" > "$T/o" 2>&1 < "${IN:-/dev/null}"; r=$?; N=$((N + 1))
	if [ $r != "$c" ] || { [ -n "$t" ] && ! grep -qF -- "$t" "$T/o"; } || grep -qE "not found|n'est|impossible|usage :|inconnu|[éèàç]" "$T/o"; then R=$((R + 1)); echo "RATE $* (code $r, expected $c, '$t')"; head -5 "$T/o"; fi
}
ok 0 "Everyday" beretos help
for x in status run app wifi update sleep light config desktop disk bios flame access firewall permissions ai tools; do ok 0 "Usage: beretos $x" beretos help $x; ok 0 "Usage: beretos $x" beretos $x --help; done
ok 0 "." beretos version
ok 2 "unknown command" beretos bogus
ok 0 "Health" beretos status
ok 0 "docker-api" beretos config
ok 2 "unknown setting" beretos config nothing
ok 0 "" beretos config preload off;  ok 0 "off" beretos config preload
ok 0 "" beretos config preload on;   ok 0 "on" beretos config preload
ok 0 "" beretos config ai-access read-only; ok 0 "read-only" beretos config ai-access; ok 0 "" beretos config ai-access full
beretos config preload maybe > /dev/null 2>&1 && { echo "RATE wrong value accepted"; R=$((R + 1)); }
ok 0 "Profile server applied" beretos config --profile server
ok 0 "Profile desktop applied" beretos config --profile desktop
ok 2 "profiles:" beretos config --profile other
ok 0 "Firewall is off" beretos firewall
ok 0 "Port 8080 allowed from 192.168.0.0/16" beretos firewall allow 8080 --from 192.168.0.0/16
ok 0 "Firewall is on" beretos firewall on
ok 0 "8080" beretos firewall status
ok 1 "invalid port" beretos firewall allow 99999
ok 1 "is not open" beretos firewall close 81
ok 0 "Port 8080 closed" beretos firewall close 8080 --from 192.168.0.0/16
ok 0 "Firewall is off" beretos firewall off
ssh-keygen -q -t ed25519 -N '' -f "$T/k"
ok 0 "Saved: alice" beretos access add alice --role read-only --for 2h --key "$T/k.pub"
ok 0 "alice" beretos access list; ok 0 "read-only" beretos access list; ok 0 "until" beretos access list
ok 0 "Saved: alice" beretos access change alice --role container:web
ok 0 "container:web" beretos access
ok 0 "alice can no longer connect" beretos access remove alice
ok 2 "--role is missing" beretos access add bob
ok 2 "unknown role" beretos access add bob --role king
echo nothing > "$T/bad"; ok 1 "not an SSH public key" beretos access add bob --role ai --key "$T/bad"
ok 0 "Installed" beretos update
ok 0 "Never sleeps" beretos sleep
ok 0 "" beretos sleep after 30; ok 0 "30 idle minutes" beretos sleep; ok 0 "" beretos sleep never; ok 0 "Never sleeps" beretos sleep
ok 2 "must be a number" beretos sleep after soon
ok 0 "Setting" beretos light
ok 0 "" beretos light brightness 40; ok 0 "brightness 40" beretos light; ok 0 "" beretos light brightness 100
ok 2 "unknown color" beretos light set brown
ok 0 "Desktop is" beretos desktop
ok 0 "NAME" beretos disk list
ok 1 "is not a block device" beretos disk format /dev/nothing
ok 0 "No model is running" beretos ai
ok 0 "Wi-Fi is off" beretos wifi status
ok 2 "the name of the network is missing" beretos wifi connect
ok 2 "unknown option" beretos run --foo x.exe
ok 2 "the program is missing" beretos run
ok 2 "is missing" beretos permissions
ok 0 "memory used" beretos flame; ! beretos flame | grep -q "$(printf '\033')" || { echo "RATE colors in a pipe"; R=$((R + 1)); }
ok 0 "on" beretos config suggestions; ok 0 "suggestions = off" beretos config suggestions off; ok 0 "suggestions = on" beretos config suggestions on
ok 0 "" beretos flame memory --output "$T/m.svg"; [ -s "$T/m.svg" ] || { echo "RATE flame graph not written"; R=$((R + 1)); }
# Tab completion, colors, and the sandbox options
ok 0 "status" beretos __complete 1 ""
ok 0 "firewall" beretos __complete 1 fire
ok 0 "--read-only" beretos __complete 2 run --r
ok 0 "allow" beretos __complete 2 firewall ""
ok 1 "Desktop software is not installed" beretos app list
E=$(printf '\033'); N=$((N + 1))
! beretos status | grep -q "$E" || { echo "RATE colors in a pipe"; R=$((R + 1)); }
if command -v script > /dev/null; then
	N=$((N + 2))
	script -qec "beretos help" /dev/null | grep -q "$E" || { echo "RATE no color in a terminal"; R=$((R + 1)); }
	script -qec "beretos flame" /dev/null | grep -q "48;2;" || { echo "RATE no graph in a terminal"; R=$((R + 1)); }
	! NO_COLOR=1 script -qec "beretos help" /dev/null | grep -q "$E" || { echo "RATE NO_COLOR ignored"; R=$((R + 1)); }
fi
for o in --internet-only --local-only --no-folder --read-only; do ok 2 "the program is missing" beretos run $o; done
rm -rf "${T:?}"
echo "$N checks, $R failed"; [ $R = 0 ]
