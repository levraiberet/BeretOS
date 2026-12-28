// Applications figees en memoire (voir gel.c).
#pragma once
#include "bureau.h"
#include <sys/types.h>
extern bool gel_on;                        // reglage gel=1/0 de bureau.conf
void gel_init(void);                       // degele tout ce qu'un bureau precedent aurait laisse
void gel_thaw_all(void);                   // avant un arret du bureau ou de la machine
void gel_wake(const Win *w);               // avant toute interaction avec cette fenetre (NULL accepte)
void gel_wake_pid(pid_t pid);              // avant d'envoyer un signal a ce processus
// job.c : chaque application a son groupe de controle
void gel_job_launch(const char *const argv[]); // dans le bureau : reveille l'instance deja la
void gel_job_join(const char *const argv[]);   // dans le processus copie, avant exec
// wayland.c : a chaque tour, les fenetres de chaque groupe
int way_group(const Win *w);              // le groupe de sa fenetre, -1 : aucun
int gel_group(pid_t pid);                  // -1 : processus hors des groupes d'applications
bool gel_frozen(int g);
bool gel_hidden(const Win *w);              // reduite, ou entierement recouverte
void gel_begin(void);
void gel_window(int g, const Win *w, bool keep); // keep : presse-papiers ou glissement en cours
void gel_end(void);
int gel_timeout(void);                     // ms avant de regarder de nouveau, -1 : rien a surveiller
