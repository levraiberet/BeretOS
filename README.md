# BeretOS

Un système Linux sur mesure pour l'Intel NUC7i7BNH, avec son propre bureau façon Windows 11, écrit en C et dessiné sans carte graphique.

> Projet personnel et expérimental. Il est réglé pour une seule machine et n'est pas prêt à remplacer un système de tous les jours.

## Ce qu'il contient

- **Le bureau** (`bureau/`) : un seul programme C qui sert de compositeur Wayland et fournit la barre des tâches, le menu Démarrer, l'explorateur de fichiers, les Paramètres, le Magasin et une quinzaine d'applications.
- **La passerelle** (`passerelle/`) : lance des programmes Windows (`.exe`, 64 et 32 bits) dans un bac à sable, sans Wine ni fichier de Microsoft.
- **Le système** (`rootfs/`, `kernel/`) : base Alpine, chargée entièrement en mémoire, avec Podman et la commande `docker`.
- **Les logiciels** (`atelier/`) : Firefox, éditeurs et outils de développement, lus à la demande depuis le SSD.
- **Le déploiement** (`deploy/`) : démarrage par le réseau, mises à jour signées, retour automatique à la version précédente si la nouvelle ne démarre pas.
- **BeretOS.exe** (`appli/`) : affiche et pilote le bureau du NUC depuis un PC Windows, par une liaison chiffrée.

## Mesures

Mémoire du bureau, en 1920 × 1080 avec un PC connecté : 34 Mo en 0.8.4, 15 Mo en 0.8.5 ; 19 Mo avec six applications ouvertes (mesures sur le NUC).

Mémoire de tout le système au repos, telle que le Suivi l'affiche : 600 Mo en 0.8.5, environ 360 Mo en 0.8.6.

Comparaison sur le même NUC, BeretOS 0.8.2 et Ubuntu Server 26.04 :

| Mesure | BeretOS | Ubuntu |
|---|---|---|
| Changements de contexte par seconde | 680 000 | 396 000 |
| Créations de processus par seconde | 7 490 | 5 130 |
| hackbench (plus bas = mieux) | 6,9 s | 8,45 s |
| Compilation (plus bas = mieux) | 15,9 s | 15,8 s |
| Lancement d'un conteneur (plus bas = mieux) | 0,23 s | 0,17 s |
| Consommation au repos (plus bas = mieux) | 1,0 à 1,4 W | 0,34 W |

BeretOS n'a été mesuré que sur un passage. Ubuntu reste devant pour les conteneurs et la consommation au repos.

## Programmes Windows

Essayés avec succès : 7-Zip, PuTTY, SQLite, ripgrep, jq, curl, et les installateurs NSIS et Inno Setup.

Non pris en charge : WPF, WinForms de .NET 5 et suivants, Direct3D 12, la 3D en 32 bits, les pilotes et les anti-triches. Beaucoup d'autres programmes demanderont des fonctions qui manquent encore.

Le détail de chaque essai est dans [passerelle/COMPATIBILITE.md](passerelle/COMPATIBILITE.md).

## Construire

Il faut une machine Linux x86-64 avec `bash`, `gcc`, `zstd`, `cpio` et les espaces de noms utilisateur activés. Aucun droit administrateur n'est nécessaire.

1. Copiez **votre** clé publique SSH dans `rootfs/authorized_keys`. C'est la seule qui pourra se connecter à la machine.
2. Construisez le noyau : `kernel/build.sh`.
3. Placez `atelier`, `bureau`, `passerelle`, `rootfs` et `deploy` dans `~/beretos/src-0.2.tgz`, puis lancez `deploy/construire.sh <version>`. L'image sort dans `~/beretos/out02/beretos.efi`.
4. Essayez-la dans une machine virtuelle : `deploy/essai-vm.sh ~/beretos/out02/rootfs.cpio.zst`.

Ces scripts viennent de la machine de l'auteur. Ils n'ont pas encore été essayés sur une installation neuve.

## Installer sur le NUC

Le PC sert l'image par un câble Ethernet direct.

1. Écrivez l'adresse MAC du NUC dans `deploy/data/mac`. Le serveur ne répond à aucune autre machine.
2. Placez la clé privée SSH dans `keys/beretos_ed25519`. Ce dossier est exclu de Git.
3. Lancez `python deploy/pxe_server.py`, puis `python deploy/nuc.py push --file beretos.efi --wait`.

## Sécurité

- SSH n'accepte que les clés, jamais les mots de passe.
- L'écran branché sur la machine ouvre un terminal administrateur sans mot de passe : qui a accès à la machine a accès à tout.
- L'image est réglée pour garder l'ancien microcode du BIOS (`dis_ucode_ldr`) et couper le turbo, car ce NUC se fige sinon. **Sur une autre machine, retirez cette option** dans `deploy/make_efi.sh` : elle prive le processeur de correctifs de sécurité.
- Les programmes Windows tournent sans droits, mais leur accès au réseau n'est pas filtré.

## Licence

[GPL-3.0](LICENSE). Les icônes viennent en partie du thème Papirus (GPL-3.0) ; les polices Selawik et Fluent ont leurs propres licences dans `bureau/polices/`. Les marques et logos cités restent la propriété de leurs détenteurs. Ce projet n'est lié ni à Microsoft, ni à Intel.
