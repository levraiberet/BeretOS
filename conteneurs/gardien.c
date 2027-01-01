// gardien : ce que systemd et le demon Docker font d'habitude pour les conteneurs, en un programme qui dort au repos.
//
//   gardien restaurer   au demarrage, avant tout podman : copie la base de Podman du disque vers la memoire
//   gardien garde       service : sauve la base, reveille l'API Docker a la demande, lance les verifications de sante
//   gardien sauver      sauve la base tout de suite (arret, veille)
//   gardien noter       au debut d'un arret : retient les conteneurs unless-stopped en marche
//   gardien relancer    remet en marche les conteneurs restart=always et unless-stopped
//
// Pourquoi la base en memoire : Podman valide une dizaine d'ecritures sur le disque par lancement, soit 140 ms sur un SSD
// SATA. Elle est recopiee en entier, de facon atomique, une seconde apres le dernier changement. Une coupure de courant
// peut donc faire oublier un conteneur cree dans les dernieres secondes, jamais abimer la base ni un volume.
#define _GNU_SOURCE
#include <linux/loop.h>
#include <sys/ioctl.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

// Partie utile de sqlite3.h (interface stable), pour ne pas dependre du paquet de developpement.
typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt sqlite3_stmt;
typedef struct sqlite3_backup sqlite3_backup;
int sqlite3_open_v2(const char *, sqlite3 **, int, const char *);
int sqlite3_close(sqlite3 *);
int sqlite3_exec(sqlite3 *, const char *, int (*)(void *, int, char **, char **), void *, char **);
int sqlite3_busy_timeout(sqlite3 *, int);
int sqlite3_prepare_v2(sqlite3 *, const char *, int, sqlite3_stmt **, const char **);
int sqlite3_step(sqlite3_stmt *);
int sqlite3_finalize(sqlite3_stmt *);
const unsigned char *sqlite3_column_text(sqlite3_stmt *, int);
long long sqlite3_column_int64(sqlite3_stmt *, int);
sqlite3_backup *sqlite3_backup_init(sqlite3 *, const char *, sqlite3 *, const char *);
int sqlite3_backup_step(sqlite3_backup *, int);
int sqlite3_backup_finish(sqlite3_backup *);
enum { OK = 0, ROW = 100, DONE = 101, RO = 1, RW = 2, CREATE = 4 };

#define MAX_SANTE 256
#define MAX_EN_COURS 4 // verifications de sante simultanees

static char disque[256], vive[256], relance[256], faite[256], conf[256], sock[108];
static const char *arret = "/run/beretos/stopping";

static void note(const char *f, ...) {
	va_list a;
	va_start(a, f);
	fputs("gardien : ", stderr);
	vfprintf(stderr, f, a);
	fputc('\n', stderr);
	va_end(a);
}
static const char *env(const char *n, const char *d) { const char *v = getenv(n); return v && *v ? v : d; }
static double maintenant(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec + t.tv_nsec / 1e9; }

static sqlite3 *ouvrir(const char *chemin, int mode) {
	sqlite3 *b = NULL;
	if (sqlite3_open_v2(chemin, &b, mode, NULL) != OK) { sqlite3_close(b); return NULL; }
	sqlite3_busy_timeout(b, 5000);
	return b;
}

static int premier(void *r, int n, char **v, char **c) {
	(void)c;
	if (n > 0 && v[0]) snprintf(r, 32, "%s", v[0]);
	return 0;
}

