// borne <profil> programme [arguments] : lance un service avec le strict necessaire (compte, droits, dossiers, appels systeme).
// Les services qui lisent des donnees venues du reseau ou des programmes n'ont ainsi plus les moyens de toucher au reste :
// une faille dans l'un d'eux ne donne pas la machine. Ne reste pas en memoire : il devient le programme.
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

enum { NET_BIND = 10, NET_ADMIN = 12, NET_RAW = 13, SYS_TIME = 25 }; // linux/capability.h
#define CAP(c) (1ull << (c))
// Droits Landlock sur les fichiers (linux/landlock.h, absent de certaines racines de construction)
enum { EXECUTER = 1, ECRIRE = 2, LIRE_F = 4, LISTER = 8, RETIRER_D = 16, RETIRER = 32, CREER_D = 128, CREER = 256, CREER_PRISE = 512, CREER_LIEN = 4096, DEPLACER = 1 << 13, VIDER = 1 << 14, TOUT = (1 << 15) - 1 };
enum { L = EXECUTER | LIRE_F | LISTER, E = L | ECRIRE | VIDER | RETIRER_D | RETIRER | CREER_D | CREER | CREER_PRISE | CREER_LIEN };
enum { SANS_UNIX = 1, SANS_CONNEXION = 2, SANS_SIGNAUX = 4, SANS_HEURE = 8 }; // appels refuses en plus
typedef struct { const char *chemin; int droits; } Dossier;
#define SYSTEME {"/bin", L}, {"/sbin", L}, {"/lib", L}, {"/usr", L}
static const struct Profil { const char *nom; unsigned uid, gid; uint64_t caps; int refus; Dossier d[20]; } profils[] = {
	// udhcpc et son script, wpa_supplicant et wpa_cli : adresses, routes et paquets bruts, rien d'autre
	{"reseau", 101, 102, CAP(NET_BIND) | CAP(NET_ADMIN) | CAP(NET_RAW), SANS_HEURE,
		{SYSTEME, {"/etc", LIRE_F | LISTER}, {"/proc", LIRE_F | LISTER}, {"/sys", LIRE_F | LISTER}, {"/dev", LIRE_F | ECRIRE | LISTER}, {"/run/beretos/reseau", E}, {"/run/wpa", E}, {"/tmp", E}, {"/etc/resolv.conf", LIRE_F | ECRIRE | VIDER}}},
	// ntpd exige l'utilisateur 0 : il n'en garde que le reglage de l'heure, et ne peut joindre aucun service de la machine
	{"heure", 0, 0, CAP(SYS_TIME), SANS_UNIX | SANS_SIGNAUX, {SYSTEME, {"/etc/resolv.conf", LIRE_F}, {"/etc/hosts", LIRE_F}, {"/etc/services", LIRE_F}, {"/dev/null", LIRE_F | ECRIRE}, {"/dev/urandom", LIRE_F}}},
	// syslogd : lit ce que tout programme veut bien lui envoyer
	{"journal", 0, 0, 0, SANS_CONNEXION | SANS_SIGNAUX | SANS_HEURE, {SYSTEME, {"/etc/passwd", LIRE_F}, {"/dev", LISTER | CREER_PRISE | RETIRER}, {"/dev/null", LIRE_F | ECRIRE}, {"/var/log", E}}},
};
static int rate(const char *quoi) { fprintf(stderr, "borne : %s : %s\n", quoi, strerror(errno)); return 126; }

