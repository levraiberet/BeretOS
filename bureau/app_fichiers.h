// Explorateur et Photos : declarations partagees entre les fichiers app_fichiers*.c et app_visionneuse.c.
#pragma once
#include "app_commun.h"
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>

const char *folder_pic(const char *p);      // icone propre des dossiers de l'utilisateur
#define TRASH "/data/.corbeille"
#define TRASH_F TRASH "/files"
#define TRASH_I TRASH "/info"

// --- app_fichiers_types.c : types de fichiers, ouverture, recents
enum { O_AUTO, O_TEXT, O_VIEW, O_WEB, O_OFFICE, O_VLC, O_GIMP, O_ARCH, O_URL, O_LNK, O_EXE, O_CODE };
typedef struct { const char *ext, *kind; enum Icon icon; const char *pic; int open; } FType;
int ftype(const char *name);             // indice dans la table, ou -1
const FType *ftype_at(int i);
const char *open_path(const char *p, int how); // NULL, ou pourquoi rien ne s'est ouvert ; how O_AUTO : selon le type
const char *open_name(int how);

void recents_read(char *b, size_t size);  // la liste des recents, nettoyee

// --- app_fichiers_ops.c : copier, deplacer, corbeille, annuler. Tout passe par un processus a part.
enum { OP_COPY, OP_MOVE, OP_TRASH, OP_RESTORE, OP_DELETE, OP_EMPTY, OP_EXTRACT, OP_ZIP, OP_UNDO };
bool ops_busy(void);
bool ops_start(int op, char **src, int n, const char *dest); // copie la liste
void ops_cancel(void);
bool ops_undo(void);
const char *ops_undo_name(void);                             // NULL : rien a annuler
void ops_note(const char *from, const char *to);             // renommage (from) ou creation (from NULL), pour Ctrl+Z
bool ops_guarded(const char *p);                             // le systeme en a besoin a sa place
bool ops_unique(char *out, const char *dir, const char *name, bool isdir);
int ops_fd(void);                                            // tant que la fenetre de progression n'est pas ouverte
void ops_readable(void);
void ops_window(void);                                       // l'ouvre tout de suite (l'Explorateur se ferme)
void ops_trash_dirs(void);
// Rappels vers l'Explorateur.
void fx_changed(const char *show_path);                      // relire ; show_path : element a montrer
void fx_note(bool bad, const char *msg);

bool path_join(char *out, const char *dir, const char *name);
static inline const char *path_base(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }
static inline void path_dir(char *out, const char *p) { const char *s = strrchr(p, '/'); snprintf(out, PATH_MAX, "%.*s", !s || s == p ? 1 : (int)(s - p), !s || s == p ? "/" : p); }

// --- app_fichiers_vignettes.c : miniatures a la demande, memoire bornee
#define THUMB 96
#define THUMB_BIG 192
const uint32_t *thumb_get_big(const char *path, time_t mtime, off_t size, int *w, int *h);
const uint32_t *thumb_get(const char *path, time_t mtime, off_t size, int *w, int *h); // NULL : pas (encore) prete
void thumb_flush(void);                                      // lance le decodage de ce qui a ete demande
void thumb_free(void);

// --- app_fichiers_zip.c : un ZIP s'ouvre comme un dossier (« /a/b.zip/c »)
typedef struct { char *name; uint64_t size, csize, at; time_t mtime; uint32_t crc; uint16_t flags, method; bool dir, link, unsafe; } ZEnt;
typedef struct { // compteurs partages avec le bureau
	volatile int *stop, *skipped, *failed; // failed : 1 archive abimee, 2 disque plein
	volatile uint64_t *done;
	char *cur;
	void (*tick)(void);
} ZipJob;
enum { ZIP_OK, ZIP_LOCKED, ZIP_METHOD };
bool zip_name(const char *n);
bool zip_split(const char *p, char *arc, char *inner);
int zip_list(const char *arc, ZEnt **out);
void zip_free(ZEnt *e, int n);
int zip_check(const ZEnt *v, int n, const char *sel, uint64_t *bytes);
bool zip_extract(const char *arc, const char *sel, const char *dest, ZipJob *j);

// --- app_fichiers_disques.c : cles USB, montees sous /mnt/usb-<peripherique> a la premiere visite
#define DISKS 12
typedef struct { char disk[24], dev[32], mnt[64], name[48]; unsigned long long size; bool mounted; } Disk;
int disks_scan(Disk *out, int max);
const char *disk_mount(const char *mnt);  // NULL, ou pourquoi
const char *disk_eject(const char *mnt);
unsigned disks_watch(void);
void disks_modules(void);
static inline bool disk_path(const char *p) { return !strncmp(p, "/mnt/usb-", 9); }

// --- app_fichiers_props.c
void props_open(char **paths, int n);

// --- app_visionneuse.c : decodage PNG et JPEG, a n'appeler que dans un processus a part
bool image_name(const char *n);
bool image_info(const char *path, int *w, int *h, int *orient);
bool image_decode(const char *path, uint32_t *out, int w, int h);