// Copie la base de vers vers ; dossier : valeur StaticDir a y inscrire (Podman refuse une base d'un autre dossier).
static int copier(const char *de, int mode, const char *vers, const char *dossier, int durable) {
	char tmp[300], sql[512], ok[32] = "";
	snprintf(tmp, sizeof tmp, "%s.neuve", vers);
	unlink(tmp);
	sqlite3 *a = ouvrir(de, mode), *b = a ? ouvrir(tmp, RW | CREATE) : NULL;
	int r = -1;
	if (b) {
		// Copie de travail : pas de journal ni d'attente du disque, seul le renommage la rend visible
		sqlite3_exec(b, "PRAGMA journal_mode=OFF; PRAGMA synchronous=OFF", NULL, NULL, NULL);
		sqlite3_backup *s = sqlite3_backup_init(b, "main", a, "main");
		int e = -1;
		for (int i = 0; s && i < 100 && (e = sqlite3_backup_step(s, -1)) != DONE; i++) usleep(20000);
		if (s) sqlite3_backup_finish(s);
		snprintf(sql, sizeof sql, "UPDATE DBConfig SET StaticDir='%s'", dossier);
		if (e == DONE) {
			sqlite3_exec(b, sql, NULL, NULL, NULL); // sans effet si la base est encore vide
			sqlite3_exec(b, "PRAGMA quick_check(1)", premier, ok, NULL);
			r = strcmp(ok, "ok") ? -1 : 0;
		}
	}
	sqlite3_close(b);
	sqlite3_close(a);
	int f = r == 0 ? open(tmp, O_RDWR | O_CLOEXEC) : -1;
	if (f >= 0) {
		fchmod(f, 0600);
		if (durable && fsync(f)) r = -1;
		close(f);
		if (r == 0 && rename(tmp, vers)) r = -1;
	} else r = -1;
	if (r) { unlink(tmp); return r; }
	if (durable) {
		char d[256];
		snprintf(d, sizeof d, "%s", vers);
		*strrchr(d, '/') = 0;
		if ((f = open(d, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) >= 0) { fsync(f); close(f); }
	}
	return 0;
}

static const char *base(void) { return access(vive, F_OK) == 0 ? vive : disque; }

static int sauver(void) {
	if (access(vive, F_OK)) return 0; // la base est deja sur le disque
	char dossier[300];
	snprintf(dossier, sizeof dossier, "%s", disque);
	strcpy(strrchr(dossier, '/'), "/libpod"); // valeur d'origine : la copie reste utilisable sans gardien
	if (copier(vive, RO, disque, dossier, 1)) { note("sauvegarde impossible"); return -1; }
	return 0;
}

// L'etat se lit dans le JSON (3 en marche, 5 en pause) : la colonne State n'est pas tenue a jour par Podman 6.
// Conteneurs unless-stopped en marche : les seuls a relancer apres un redemarrage. Fige pendant l'arret du systeme,
// car podman stop --all les marque alors comme arretes.
static void noter_relance(void) {
	static char avant[MAX_SANTE * 65 + 1];
	static int connu;
	char ids[sizeof avant] = "", tmp[300];
	if (access(arret, F_OK) == 0 || access(faite, F_OK)) return; // avant la relance, rien ne tourne : la liste serait effacee
	sqlite3 *b = ouvrir(base(), RO);
	sqlite3_stmt *s = NULL;
	if (!b) return;
	int r = sqlite3_prepare_v2(b, "SELECT c.ID FROM ContainerConfig c JOIN ContainerState s ON s.ID=c.ID WHERE json_extract(s.JSON,'$.state') IN (3,5) "
		"AND json_extract(c.JSON,'$.restart_policy')='unless-stopped' LIMIT 256", -1, &s, NULL);
	size_t n = 0;
	while (r == OK || r == ROW) {
		if ((r = sqlite3_step(s)) != ROW) break;
		const char *id = (const char *)sqlite3_column_text(s, 0);
		if (id && strlen(id) == 64 && n + 66 < sizeof ids) n += sprintf(ids + n, "%s\n", id);
	}
	sqlite3_finalize(s);
	sqlite3_close(b);
	if (r != DONE || (connu && !strcmp(ids, avant))) return;
	snprintf(tmp, sizeof tmp, "%s.neuve", relance);
	int f = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (f < 0) return;
	int bon = write(f, ids, n) == (ssize_t)n && !fsync(f);
	close(f);
	if (bon && !rename(tmp, relance)) { strcpy(avant, ids); connu = 1; }
}

// Conteneurs qui devraient tourner et se sont arretes seuls, un nom par ligne : lu par le voyant (led.sh).
static void noter_arretes(void) {
	static char avant[4096] = "?";
	char noms[sizeof avant] = "", tmp[300], vers[300];
	if (access(arret, F_OK) == 0 || access(faite, F_OK)) return;
	sqlite3 *b = ouvrir(base(), RO);
	sqlite3_stmt *s = NULL;
	if (!b) return;
	int r = sqlite3_prepare_v2(b, "SELECT c.Name FROM ContainerConfig c JOIN ContainerState s ON s.ID=c.ID WHERE json_extract(s.JSON,'$.state') IN (4,6) "
		"AND NOT coalesce(json_extract(s.JSON,'$.stoppedByUser'),0) AND (json_extract(c.JSON,'$.restart_policy') IN ('always','unless-stopped') "
		"OR (json_extract(c.JSON,'$.restart_policy')='on-failure' AND coalesce(json_extract(s.JSON,'$.exitCode'),0)<>0)) ORDER BY c.Name LIMIT 16", -1, &s, NULL);
	size_t n = 0;
	while (r == OK || r == ROW) {
		if ((r = sqlite3_step(s)) != ROW) break;
		const char *nom = (const char *)sqlite3_column_text(s, 0);
		if (nom && n + strlen(nom) + 2 < sizeof noms) n += sprintf(noms + n, "%s\n", nom);
	}
	sqlite3_finalize(s);
	sqlite3_close(b);
	if (r != DONE || !strcmp(noms, avant)) return;
	snprintf(vers, sizeof vers, "%s", env("GARDIEN_ARRETES", "/run/beretos/conteneurs-arretes"));
	strcpy(avant, noms);
	if (!n) { unlink(vers); return; }
	snprintf(tmp, sizeof tmp, "%s.neuve", vers);
	FILE *f = fopen(tmp, "we");
	if (f && (fputs(noms, f), !fclose(f))) rename(tmp, vers);
}

// --- Verifications de sante -------------------------------------------------
static struct { char id[65]; double periode, prochaine; pid_t pid; int vue; } sante[MAX_SANTE];
static int nsante, en_cours;

static void lire_sante(void) {
	sqlite3 *b = ouvrir(base(), RO);
	sqlite3_stmt *s = NULL;
	if (!b) return;
	int r = sqlite3_prepare_v2(b, "SELECT c.ID, json_extract(c.JSON,'$.healthcheck.Interval') FROM ContainerConfig c "
		"JOIN ContainerState s ON s.ID=c.ID WHERE json_extract(s.JSON,'$.state')=3 AND json_type(c.JSON,'$.healthcheck')='object' "
		"AND coalesce(json_extract(c.JSON,'$.healthcheck.Test[0]'),'NONE')<>'NONE'", -1, &s, NULL);
	if (r != OK) { sqlite3_close(b); return; }
	for (int i = 0; i < nsante; i++) sante[i].vue = 0;
	while ((r = sqlite3_step(s)) == ROW) {
		const char *id = (const char *)sqlite3_column_text(s, 0);
		double p = sqlite3_column_int64(s, 1) / 1e9;
		if (!id || strlen(id) != 64 || p <= 0) continue; // 0 : verification desactivee par l'utilisateur
		if (p < 1) p = 1;
		int i = 0;
		while (i < nsante && strcmp(sante[i].id, id)) i++;
		if (i == nsante) {
			if (nsante == MAX_SANTE) continue;
			nsante++;
			strcpy(sante[i].id, id);
			sante[i].pid = 0;
			sante[i].prochaine = maintenant() + p;
		}
		sante[i].periode = p;
		sante[i].vue = 1;
	}
	sqlite3_finalize(s);
	sqlite3_close(b);
	if (r != DONE) return;
	for (int i = 0; i < nsante;)
		if (!sante[i].vue && !sante[i].pid) sante[i] = sante[--nsante];
		else i++;
}

static pid_t lancer(char *const argv[], int fd_api) {
	pid_t p = fork();
	if (p) return p;
	sigset_t s;
	sigemptyset(&s);
	sigprocmask(SIG_SETMASK, &s, NULL);
	int n = open("/dev/null", O_RDWR);
	dup2(n, 0);
	dup2(n, 1);
	if (fd_api >= 0) { // convention des sockets de systemd : le descripteur 3
		char pid[16];
		snprintf(pid, sizeof pid, "%d", getpid());
		setenv("LISTEN_PID", pid, 1);
		setenv("LISTEN_FDS", "1", 1);
		if (fd_api == 3) fcntl(3, F_SETFD, 0);
		else dup2(fd_api, 3);
	} else dup2(n, 2);
	execvp(argv[0], argv);
	_exit(127);
}

static int ecouter(void) {
	struct sockaddr_un a = {.sun_family = AF_UNIX};
	char d[108];
	snprintf(a.sun_path, sizeof a.sun_path, "%s", sock);
	snprintf(d, sizeof d, "%s", sock);
	*strrchr(d, '/') = 0;
	mkdir(d, 0700);
	unlink(sock);
	int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	mode_t m = umask(0177); // root seulement : cette API donne tous les droits sur la machine
	int r = s < 0 ? -1 : bind(s, (struct sockaddr *)&a, sizeof a);
	umask(m);
	if (r || listen(s, 128)) { note("socket %s : %s", sock, strerror(errno)); if (s >= 0) close(s); return -1; }
	return s;
}

// Le noyau reveille gardien quand des programmes ont attendu de la memoire 100 ms sur une seconde. Rien d'ici la.
static int pression(void) {
	int f = open("/proc/pressure/memory", O_RDWR | O_NONBLOCK | O_CLOEXEC);
	static const char s[] = "some 100000 1000000";
	if (f >= 0 && write(f, s, sizeof s) < 0) { close(f); f = -1; }
	return f;
}

static int garde(void) {
	sigset_t m;
	sigemptyset(&m);
	sigaddset(&m, SIGTERM);
	sigaddset(&m, SIGINT);
	sigaddset(&m, SIGCHLD);
	sigprocmask(SIG_BLOCK, &m, NULL);
	int fs = signalfd(-1, &m, SFD_CLOEXEC | SFD_NONBLOCK), fi = inotify_init1(IN_CLOEXEC | IN_NONBLOCK), fa = -1;
	int verifier = strcmp(env("GARDIEN_SANTE", "oui"), "non");
	if (strcmp(env("GARDIEN_API", "oui"), "non")) fa = ecouter();
	else unlink(sock);
	char d[256];
	snprintf(d, sizeof d, "%s", base());
	for (char *q = d + 1; (q = strchr(q, '/')); q++) { *q = 0; mkdir(d, 0700); *q = '/'; } // disque neuf : Podman n'a encore rien cree
	*strrchr(d, '/') = 0;
	if (fs < 0 || fi < 0 || inotify_add_watch(fi, d, IN_CLOSE_WRITE | IN_MOVED_TO | IN_DELETE) < 0) { note("%s : %s", d, strerror(errno)); return 1; }
	double premier_changement = maintenant(), dernier = premier_changement, api_repos = 0;
	pid_t api = 0, grand = 0;
	int psi = access("/usr/lib/beretos/swap.sh", X_OK) ? -1 : pression();
	for (int fini = 0; !fini;) {
		double t = maintenant(), attente = -1;
		if (premier_changement) { // une seconde apres le dernier changement, trois au plus
			double quand = dernier + 1 < premier_changement + 3 ? dernier + 1 : premier_changement + 3;
			if (t >= quand) {
				premier_changement = 0;
				if (sauver()) premier_changement = dernier = t + 10;
				noter_relance();
				noter_arretes();
				if (verifier) lire_sante();
			} else attente = quand - t;
		}
		for (int i = 0; i < nsante; i++) {
			if (sante[i].pid) continue;
			if (t >= sante[i].prochaine && en_cours < MAX_EN_COURS) {
				char *v[] = {"podman", "healthcheck", "run", sante[i].id, NULL};
				if ((sante[i].pid = lancer(v, -1)) > 0) en_cours++;
				else sante[i].pid = 0, sante[i].prochaine = t + sante[i].periode;
			} else if (en_cours < MAX_EN_COURS && (attente < 0 || sante[i].prochaine - t < attente)) attente = sante[i].prochaine - t;
		}
		if (api_repos > t && (attente < 0 || api_repos - t < attente)) attente = api_repos - t;
		struct pollfd p[] = {{fs, POLLIN, 0}, {fi, POLLIN, 0}, {api || api_repos > t ? -1 : fa, POLLIN, 0}, {grand || access("/run/beretos/swap-plus", F_OK) == 0 ? -1 : psi, POLLPRI, 0}};
		if (poll(p, 4, attente < 0 ? -1 : (int)(attente * 1000) + 1) < 0 && errno != EINTR) return 1;
		if (p[0].revents) {
			struct signalfd_siginfo s;
			while (read(fs, &s, sizeof s) == sizeof s)
				if (s.ssi_signo != SIGCHLD) fini = 1;
			int st;
			for (pid_t q; (q = waitpid(-1, &st, WNOHANG)) > 0;) {
				if (q == grand) grand = 0;
				if (q == api) {
					api = 0;
					if (st) { note("API : code %d", st); api_repos = maintenant() + 5; } // pas de relance en boucle
				}
				for (int i = 0; i < nsante; i++)
					if (sante[i].pid == q) { sante[i].pid = 0; sante[i].prochaine = maintenant() + sante[i].periode; en_cours--; }
			}
		}
		if (p[1].revents) {
			char tampon[4096] __attribute__((aligned(8)));
			const char *nom = strrchr(base(), '/') + 1;
			for (ssize_t n; (n = read(fi, tampon, sizeof tampon)) > 0;)
				for (char *q = tampon; q < tampon + n; q += sizeof(struct inotify_event) + ((struct inotify_event *)q)->len) {
					struct inotify_event *e = (struct inotify_event *)q;
					// db.sql-journal supprime : une ecriture vient d'etre validee
					if (e->len && !strncmp(e->name, nom, strlen(nom)) && !strstr(e->name, ".neuve")) {
						dernier = maintenant();
						if (!premier_changement) premier_changement = dernier;
					}
				}
		}
		if (p[3].revents & POLLERR) { close(psi); psi = -1; }
		else if (p[3].revents & POLLPRI) {
			char *v[] = {"/usr/lib/beretos/swap.sh", "plus", NULL};
			if ((grand = lancer(v, -1)) < 0) grand = 0;
		}
		if (p[2].revents & POLLIN) {
			char *v[] = {"podman", "system", "service", "--time", "30", NULL};
			api = lancer(v, fa);
			if (api < 0) api = 0, api_repos = maintenant() + 5;
		}
	}
	if (api) kill(api, SIGTERM);
	noter_relance();
	return sauver() ? 1 : 0;
}

// gardien image <fichier> : le systeme (/usr.sqsh, 48 Mo) est garde en memoire ; une fois une copie identique sur le disque,
// le montage passe dessus sans s'interrompre et la memoire est rendue. Le noyau garde en cache ce qui sert.
static int identiques(int a, int b, off_t n) {
	static char x[1 << 17], y[1 << 17];
	for (off_t o = 0; o < n;) {
		ssize_t r = pread(a, x, sizeof x, o);
		if (r <= 0 || pread(b, y, r, o) != r || memcmp(x, y, r)) return 0;
		o += r;
	}
	return 1;
}
static int image(const char *vers) {
	const char *de = env("GARDIEN_IMAGE", "/usr.sqsh"), *boucle = env("GARDIEN_BOUCLE", "/dev/loop0");
	static char x[1 << 17];
	char tmp[300];
	struct stat s, t;
	struct loop_info64 i;
	int a = open(de, O_RDONLY | O_CLOEXEC), l = open(boucle, O_RDONLY | O_CLOEXEC), b;
	if (a < 0 || l < 0 || fstat(a, &s) || ioctl(l, LOOP_GET_STATUS64, &i) || i.lo_inode != s.st_ino) { note("image : deja sur le disque, ou montage inattendu"); return 1; }
	b = open(vers, O_RDONLY | O_CLOEXEC);
	if (b < 0 || fstat(b, &t) || t.st_size != s.st_size || !identiques(a, b, s.st_size)) {
		if (b >= 0) close(b);
		snprintf(tmp, sizeof tmp, "%s.neuve", vers);
		b = open(tmp, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0400);
		off_t o = 0;
		for (ssize_t r; b >= 0 && (r = pread(a, x, sizeof x, o)) > 0; o += r) if (pwrite(b, x, r, o) != r) break;
		// relue depuis le disque, pas depuis le cache
		if (b < 0 || o != s.st_size || fsync(b) || posix_fadvise(b, 0, 0, POSIX_FADV_DONTNEED) || !identiques(a, b, o) || rename(tmp, vers)) { note("image : copie impossible, le systeme reste en memoire"); unlink(tmp); return 1; }
		close(b);
		b = open(vers, O_RDONLY | O_CLOEXEC);
	}
	if (b < 0 || ioctl(l, LOOP_CHANGE_FD, b)) { note("image : %s", strerror(errno)); return 1; }
	if (unlink(de)) note("image : %s", strerror(errno));
	return 0;
}

static int restaurer(void) {
	char dossier[256], ancien[300];
	snprintf(dossier, sizeof dossier, "%s", vive);
	*strrchr(dossier, '/') = 0;
	mkdir(dossier, 0700);
	if (access(vive, F_OK) == 0) return 0;
	if (access(disque, F_OK) == 0) {
		// Ouverte en ecriture : SQLite termine ou annule lui-meme une operation coupee par une panne
		if (copier(disque, RW, vive, dossier, 0)) { note("base illisible, laissee sur le disque"); return 1; }
		snprintf(ancien, sizeof ancien, "%s-journal", disque);
		unlink(ancien);
	}
	FILE *f = fopen(conf, "we");
	if (!f) { note("%s : %s", conf, strerror(errno)); unlink(vive); return 1; }
	fprintf(f, "# Ecrit par gardien : base de Podman en memoire, recopiee sur le disque.\n[engine]\nstatic_dir = \"%s\"\n", dossier);
	return fclose(f) ? 1 : 0;
}

static int relancer(void) {
	char *v[MAX_SANTE + 3] = {"podman", "start"};
	static char ids[MAX_SANTE][66];
	int n = 0, st;
	char *tous[] = {"podman", "start", "--all", "--filter", "restart-policy=always", NULL};
	FILE *f = fopen(relance, "re"); // lue avant tout demarrage
	while (f && n < MAX_SANTE && fgets(ids[n], sizeof ids[n], f)) {
		ids[n][strcspn(ids[n], "\n")] = 0;
		if (strspn(ids[n], "0123456789abcdef") == 64) { v[n + 2] = ids[n]; n++; }
	}
	if (f) fclose(f);
	v[n + 2] = NULL;
	pid_t p = lancer(tous, -1);
	if (p > 0) waitpid(p, &st, 0);
	if (n && (p = lancer(v, -1)) > 0) waitpid(p, &st, 0);
	int m = open(faite, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	if (m >= 0) close(m);
	noter_relance();
	return 0;
}

int main(int argc, char **argv) {
	const char *racine = env("GARDIEN_RACINE", "/var/lib/containers/storage"), *ici = env("GARDIEN_MEMOIRE", "/run/beretos/podman");
	snprintf(disque, sizeof disque, "%s/db.sql", racine);
	snprintf(relance, sizeof relance, "%s/beretos-relance", racine);
	snprintf(vive, sizeof vive, "%s/db.sql", ici);
	snprintf(faite, sizeof faite, "%s.relance-faite", ici);
	snprintf(conf, sizeof conf, "%s", env("GARDIEN_CONF", "/etc/containers/containers.conf.d/50-gardien.conf"));
	snprintf(sock, sizeof sock, "%s", env("GARDIEN_SOCKET", "/run/podman/podman.sock"));
	if (argc == 3 && !strcmp(argv[1], "image")) return image(argv[2]);
	const char *a = argc == 2 ? argv[1] : "";
	if (!strcmp(a, "restaurer")) return restaurer();
	if (!strcmp(a, "garde")) return garde();
	if (!strcmp(a, "sauver")) return sauver() ? 1 : 0;
	if (!strcmp(a, "noter")) { noter_relance(); return 0; }
	if (!strcmp(a, "arretes")) { noter_arretes(); return 0; }
	if (!strcmp(a, "relancer")) return relancer();
	fputs("usage : gardien restaurer|garde|sauver|noter|arretes|relancer|image <fichier>\n", stderr);
	return 2;
}
