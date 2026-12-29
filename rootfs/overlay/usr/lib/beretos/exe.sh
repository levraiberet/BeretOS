#!/bin/sh
# exe.sh oui|non : le noyau reconnait les programmes Windows et les confie a la passerelle. Un .exe se lance alors comme
# n'importe quel programme (./outil.exe, find -exec, PATH, services), sans intermediaire au repos.
B=/proc/sys/fs/binfmt_misc
[ -e $B/register ] || mount -t binfmt_misc binfmt_misc $B 2>/dev/null
[ ! -e $B/exe ] || echo -1 > $B/exe
[ "$1" = oui ] || exit 0
echo ':exe:M::MZ::/usr/bin/passerelle:' > $B/register
