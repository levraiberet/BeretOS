#!/bin/sh
# reprise apres l'echec de kdump-tools (il ne s'installe pas dans un conteneur)
set -e; cd /data/banc; podman commit -q banc bancimg; podman rm banc
podman run --name banc bancimg sh -ec '
export DEBIAN_FRONTEND=noninteractive; rm -f /etc/kernel/postinst.d/kdump-tools
dpkg --configure -a; apt-get purge -yq kdump-tools
mkdir -p /src /banc; cd /src; apt-get source -yq --download-only libzstd; dpkg-source --no-check -x libzstd_*.dsc zstd; systemctl disable valkey-server ssh || true
systemctl mask systemd-networkd-wait-online NetworkManager-wait-online; systemctl set-default multi-user.target'
rm -rf u; mkdir u; podman export banc | tar xf - -C u; podman rm banc; podman rmi bancimg; podman save -o u/banc/alpine.tar docker.io/library/alpine:latest
du -sh u; ls u/boot u/lib/modules; echo PRET
