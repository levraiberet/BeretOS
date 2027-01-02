#!/bin/sh
# Sur le PC (Git Bash) : archive les sources pour le serveur de construction -> %TEMP%\src-exe.tgz
cd "$(dirname "$0")/.." && tar --force-local -czf "$(cygpath -u "$TEMP")/src-exe.tgz" passerelle bureau/gfx.c bureau/gfx_boucles.c bureau/gfx_boucles.h bureau/bureau.h
