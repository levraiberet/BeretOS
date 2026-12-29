# Execute dans la VM par essai-vm.sh : logiciels du SSD, retour vers le systeme, persistance, son.
v() { echo "--- $*"; }
until [ -e /run/beretos/storage.ready ]; do sleep 1; done
mkdir -p /tmp/essai/sortie /data/z; cd /data/z
v atelier; atelier true; echo "code $?"; mount | grep -E "squashfs|overlay on /atelier"
printf '#include <stdio.h>\nint main(void){puts("bonjour du mini PC");}\n' > a.c
v gcc; atelier sh -c 'gcc -Wall a.c -o a && ./a; pwd; id -u; cat /etc/resolv.conf | wc -l'
v outils; atelier sh -c 'for c in "vim --version" "emacs --version" "git --version" "python3 --version" "gdb --version" "node --version" "clang --version" "cmake --version" "valgrind --version" "ocaml -version" "javac -version"; do $c 2>&1 | head -1; done'
v podman depuis les logiciels; atelier podman --version; atelier docker info --format '{{.Store.GraphRoot}}'
v ajout garde; atelier sh -c 'echo x > /etc/essai-ajout'; find /data/logiciels/ajouts -name essai-ajout
v terminal; atelier --terminal -c 'echo "$HOME $TZ $EDITOR"; alias ll'
bash -lc 'nano --version | head -1' 
v userns; atelier unshare -U true 2>&1; atelier busybox unshare -U id -u
v son; ls -l /dev/snd; cat /run/beretos/asound.conf
v wifi; wifi liste; echo "code $?"; wifi etat; echo "code $?"
v personnel; mount | grep ' /root '
