# BeretOS : contrat commun

## Version 0.7 (25 décembre 2026)
État : envoyée au NUC par `maj --proposer`, pas encore installée. Bureau vérifié sur le banc sans écran ; `.msi` et archives vérifiés en VM. La VM n'a pas de carte graphique : bureau, `ouvrir` sous les vrais comptes et `.msi` à la souris restent à vérifier sur le NUC.
- **Interface Windows 11** : fond, police Selawik, icônes Fluent (`bureau/polices/`, licences jointes), icônes du bureau, dispositions d'ancrage (Super+Z), historique du presse-papiers (Super+V, en RAM, sans les copies marquées mot de passe), « Recommandé » dans Démarrer, boutons de fenêtre dans Firefox (`beretos.css`).
- **Pont `ouvrir`** (`bureau/main.c`, `atelier/racine/usr/local/bin/ouvrir`) : un fichier ouvert depuis Firefox arrive au bureau. Refusés : expéditeur `NoNewPrivs` (bac à sable) et chemins hors des dossiers de l'utilisateur.
- **`.msi`** (`atelier/racine/usr/local/bin/msi`) : fichiers et raccourcis posés dans `/data/windows`. Actions personnalisées non jouées, mais signalées.
- **Archives** : extraire et compresser depuis Fichiers. Pas d'archives à mot de passe.
- **Fichiers** : Office par LibreOffice, vidéos par VLC, proposés à l'installation ; textes UTF-16 et Windows-1252 gardés tels quels.
- Essais : `bureau/essai-w1.txt` à `essai-w3.txt`, `deploy/essai-vm/v07.sh`.

## Version 0.3 (2026-12-24, essais sur le NUC en cours)
- Bureau : Fichiers, Éditeur, Calculatrice, formulaire Nouveau conteneur et images, réglages rapides (énergie, teinte, clair ou sombre), calendrier, notifications, capture d'écran (Impr écran, vers /data/captures), copier-coller du terminal, page Énergie dans Suivi.
- Démarrage : `driver_async_probe=i915,e1000e` ; `/init` remonte la racine sur elle-même (bind) au lieu de recopier 130 Mo. La racine du noyau est en 1777 : `chmod 755 /` est obligatoire, sinon sshd refuse toutes les clés.
- Énergie : liaison SATA en `med_power_with_dipm` (processeur au repos 1,73 -> 1,42 W). Veille PCI et ASPM essayées : aucun gain mesurable, non retenues.
- `deploy/essai-vm.sh <rootfs.cpio.zst>` sur vela-build AVANT tout envoi : démarre dans QEMU et vérifie la connexion SSH.
- `nuc.py push` vise le réseau pour le prochain démarrage (BootNext) et refuse d'écrire le SSD si SSH ne répond pas.
- Essais du bureau sans écran : `bureau/essai.sh` avec essai-3, 4, 5 et essai-hasard-1 à 3.

## Version 0.2 (2026-12-24)
- Bureau maison (bureau/) : un programme C de 1,6 Mo, dessin logiciel direct sur KMS, sans Wayland ni GPU. Applis : Suivi, Conteneurs, Journal, Terminal, Système. Aucun logiciel graphique tiers possible pour l'instant.
- Lance par bureau.sh ; trois arrets de suite en moins de 20 s : retour a screen.sh (texte).
- L'ecran local ouvre un terminal root sans mot de passe : l'acces physique vaut acces complet.
- Pilotage a distance et captures : socket /run/beretos/bureau.sock (root), voir bureau/essai-nuc.py.
- SSD efface et initialise avec l'accord de l'utilisateur : BERETOS_EFI (1 Gio, EFI/BOOT/BOOTX64.EFI) et BERETOS_DATA. Demarrage SSD seul valide (entree UEFI 0007). Ordre BIOS : reseau, puis SSD.
- `nuc.py push --file X --wait` met aussi le SSD a jour une fois l'image confirmee saine (`--no-disk` pour l'eviter).
- Construction : ~/beretos/construire.sh <version> sur vela-build, sortie dans out02/ (out/ reste la 0.1).

