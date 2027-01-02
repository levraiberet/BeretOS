#!/bin/sh
# Compile gardien, beretos-mcp, beretos-bios, beretos-flamme et borne dans la racine Alpine du bureau (bureau/build.sh doit etre passe avant). Sortie : $OUT
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
SDK=${SDK:-${HOME:?}/beretos/bureau/sdk}
OUT=${OUT:-${HOME:?}/beretos/out/conteneurs}
W=${HOME:?}/beretos/rootfs/work
mkdir -p "$SDK/gardien" "$OUT"
cp "$HERE/gardien.c" "$HERE/../ia/mcp.c" "$HERE/../bios/bios.c" "$HERE/../mesure/flamme.c" "$HERE/borne.c" "$SDK/gardien/"
[ -e "$SDK/usr/lib/libsqlite3.so.0" ] || unshare -Ur "$W/apk/sbin/apk.static" --root "$SDK" --arch x86_64 --keys-dir "$W/mini/etc/apk/keys" --repositories-file "$W/repositories" add sqlite-libs > /dev/null 2>&1 || true
unshare -Ur --map-root-user chroot "$SDK" /bin/sh -c "cd /gardien && gcc -O2 -s -march=${MARCH:-x86-64-v2} -std=gnu17 -Wall -Wextra -o gardien gardien.c -l:libsqlite3.so.0 && gcc -O2 -s -march=${MARCH:-x86-64-v2} -std=gnu17 -Wall -Wextra -o beretos-mcp mcp.c -l:libsqlite3.so.0 && gcc -O2 -s -march=${MARCH:-x86-64-v2} -std=gnu17 -D_GNU_SOURCE -Wall -Wextra -o beretos-bios bios.c && gcc -O2 -s -march=${MARCH:-x86-64-v2} -std=gnu17 -Wall -Wextra -o beretos-flamme flamme.c -lm && gcc -Os -s -march=${MARCH:-x86-64-v2} -std=gnu17 -D_GNU_SOURCE -Wall -Wextra -o borne borne.c"
cp "$SDK/gardien/gardien" "$SDK/gardien/beretos-mcp" "$SDK/gardien/beretos-bios" "$SDK/gardien/beretos-flamme" "$SDK/gardien/borne" "$OUT/"
ls -l "$OUT"
