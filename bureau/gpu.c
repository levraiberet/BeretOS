// Cote bureau de la compression par la puce. L'aide est embarquee dans le bureau, copiee dans /run et lancee dans les logiciels
// du SSD (mesa, intel-media-driver). L'image passe par une memoire partagee. Le bureau ne l'attend jamais plus de 100 ms :
// absente, lente ou plantee, elle est tuee et la compression revient au processeur. Trois echecs : abandon jusqu'au redemarrage.
#include "bureau.h"
#include "gpu.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <turbojpeg.h>

extern const uint8_t aide_debut[], aide_fin[]; // aide-bin.S
#define COPIE "/run/beretos/jpeg-aide"

static int sock = -1, sw, sh, pitch, fails, checked;
static pid_t pid, mort[4];
static uint8_t *mem;
static size_t at, size;
static bool ready;
static double since, retry;

static void reap(void) {
	for (int i = 0; i < 4; i++) if (mort[i] && waitpid(mort[i], NULL, WNOHANG)) mort[i] = 0;
}
void gpu_stop(void) {
	if (sock >= 0) close(sock);
	if (pid > 0) { // tout son groupe, meme encore dans le script de lancement
		kill(-pid, SIGKILL); kill(pid, SIGKILL);
		for (int i = 0; i < 4; i++) if (!mort[i]) { mort[i] = pid; break; }
	}
	if (mem) munmap(mem, size);
	sock = -1; pid = 0; mem = NULL; ready = false;
	reap();
}
static void failed(const char *why) {
	fprintf(stderr, "bureau: compression par la puce : %s, retour au processeur\n", why);
	gpu_stop();
	fails++;
	retry = now() + 30;
}
// BUREAU_JPEG : autre programme (essais) ou "non". Sans lui : l'aide embarquee, dans les logiciels du SSD.
static bool start(int w, int h) {
	const char *env = getenv("BUREAU_JPEG");
	size_t n = aide_fin - aide_debut;
	if (env && !strcmp(env, "non")) return false;
	if (!env) {
		if (!n || access("/dev/dri/renderD128", F_OK) || access("/run/beretos/atelier.pret", F_OK)) return false; // logiciels pas encore montes
		static bool copied;
		if (!copied) {
			unlink(COPIE);
			int f = open(COPIE, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0755);
			copied = f >= 0 && write(f, aide_debut, n) == (ssize_t)n && !fchmod(f, 0755);
			if (f >= 0) close(f);
			if (!copied) return false;
		}
	}
	pitch = (w * 4 + 127) & ~127; // 64 ne suffit pas : la puce refuse alors certaines largeurs (1450)
	at = ((size_t)pitch * ((h + 31) & ~31) + 4095) & ~4095ul;
	size = at + (((size_t)w * h + 4095) & ~4095ul);
	int m = memfd_create("ecran", MFD_CLOEXEC | MFD_ALLOW_SEALING), s[2] = {-1, -1};
	if (m < 0 || ftruncate(m, size) || fcntl(m, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) || // l'aide ne peut pas la raccourcir sous nos pieds
		socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, s) ||
		(mem = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, m, 0)) == MAP_FAILED) {
		mem = NULL;
		if (m >= 0) close(m);
		if (s[0] >= 0) { close(s[0]); close(s[1]); }
		return false;
	}
	char a[4][24];
	snprintf(a[0], 24, "%d", w); snprintf(a[1], 24, "%d", h); snprintf(a[2], 24, "%d", pitch); snprintf(a[3], 24, "%zu", at);
	pid = fork();
	if (!pid) {
		setpgid(0, 0);
		signal(SIGPIPE, SIG_DFL);
		int in = fcntl(s[1], F_DUPFD, 10), shm = fcntl(m, F_DUPFD, 10), null = open("/dev/null", O_WRONLY);
		dup2(in, 0); dup2(null, 1); dup2(shm, 3);
		syscall(SYS_close_range, 4, ~0u, 0); // rien d'autre du bureau : ni carte d'affichage, ni sockets
		if (env) execl(env, env, a[0], a[1], a[2], a[3], (char *)NULL);
		else execlp("atelier", "atelier", COPIE, a[0], a[1], a[2], a[3], (char *)NULL);
		_exit(127);
	}
	close(s[1]); close(m);
	if (pid < 0) { close(s[0]); pid = 0; munmap(mem, size); mem = NULL; return false; }
	sock = s[0]; sw = w; sh = h; ready = false; checked = 0; since = now();
	return true;
}
bool gpu_ready(int w, int h) {
	reap();
	if (sock >= 0 && (w != sw || h != sh)) gpu_stop();
	if (sock < 0) {
		if (fails >= 3 || now() < retry) return false;
		if (!start(w, h)) retry = now() + 5;
		return false;
	}
	if (!ready) {
		int32_t r;
		ssize_t n = recv(sock, &r, 4, MSG_DONTWAIT);
		if (n == 4 && !r) ready = true;
		else if (n >= 0 || (errno != EAGAIN && errno != EINTR)) failed("aide indisponible");
		else if (now() - since > 15) failed("aide muette au demarrage");
	}
	return ready;
}
// L'image rendue est verifiee avant de partir : en-tete aux bonnes dimensions et fin presente ; les deux premieres de chaque
// aide sont en plus decompressees et comparees a l'ecran (pilote qui rend n'importe quoi). Une image abimee couperait le PC.
static bool sound_image(const uint8_t *j, size_t n, const uint32_t *screen, int x, int y, int w, int h) {
	static tjhandle tj;
	int jw, jh, sub, cs;
	if (n < 128 || j[0] != 0xff || j[1] != 0xd8 || j[n - 2] != 0xff || j[n - 1] != 0xd9) return false;
	if (!tj && !(tj = tjInitDecompress())) return false;
	if (tjDecompressHeader3(tj, j, n, &jw, &jh, &sub, &cs) || jw != w || jh != h) return false;
	if (checked >= 2) return true;
	uint32_t *px = malloc((size_t)w * h * 4);
	bool ok = px && !tjDecompress2(tj, j, n, (uint8_t *)px, w, w * 4, h, TJPF_BGRX, TJFLAG_FASTUPSAMPLE);
	long long diff = 0;
	for (int i = 0; ok && i < h; i += 4) for (int k = 0; k < w; k += 4) {
		uint32_t a = screen[(size_t)(y + i) * sw + x + k], b = px[(size_t)i * w + k];
		for (int s = 0; s < 24; s += 8) diff += abs((int)(a >> s & 255) - (int)(b >> s & 255));
	}
	free(px);
	ok = ok && diff < 3LL * 12 * ((w + 3) / 4) * ((h + 3) / 4); // 12 niveaux d'ecart moyen : un JPEG 85 en fait 3 environ
	checked += ok;
	return ok;
}
size_t gpu_jpeg(const uint32_t *screen, int x, int y, int w, int h, int q, const uint8_t **jpeg) {
	if (!ready || x + w > sw || y + h > sh) return 0;
	for (int i = y; i < y + h; i++) memcpy(mem + (size_t)i * pitch + x * 4, screen + (size_t)i * sw + x, (size_t)w * 4);
	GpuJob j = {x, y, w, h, q};
	int32_t n = -1;
	struct pollfd p = {sock, POLLIN, 0};
	int got;
	if (send(sock, &j, sizeof j, MSG_DONTWAIT | MSG_NOSIGNAL) != sizeof j) { failed("aide partie"); return 0; }
	for (double end = now() + 0.1; (got = poll(&p, 1, imax(0, (end - now()) * 1000))) < 0 && errno == EINTR;) {}
	if (got <= 0) { failed("plus de 100 ms sans reponse"); return 0; }
	if (recv(sock, &n, 4, MSG_DONTWAIT) != 4) { failed("aide plantee"); return 0; }
	static uint8_t *copy; // copie : l'aide ne peut plus la changer apres verification
	static size_t cap;
	if (n < 0 || (size_t)n > size - at) { failed("image refusee"); return 0; }
	if ((size_t)n > cap) { uint8_t *c = realloc(copy, n); if (!c) return 0; copy = c; cap = n; }
	memcpy(copy, mem + at, n);
	if (!sound_image(copy, n, screen, x, y, w, h)) { failed("image abimee"); return 0; }
	*jpeg = copy;
	return n;
}
