#!/bin/sh
# Sur le mini PC : fabrique /data/banc/u, un Ubuntu Server 26.04 complet
set -e; cd /data/banc; podman rm -f banc 2>/dev/null || true
podman run --name banc ubuntu:26.04 sh -ec '
export DEBIAN_FRONTEND=noninteractive; sed -i "s/^Types: deb$/Types: deb deb-src/" /etc/apt/sources.list.d/ubuntu.sources
apt-get update -q; apt-get install -yq ubuntu-server-minimal linux-image-generic openssh-server podman kexec-tools rt-tests 7zip sysbench stress-ng fio valkey-server gcc make bc python3 busybox-static zstd kmod dpkg-dev
mkdir -p /src /banc; cd /src; apt-get source -yq --download-only libzstd; dpkg-source --no-check -x libzstd_*.dsc zstd; systemctl disable valkey-server ssh || true
systemctl mask systemd-networkd-wait-online NetworkManager-wait-online; systemctl set-default multi-user.target'
rm -rf u; mkdir u; podman export banc | tar xf - -C u; podman rm banc; podman save -o u/banc/alpine.tar docker.io/library/alpine:latest
du -sh u; ls u/boot u/lib/modules; echo PRET