Linux sur mesure pour Intel NUC7i7BN (déduit du CPU vu dans le BIOS) : i7-7567U (Kaby Lake, signature 0x806E9, 2c/4t, 3,9 GHz max), Iris Plus 650,
Ethernet Intel I219-V (e1000e), 16 Go DDR4 (32 Go vers fin janvier 2027), disque SATA présent = SSD Kingston SUV500 240 Go, second SSD à venir (M.2 probable).
Usage principal : conteneurs Podman, compatibles images et commandes Docker. Priorités : performance, démarrage rapide, fiabilité sans intervention.

## Architecture
- Démarrage UEFI PXE par câble direct PC <-> NUC. Un seul fichier `beretos.efi` : noyau EFI stub + ligne de commande + initramfs intégrés.
- Système entier en RAM. Base Alpine stable x86_64 (paquets signés vérifiés), init minimal maison.
- cgroups v2 seuls, overlayfs natif, crun, netavark/nftables, Podman sans démon ; `docker` = alias podman.
- Réseau : PC 10.77.0.1/24, NUC 10.77.0.2/24 (bail fixe). Nom d'hôte `beretos`.
- SSH par clé uniquement (keys/beretos_ed25519.pub). Jamais de mot de passe. La clé privée ne quitte jamais le PC.
- Watchdog matériel iTCO armé tôt ; `panic=10`. Le serveur PXE bascule sur `beretos-good.efi` si une version ne confirme pas sa santé.
- Santé : le NUC envoie POST http://10.77.0.1:8077/health avec JSON {version, boot_ms, ok}. /etc/beretos-version contient la version.
- Stockage : /var/lib/containers en tmpfs par défaut. Une partition étiquetée BERETOS_DATA est montée si elle existe.
  AUCUN formatage automatique : uniquement par la commande explicite `beretos-disk init <disque> --yes`.

## Propriété des dossiers (chacun n'écrit que dans le sien)
- kernel/ : config, build.sh -> produit bzImage + modules éventuels
- rootfs/ : construction de l'initramfs -> rootfs.cpio.zst
- deploy/ : serveur PXE/TFTP/DHCP Windows, assemblage beretos.efi, bascule de secours
- tests/  : tests QEMU et bancs d'essai
Modification du contrat : la signaler dans le rapport, ne pas éditer docs/SPEC.md.

## Machine de build : vela-build (outils MCP machines)
- Travailler dans ~/beretos/<chantier>/ ; livrables communs dans ~/beretos/out/.
- 15 Go de disque libres au total : 4 Go max par chantier (noyau 6 Go). Pas de sudo. Pas de /dev/kvm (QEMU en émulation).
- Outils ajoutés : ajouter ~/beretos/tools/usr/bin au PATH, et BISON_PKGDATADIR=~/beretos/tools/usr/share/bison.
- Compiler avec `nice` et -j12 au plus. Ne pas toucher aux fichiers d'autres projets (/dev/shm/labo, /dev/shm/criu, /tmp existant).
- N'arrêter que ses propres processus.
- Commandes longues en arrière-plan avec journal ; sources téléchargées vérifiées (signature ou somme officielle).
- Le C: du PC est presque plein : aucun gros fichier dessus.

