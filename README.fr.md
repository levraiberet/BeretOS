# BeretOS

[English](README.md)

Un petit système Linux pour tous les PC x86-64, réglé d'abord pour les mini PC : peu de mémoire, peu de watts, peu de bruit. Un seul fichier de 70 Mo charge tout le système en mémoire, avec son propre bureau, un hôte de conteneurs compatible Docker et un lanceur de programmes Windows.

> Projet personnel et expérimental. La version 0.9 tourne sur un vrai mini PC et démarre dans des machines virtuelles qui émulent des PC Intel et AMD. Le reste du matériel n'a pas été essayé. Ne remplacez pas votre système de tous les jours.

## Une seule commande

Tout se fait avec `beretos` (en anglais). Tapez-la dans l'application Terminal du bureau, ou par SSH depuis un autre ordinateur (`ssh root@<adresse>`) : c'est la même commande. `beretos help` montre la liste, `beretos help <commande>` explique, et la touche Tab complète les commandes, les options et les noms. L'affichage est en couleur dans un terminal, sans couleur dans un tube ; `NO_COLOR=1` les coupe.

Dans le Terminal du bureau, la suite probable de la commande s'affiche en gris pendant la frappe, d'après votre historique, les fichiers et `beretos`. Tab ou la flèche droite l'accepte, Maj+Tab garde la complétion habituelle de Bash, et `beretos config suggestions off` la coupe.

```sh
beretos status                                                  # santé, réseau, stockage, températures
beretos config                                                  # tous les réglages
beretos config --profile minimal                                # ou server, ai, desktop
beretos wifi connect "Mon réseau" --password                    # demande la clé
beretos run --no-network outil.exe                              # un programme Windows, sans réseau
beretos run --internet-only --read-only outil.exe               # Internet mais pas le réseau local, fichiers en lecture seule
beretos access add alice --role container:web --for 7d --key alice.pub
```

## Ce qui le distingue

**Les programmes Windows sont des programmes comme les autres.** Le noyau reconnaît les `.exe` : `./outil.exe` marche depuis un terminal, un script ou `find -exec`. Ni Wine, ni émulateur, ni serveur en arrière-plan, ni fichier de Microsoft : le code du programme tourne directement sur le processeur, et les fonctions Windows qu'il appelle sont écrites en C au-dessus des appels Linux (`passerelle/`, environ 100 000 lignes). Elle existe aussi [à part, pour toute distribution Linux](https://github.com/levraiberet/passerelle). Chaque programme est enfermé par des espaces de noms et seccomp, et n'est jamais administrateur.

**Des conteneurs sans démon ni systemd.** `gardien`, un programme de 26 Ko qui dort au repos, remplace les deux : il ouvre l'API Docker à la demande, lance les vérifications de santé, remet les conteneurs en marche après un redémarrage et garde la base de Podman en mémoire, avec une copie atomique sur le disque.

**Pensé pour les agents IA.** `beretos-mcp` donne accès au système par le [Model Context Protocol](https://modelcontextprotocol.io) à travers SSH, sans port ouvert, en lecture seule si on le souhaite :

```sh
claude mcp add beretos -- ssh root@<adresse> beretos-mcp
```

`beretos ai` héberge un modèle local derrière une API compatible OpenAI et rend sa mémoire quand il ne sert pas :

```sh
beretos ai start Qwen/Qwen3-0.6B-GGUF:Q8_0
```

**Son propre bureau.** `bureau/` est un seul programme C : compositeur Wayland, barre des tâches, menu Démarrer, fichiers, paramètres, magasin et une quinzaine d'applications, dessinés sans carte graphique.

**On ne paie que ce qu'on active.** `beretos config` montre tous les réglages. Une option coupée ne laisse ni programme en marche, ni module chargé.

**Des accès par rôle, avec une date de fin.** `beretos access` donne à chaque clé SSH un rôle : tout, outils d'IA seulement, lecture seule, ou un seul conteneur. C'est `sshd` qui fait respecter le rôle et la date : aucun programme de plus.

**Des services aux droits limités.** Le Wi-Fi et le DHCP tournent sous un compte à part, avec trois droits seulement ; l'heure et le journal en gardent un au plus. Aucun ne peut lire vos données ni arrêter un autre programme.

**Un programme Windows ne reçoit que ce dont il se sert.** Avant de le lancer, passerelle regarde ce qu'il demande et coupe le réseau, le son, la 3D ou le lancement d'autres programmes s'il n'en a pas l'usage. Chaque permission se change dans Paramètres ou avec `beretos permissions`.

**Les réglages du BIOS depuis le système.** `beretos bios` montre chaque réglage avec son nom, sa valeur et ses choix, et peut en changer un après sauvegarde. La lecture marche sur la machine d'essai ; l'écriture n'a été essayée que sur une copie de ses variables.

**La pleine vitesse seulement quand vous agissez.** Une application qui dessine image par image laisse des pauses, et le processeur reste alors à mi-vitesse. Le bureau demande la pleine vitesse pendant les deux secondes qui suivent un clic, une touche ou la molette, puis revient à l'économie. Mesuré avec Discord sur la machine d'essai : 1,3 à 1,8 GHz avant, 3,4 GHz après une touche, et 42 % de temps processeur en moins pour le même travail à pleine vitesse. Une fenêtre entièrement recouverte ne reçoit plus que 2 demandes d'image par seconde au lieu de 60.

**Une mémoire dont on connaît chaque morceau.** `beretos flame` dessine la mémoire physique en flame graph, y compris ce que `free` ne montre jamais : description des pages, tables du démarrage, tampons, mémoire graphique. Il a guidé la version 0.9.4, passée de 721 à 614 Mo de RAM physique sur la machine d'essai de 16 Go (`free` : de 148 à 111 Mo, bureau et un conteneur en marche). Le système quitte la mémoire pour le disque interne quelques secondes après le démarrage, et le swap compressé commence petit puis grandit seulement quand la mémoire manque.

**Le même bureau dans un jeu.** `bureau/moteur/` construit le bureau en bibliothèque C : le jeu lui donne le temps, la souris et le clavier, et reçoit une image à poser sur un écran de sa scène. En 1280x720, le programme d'essai utilise 10 Mo en tout. Pour l'instant sous Linux seulement, sans terminal, lecteur multimédia, son ni programmes extérieurs ; Windows, WebAssembly et les modules pour moteurs de jeu restent à faire.

**Un voyant d'état.** Sur les NUC6 et NUC7 d'Intel, l'anneau reste éteint quand tout va bien, puis passe au jaune faible, au rouge en fondu ou au rouge clignotant selon la gravité. Couleurs et intensités se règlent avec `beretos light`.

## Mesures, essai, matériel

Les mesures, la construction, le démarrage sur clé USB, le matériel pris en charge et les limites sont dans le [README anglais](README.md). L'essentiel :

```sh
deploy/construire.sh 0.9.0                         # sans droits administrateur
deploy/essai-pc.sh ~/beretos/out-pc/beretos.efi    # démarre l'image deux fois dans QEMU
```

L'écran branché sur la machine ouvre un terminal administrateur sans mot de passe : qui a accès à la machine a accès à tout.

## Licence

[GPL-3.0](LICENSE). Icônes en partie du thème Papirus (GPL-3.0) ; polices Selawik et Fluent sous leurs propres licences (`bureau/polices/`). Projet lié ni à Microsoft, ni à Intel.