static int dossiers(const struct Profil *p) {
	struct { uint64_t fichiers, reseau, portee; } a = {TOUT, 0, 0};
	int abi = syscall(444, NULL, 0, 1);
	if (abi < 1) { fprintf(stderr, "borne : ce noyau n'a pas Landlock, dossiers non limites\n"); return 0; }
	if (abi < 2) a.fichiers &= ~DEPLACER;
	if (abi < 3) a.fichiers &= ~VIDER;
	if (abi >= 4) a.reseau = 3; // aucune connexion ni ecoute TCP : ces services ne parlent qu'en UDP ou en paquets bruts
	if (abi >= 6) a.portee = 3; // ni signaux ni prises abstraites hors du service
	int r = syscall(444, &a, abi >= 6 ? 24 : abi >= 4 ? 16 : 8, 0);
	if (r < 0) return -1;
	for (const Dossier *d = p->d; d->chemin; d++) {
		struct __attribute__((packed)) { uint64_t droits; int fd; } regle = {d->droits & a.fichiers, open(d->chemin, O_PATH | O_CLOEXEC)};
		struct stat st;
		if (regle.fd < 0) { if (errno == ENOENT) continue; return -1; } // absent : reste interdit
		if (!fstat(regle.fd, &st) && !S_ISDIR(st.st_mode)) regle.droits &= EXECUTER | ECRIRE | LIRE_F | VIDER;
		if (syscall(445, r, 1, &regle, 0)) return -1;
		close(regle.fd);
	}
	int e = syscall(446, r, 0);
	close(r);
	return e;
}
static int droits(const struct Profil *p) {
	struct { uint32_t version; int pid; } h = {0x20080522, 0};
	struct { uint32_t effectif, permis, herite; } z[2] = {{p->caps, p->caps, p->caps}, {p->caps >> 32, p->caps >> 32, p->caps >> 32}};
	for (int c = 0; c < 64; c++) if (!(p->caps & CAP(c)) && prctl(PR_CAPBSET_DROP, c, 0, 0, 0)) { if (errno == EINVAL) break; return -1; }
	if (prctl(PR_SET_KEEPCAPS, 1, 0, 0, 0) || setgroups(0, NULL) || setresgid(p->gid, p->gid, p->gid) || setresuid(p->uid, p->uid, p->uid) || syscall(SYS_capset, &h, z)) return -1;
	for (int c = 0; c < 64; c++) if (p->caps & CAP(c) && prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_RAISE, c, 0, 0)) return -1;
	return prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
}
static int appels(const struct Profil *p) {
	static const int jamais[] = {SYS_ptrace, SYS_mount, SYS_umount2, SYS_pivot_root, SYS_chroot, SYS_unshare, SYS_setns, SYS_reboot, SYS_kexec_load, SYS_kexec_file_load, SYS_init_module, SYS_finit_module, SYS_delete_module,
		SYS_swapon, SYS_swapoff, SYS_bpf, SYS_perf_event_open, SYS_keyctl, SYS_add_key, SYS_request_key, SYS_userfaultfd, SYS_process_vm_readv, SYS_process_vm_writev, SYS_acct, SYS_quotactl, SYS_open_by_handle_at,
		SYS_iopl, SYS_ioperm, 425, 426, 427, 428, 429, 430, 431, 432, 433, 442}; // io_uring, puis la nouvelle API de montage
	static const int signaux[] = {SYS_kill, SYS_tkill, SYS_tgkill, SYS_rt_sigqueueinfo, SYS_rt_tgsigqueueinfo, 424}, heure[] = {SYS_settimeofday, SYS_clock_settime, SYS_adjtimex, SYS_clock_adjtime};
	struct sock_filter f[128];
	int n = 0, liste[64], k = 0;
	#define AJOUTE(t) for (size_t i = 0; i < sizeof t / sizeof *t; i++) liste[k++] = t[i]
	AJOUTE(jamais);
	if (p->refus & SANS_SIGNAUX) AJOUTE(signaux);
	if (p->refus & SANS_HEURE) AJOUTE(heure);
	if (p->refus & SANS_CONNEXION) liste[k++] = SYS_connect;
	#define OP(c, v) f[n++] = (struct sock_filter)BPF_STMT(c, v)
	#define SI(c, v, oui, non) f[n++] = (struct sock_filter)BPF_JUMP(c, v, oui, non)
	OP(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch));
	SI(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0);
	OP(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);
	OP(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr));
	SI(BPF_JMP | BPF_JGE | BPF_K, 0x40000000, 0, 1);
	OP(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS);
	for (int i = 0; i < k; i++) { SI(BPF_JMP | BPF_JEQ | BPF_K, liste[i], 0, 1); OP(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM); }
	if (p->refus & SANS_UNIX) {
		SI(BPF_JMP | BPF_JEQ | BPF_K, SYS_socket, 0, 3);
		OP(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0]));
		SI(BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 0, 1);
		OP(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM);
	}
	OP(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
	struct sock_fprog prog = {n, f};
	return prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog);
}
int main(int argc, char **argv) {
	const struct Profil *p = NULL;
	for (size_t i = 0; argc > 2 && i < sizeof profils / sizeof *profils; i++) if (!strcmp(argv[1], profils[i].nom)) p = &profils[i];
	if (!p) { fprintf(stderr, "usage : borne reseau|heure|journal programme [arguments]\n"); return 2; }
	setrlimit(RLIMIT_CORE, &(struct rlimit){0, 0});
	if (syscall(SYS_close_range, 3u, ~0u, 0u)) return rate("descripteurs");
	if (droits(p)) return rate("droits");
	if (dossiers(p)) return rate("dossiers");
	if (appels(p)) return rate("appels systeme");
	execvp(argv[2], argv + 2);
	return rate(argv[2]);
}