## Horloge et BIOS (constaté le 2026-12-24)
- Horloge trouvée à janvier 2009 avec 6 erreurs de pile au journal. Remise à l'heure, elle a tenu selon l'utilisateur : pile probablement bonne, mais ne pas s'y fier.
- Par sécurité, le système doit régler l'heure AVANT toute opération TLS (podman pull) : d'abord depuis le PC (en-tête HTTP Date de http://10.77.0.1:8077/), puis NTP. Ne jamais désactiver la vérification TLS pour contourner.

## Mode sans administrateur (PRIORITAIRE, 2026-12-24)
- L'élévation Windows a été refusée ou a expiré : ne pas la redemander et ne modifier aucun réglage du PC (IP, pare-feu, NAT, services).
- Le PC garde son adresse 169.254.x.y/16 (APIPA) sur « Ethernet 2 », lue au lancement. Le serveur donne au NUC 169.254.77.2/16. Python (C:\Python314\python.exe) reçoit déjà le trafic entrant.
- Le NUC ne code donc AUCUNE adresse en dur : IP, masque et adresse du serveur viennent du DHCP (option 54 / siaddr). Heure et santé utilisent cette adresse. 10.77.0.0/24 reste possible plus tard, par le même mécanisme.
- Pas d'accès Internet sur le NUC dans ce mode, et ne pas en créer (ni NAT, ni proxy) : c'est à l'utilisateur de le décider. Les images de conteneurs sont téléchargées sur vela-build, puis envoyées par SSH (`podman load`). La santé ne doit pas dépendre d'Internet.

## Noyau livré (6.18.71-beretos)
- Rien de nécessaire au démarrage n'est en module. rootfs intègre `out/modules.tar.zst` (même version que `out/kernel.release`).
- Image EFI : `INITRAMFS=x.cpio.zst CMDLINE="..." OUT=<dossier> kernel/build.sh` -> `<dossier>/bzImage`.

## Mises à jour du contrat (v0.1 livrée)
- Adresses réseau : tout vient du DHCP (plus de 10.77.0.x en dur).
- Santé : champ `clock` (pc|ntp|none) ; ok=false émis après 120 s de panne locale ; redémarrage auto après 5 min si la santé n'a jamais réussi.
- Options ligne de commande : beretos.noreboot, beretos.health_deadline, beretos.gov, beretos.containers_size.
- Stockage : étiquettes BERETOS_DATA (système/conteneurs) et BERETOS_BULK (secondaire). Sans BERETOS_DATA, la clé d'hôte SSH change à chaque démarrage.
- Noyau compilé avec gouverneur powersave par défaut (refroidissement NUC défaillant).
- Reste à faire : relancer les conteneurs `unless-stopped` au démarrage ; afficher la température du SSD SATA ; marge watchdog/santé (102 s mesurés pour 150 s de délai).

## Version 0.4 (2026-12-25)
- **Logiciels du SSD** (`atelier/`) : une racine Alpine de 2,1 Go dans `/data/logiciels/logiciels.sqsh` (zstd, 780 Mo), lue à la demande. Elle ne pèse rien au démarrage.
  - `atelier [commande]` (rootfs `usr/bin/atelier`) monte squashfs et overlay au premier usage, puis change de racine avec `pivot_root` dans un espace de montage à part. `/data`, `/root`, `/tmp`, `/run`, `/dev`, `/proc` et `/sys` sont communs. Code 3 : logiciels absents.
  - Le Terminal du bureau s'ouvre dedans. `podman`, `wifi`, `reboot`… y sont des liens vers `hote`, qui revient au système par `nsenter -t 1 -m`. Par SSH, une commande inconnue passe par `atelier`.
  - Ajouts (`apk add`) dans `/data/logiciels/ajouts/<taille-date du sqsh>` : une nouvelle version des logiciels repart d'ajouts vides.
  - Firefox : utilisateur 1000 sans droits, profil `/data/firefox`, téléchargements `/data/Téléchargements`, réglages dans `politique-firefox.json`.
  - Construire : `atelier/construire.sh` sur vela-build. Envoyer : `python deploy/nuc.py logiciels deploy/data/logiciels/logiciels.sqsh`.
- **Serveur Wayland** (`bureau/wayland.c`) : `/run/beretos/wl/wayland-0`, `wl_shm` seulement (rendu logiciel).
- **Écran à distance** : `bureau/distant.c` (socket `/run/beretos/ecran.sock`, relais `beretos-bureau --pont` par SSH) et `appli/BeretOS.exe` sur le PC. Adresses lues dans `deploy/data/state.json`, clé dans `keys/`. Aucun port ouvert en plus de SSH.
- **Wi-Fi** : commande `wifi` (liste, joindre, oublier, coupe), réseaux dans `/data/beretos/wifi.conf`. Pilotes chargés seulement si un réseau est enregistré ou si le panneau est ouvert. Métrique de route 600 contre 100 pour l'Ethernet. WPA2/WPA3 personnel et réseaux ouverts ; pas de réseau d'entreprise (eduroam).
- **Son** : modules chargés après le bureau (`tune.sh`). `bureau/son.c` choisit la sortie, écrit `/run/beretos/asound.conf` et règle un volume logiciel « BeretOS ».
- `/root` est gardé sur le SSD (`/data/perso`).
- Essais : `deploy/essai-vm.sh` avec `LOGICIELS=` et `SUITE=deploy/essai-vm/{logiciels,bureau}.sh` ; `bureau/essai-6.txt` (Firefox réel) et `essai-7.txt` (Wi-Fi simulé, volume).

## Version 0.5 (nuit du 24 au 25 décembre 2026)
- **Écran distant v2** (`bureau/distant.c`, `flux.h`, `appli/ecran.c`) : ssh transmet une ligne `BERET2 ip port clés`, puis connexion TCP directe sur le câble, chiffrée (kTLS 1.3 AES-128-GCM côté NUC, BCrypt côté Windows). Le ssh de Windows plafonnait à 6,6 Mo/s.
  - Le NUC garde en RAM une copie de l'écran du PC et n'envoie que les carrés de 64 px changés, les défilements, et du JPEG raffiné ensuite au pixel exact.
  - Sans écran branché, le bureau prend la taille de la fenêtre du PC.
- Noyau : `CONFIG_TLS=y`, squashfs décompressé sur tous les cœurs. Wi-Fi : `iwlmvm power_scheme=1`.

## Version 0.6.6 (25 décembre 2026)
- **Programmes Windows**, tous dans `passerelle/` :
  - `images.c` : listes d'images réelles (avant, comptées mais jamais dessinées), lecture et écriture dans un flux.
  - `images_wic.c` : décodeur d'images de Windows (WIC) : PNG, BMP, conversion, échelle, découpe ; flux en mémoire.
  - `controles.c` : barre d'outils (`ToolbarWindow32`), liste détaillée (`SysListView32`), images dans les arbres, hauteur de ligne choisie par le programme (`WM_MEASUREITEM`).
  - `fenetre.c` : `SendMessage` entre programmes du même bac à sable, avec réponse, et `WM_COPYDATA` (128 Ko au plus).
  - `signature.c` : vérification ECDSA P-256 réelle.
  - Le message d'une erreur Delphi est affiché, plus seulement son code.
- **Essai** : `essais/outils.c`, à faire passer aussi sur un vrai Windows, qui sert d'arbitre.

## Versions 0.6.3 à 0.6.5 (25 décembre 2026)
- **Programmes Windows 32 bits** : `passerelle32`, choisi tout seul selon le fichier. Détail et limites : `passerelle/COMPATIBILITE.md`.
- **Menu Démarrer** : les raccourcis posés par les installateurs dans le « C: » (`/data/windows`) y apparaissent avec leur icône (`bureau/app_magasin.c`). Liens symboliques et cibles qui ne sont pas des .exe ignorés.
- **Installer et désinstaller** : essai rejouable `passerelle/essais/installe.sh <passerelle32> <nsis-3.11-setup.exe>`. Les dossiers du « C: » sont créés au nom de l'utilisateur 1000, jamais de root.
- **Écran distant compressé par la puce graphique** (`bureau/gpu.c`, `bureau/aide/jpeg.c`) : seulement pour les grandes zones photo ou vidéo, repli automatique sur le processeur ; `BUREAU_JPEG=non` coupe. Largeur de ligne alignée sur 128 octets (64 échouait à certaines tailles).
- **Firefox** : bus D-Bus de session, un deuxième lien s'ouvre dans la fenêtre déjà ouverte.
- **`beretos-maj`** : l'entrée de démarrage d'essai est effacée puis recréée à chaque fois, sinon le BIOS l'ignore dès la deuxième mise à jour. `beretos-maj retour` prouvé sur le NUC dans les deux sens.
- **Protection thermique** : rien n'est appris pendant la première minute (le BIOS chauffe jusqu'à 100 °C à pleine puissance).

