#!/bin/bash
# beretos.sh <nom> : mesures sous BeretOS, dans le meme Ubuntu ouvert en chroot
U=/data/banc/u; cd /; rm -f $U/banc/$1.txt $U/banc/$1-repos.txt
echo "demarrage_s $(awk '{print $1/1000}' /run/beretos/boot_ms)" > $U/banc/$1-repos.txt
sh /data/banc/s/repos.sh $U/banc/$1-repos.txt podman
for d in proc sys dev dev/shm tmp; do mkdir -p $U/$d; mount --bind /$d $U/$d; done
cp /data/banc/s/bench.sh $U/banc/
chroot $U /bin/bash /banc/bench.sh $1
for d in tmp dev/shm dev sys proc; do umount $U/$d; done
echo FINI >> $U/banc/$1.txt
