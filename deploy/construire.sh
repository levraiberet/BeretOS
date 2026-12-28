#!/bin/bash
# construire.sh <version> : a lancer sur vela-build. Bureau, passerelle, racine puis image EFI dans out02/, a partir de src-0.2.tgz.
set -e
cd ~/beretos; rm -rf src02/bureau src02/rootfs src02/passerelle; tar xzf src-0.2.tgz -C src02 --no-same-permissions; rm -f out02/efi.log out02/bureau/*
export OUT=$HOME/beretos/out02
OUT=$OUT/bureau sh src02/bureau/build.sh > out02/bureau.log 2>&1 || { tail -20 out02/bureau.log; exit 1; }
# PASSERELLE=<binaire> : reprendre une version deja validee au lieu de compiler les sources du moment.
if [ -n "${PASSERELLE:-}" ]; then cp "$PASSERELLE" out02/bureau/passerelle; cp "${PASSERELLE}32" out02/bureau/passerelle32; cp "${PASSERELLE}-tls" out02/bureau/passerelle-tls; [ ! -f "${PASSERELLE}-gl" ] || cp "${PASSERELLE}-gl" out02/bureau/passerelle-gl; : > out02/passerelle.log; else OUT=$OUT/bureau sh src02/passerelle/build.sh > out02/passerelle.log 2>&1 || { tail -20 out02/passerelle.log; exit 1; }; fi
grep -hE 'warning|error' out02/bureau.log out02/passerelle.log || true
VERSION=$1-$(date -u +%Y%m%d%H%M) sh src02/rootfs/build.sh > out02/rootfs.log 2>&1
ROOTFS=$OUT/rootfs.cpio.zst EFI=$OUT/beretos.efi KERNEL_BUILD=$HOME/beretos/kernel/build.sh bash src02/deploy/make_efi.sh > out02/efi.log 2>&1
tail -1 out02/efi.log