## Version 0.6.2 (25 décembre 2026)
- **Protection thermique réécrite** (`thermal.sh`) : limite de puissance tenue par le processeur (RAPL, moyenne sur 1 s au lieu des 28 s du BIOS), au lieu du yoyo turbo coupé puis rendu en 5 s (pointes à 97-100 °C). La limite s'apprend : -2 W dès 86 °C, +1 W seulement en vraie charge sous 78 °C, gardée dans `/data/beretos/puissance`. Ancien bridage conservé en secours (92 °C, ou plancher de 7 W).
  - Mesuré sur le NUC, 60 s de calcul sur tous les cœurs : pointe 89 °C, stable à 83-85 °C, 9 W, 2,5 GHz. Essai simulé : `rootfs/essai-natif.sh`.

## Version 0.6.1 (25 décembre 2026)
- **Mise à jour sûre** (`/usr/sbin/beretos-maj`, `nuc.py maj --file <image.efi>`) : image signée avec la clé du PC (`ssh-keygen -Y sign`, espace `beretos-maj`), copiée en `EFI/BOOT/essai.efi`, vérifiée sur la copie, puis démarrée UNE fois (entrée 0BE0 + BootNext, jamais dans l'ordre de démarrage). `health.sh` appelle `beretos-maj valide` : services sains et bureau encore là après 20 s, l'image devient `BOOTX64.EFI` et l'ancienne `previous.efi`. Sinon rien n'est adopté : le démarrage suivant reprend l'ancienne. Un blocage total demande de couper le courant.
  - `--proposer` : envoi seulement ; bouton « Installer … » dans Paramètres. « Version précédente » appelle `beretos-maj retour`.
  - Essai réel dans une VM UEFI : `deploy/essai-vm/maj.sh` (signature étrangère, version qui plante, bonne version, retour).
- **Sécurité**, après relecture indépendante : `dev.tty.legacy_tiocsti=0` (un .exe pouvait taper dans le terminal root qui l'a lancé), liens protégés dans `/tmp`, écritures dans `/data/maison` et `/data/firefox` faites sous le compte 1000, HTTPS obligatoire et empreinte vérifiée pour les paquets hors dépôt (sauf Discord, qui n'en publie pas), lecture du lien distant bornée.
- **Presse-papiers** : lu et changé seulement par l'application au clavier ; une application apprend qu'elle n'en est plus propriétaire (Firefox recollait l'ancien texte). Essai : `bureau/essai-presse-papiers.txt`.
- `PASSERELLE=<binaire> construire.sh` reprend une passerelle déjà validée.

