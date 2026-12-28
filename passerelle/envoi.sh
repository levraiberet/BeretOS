#!/bin/sh
# Sur le PC (Git Bash) : archive les sources pour vela-build -> %TEMP%\src-exe.tgz
cd "$(dirname "$0")/.." && tar --force-local -czf "$(cygpath -u "$TEMP")/src-exe.tgz" passerelle bureau/gfx.c bureau/bureau.h
