# run.sh <nom> <scenario> [tmpfs]
cd $HOME/beretos/espaces/applis; B=$HOME/beretos/bureau; S=$B/sdk-applis-$1
rm -rf $S; cp -al $B/sdk-applis $S; rm -rf $S/data/essai $S/data/img $S/data/.corbeille; mkdir -p $S/data; cp -r img $S/data/img; rm -rf resultat/$1
if [ -n "$3" ]; then
ESPACE=applis-$1 timeout 70 unshare -Urm --map-root-user sh -c 'mount -t tmpfs -o size=2M none /dev/shm && exec bash src/bureau/essai.sh "$1" "$2"' _ src/bureau/$2 resultat/$1
else ESPACE=applis-$1 timeout 70 bash src/bureau/essai.sh src/bureau/$2 resultat/$1; fi > $1.log 2>&1
echo "$1: $? $(grep -E 'sortie|PLANTE|Error' $1.log | tail -2)"; rm -f resultat/$1/*.ppm