## Version 0.6 (25 décembre 2026)
- **GPU** (`bureau/dmabuf.c`) : linux-dmabuf linéaire, ARGB/XRGB, i915 seulement. Les applications dessinent avec la puce Intel dans la RAM commune, le bureau lit la même zone. Seuls de vrais dmabuf sont acceptés (`DMA_BUF_MAGIC`), sinon un fichier raccourci ferait planter le bureau. Sans GPU : wl_shm, comme avant.
- **Applications figées en RAM** (`bureau/gel.c`) : un cgroup par application dans `/sys/fs/cgroup/applis`. Cachée depuis 30 s et sans son, réseau, disque, calcul ni presse-papiers : gelée, 0 % de processeur. Réveil avant toute interaction. Compression (`memory.reclaim` vers zram) seulement si la RAM manque. `gel=0` dans `bureau.conf` pour couper.
- **Son vers le PC** (`bureau/son.c`, `appli/lecteur.h`) : carte en boucle `snd-aloop` ; le bureau suit la sortie choisie, « Ce PC » quand l'appli Windows est connectée. `tune.sh` charge le module après la vraie carte, qui doit rester la carte 0.
- **Programmes Windows** (`passerelle/`, `/usr/bin/passerelle`) : exécuteur PE 64 bits maison, sans Wine ni son code. Il vit sur l'hôte. Isolement : uid 1000, seccomp, espaces de montage et de processus à part, `/data` masqué sauf `Téléchargements` et `C:` (`/data/windows`). Le réseau n'est pas filtré. Résultats réels : `passerelle/COMPATIBILITE.md`.
  - `passerelle --analyse fichier.exe [icone.png]` : clés `verdict, raison, nom, editeur, version, bits, type`… sans rien exécuter.
- **Magasin** (`bureau/app_magasin.c`, `atelier/racine/usr/local/bin/magasin`) : applications natives dans `/data/magasin/{alpine,debian}`, à part des logiciels du système : une mise à jour de BeretOS ne les touche pas. Compte sans droits, dépôts signés.
- **Interface** : habitudes de Windows 11, une seule couleur (gris), sans choix d'accent, décision de l'utilisateur. Icônes d'applications en couleur (Papirus, licences dans `bureau/icones/LICENCES.md`), rouge réservé à fermer, alertes et erreurs.
- **Préchargement de Firefox** limité à un quart de cœur (`tune.sh`) : pas de pointe de chaleur.
- **BeretOS.exe** : une seule fenêtre ; un second lancement ramène la première.
- Construire : archive des sources (`atelier bureau passerelle rootfs deploy/…`) vers `~/beretos/src-0.2.tgz`, puis `bash src02/deploy/construire.sh <version>` ; essai `SUITE=deploy/essai-vm/v06.sh`.
