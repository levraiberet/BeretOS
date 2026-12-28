// ZIP : lecture de l'index (pour l'ouvrir comme un dossier) et extraction. Une archive vient souvent d'Internet :
// l'extraction se fait dans un processus a part, sous le compte 1000, ne cree jamais de lien et n'ecrit jamais
// hors du dossier choisi (noms verifies, puis chaque etage ouvert sans suivre les liens).
#include "app_fichiers.h"
#include <grp.h>
#include <sys/wait.h>
#include <zlib.h>

bool zip_name(const char *n) {
	size_t l = strlen(n);
	return l > 4 && !strcasecmp(n + l - 4, ".zip");
}
bool zip_split(const char *p, char *arc, char *inner) { // « /a/b.zip/c/d » : l'archive et « c/d »
	if (p[0] != '/') return false;
	for (const char *e = p + 1;; e++) {
		if (*e && *e != '/') continue;
		if (e - p > 4 && e - p < PATH_MAX && !strncasecmp(e - 4, ".zip", 4)) {
			char a[PATH_MAX];
			snprintf(a, sizeof a, "%.*s", (int)(e - p), p);
			struct stat st;
			if (!stat(a, &st) && S_ISREG(st.st_mode)) {
				if (arc) strcpy(arc, a);
				if (inner) snprintf(inner, PATH_MAX, "%s", *e ? e + 1 : "");
				return true;
			}
		}
		if (!*e) return false;
	}
}
static uint32_t le(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
static uint64_t le8(const uint8_t *p) { return le(p, 4) | (uint64_t)le(p + 4, 4) << 32; }
static bool utf8_ok(const uint8_t *s, int n) {
	for (int i = 0; i < n;) {
		int c = s[i++], k = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : -1;
		if (k < 0 || i + k > n) return false;
		while (k--) if ((s[i++] & 0xc0) != 0x80) return false;
	}
	return true;
}
// Les vieux ZIP de Windows ecrivent les noms en page de codes 437.
static const uint16_t cp437[128] = {
	0xc7,0xfc,0xe9,0xe2,0xe4,0xe0,0xe5,0xe7,0xea,0xeb,0xe8,0xef,0xee,0xec,0xc4,0xc5,0xc9,0xe6,0xc6,0xf4,0xf6,0xf2,0xfb,0xf9,0xff,0xd6,0xdc,0xa2,0xa3,0xa5,0x20a7,0x192,
	0xe1,0xed,0xf3,0xfa,0xf1,0xd1,0xaa,0xba,0xbf,0x2310,0xac,0xbd,0xbc,0xa1,0xab,0xbb,0x2591,0x2592,0x2593,0x2502,0x2524,0x2561,0x2562,0x2556,0x2555,0x2563,0x2551,0x2557,0x255d,0x255c,0x255b,0x2510,
	0x2514,0x2534,0x252c,0x251c,0x2500,0x253c,0x255e,0x255f,0x255a,0x2554,0x2569,0x2566,0x2560,0x2550,0x256c,0x2567,0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256b,0x256a,0x2518,0x250c,0x2588,0x2584,0x258c,0x2590,0x2580,
	0x3b1,0xdf,0x393,0x3c0,0x3a3,0x3c3,0xb5,0x3c4,0x3a6,0x398,0x3a9,0x3b4,0x221e,0x3c6,0x3b5,0x2229,0x2261,0xb1,0x2265,0x2264,0x2320,0x2321,0xf7,0x2248,0xb0,0x2219,0xb7,0x221a,0x207f,0xb2,0x25a0,0xa0};
static bool safe(const char *s) { // ni absolu, ni « . » ou « .. », ni etage trop long
	if (!*s || *s == '/' || (s[1] == ':' && (s[0] | 32) >= 'a' && (s[0] | 32) <= 'z')) return false;
	for (const char *p = s;;) {
		size_t l = strcspn(p, "/");
		if (!l || l > NAME_MAX || (p[0] == '.' && (l == 1 || (l == 2 && p[1] == '.')))) return false;
		if (!p[l]) return true;
		p += l + 1;
	}
}
static time_t dos_time(uint32_t d, uint32_t t) {
	struct tm m = {.tm_year = (d >> 9) + 80, .tm_mon = (d >> 5 & 15) - 1, .tm_mday = d & 31, .tm_hour = t >> 11, .tm_min = t >> 5 & 63, .tm_sec = (t & 31) * 2, .tm_isdst = -1};
	return mktime(&m);
}
static bool get(int fd, void *b, size_t n, uint64_t at) { return pread(fd, b, n, at) == (ssize_t)n; }
void zip_free(ZEnt *e, int n) { for (int i = 0; i < n; i++) free(e[i].name); free(e); }
static int read_index(int fd, ZEnt **out) { // -1 : pas un ZIP lisible
	struct stat st;
	if (fstat(fd, &st) || st.st_size < 22) return -1;
	static uint8_t tail[65557 + 20];
	size_t k = st.st_size < (off_t)sizeof tail ? (size_t)st.st_size : sizeof tail;
	if (!get(fd, tail, k, st.st_size - k)) return -1;
	long at = (long)k - 22;
	while (at >= 0 && !(le(tail + at, 4) == 0x06054b50 && (size_t)at + 22 + le(tail + at + 20, 2) <= k)) at--;
	if (at < 0) return -1;
	uint64_t count = le(tail + at + 10, 2), size = le(tail + at + 12, 4), off = le(tail + at + 16, 4), end = st.st_size - k + at;
	if ((count == 0xffff || size == 0xffffffff || off == 0xffffffff) && at >= 20 && le(tail + at - 20, 4) == 0x07064b50) { // ZIP64
		uint8_t z[56];
		uint64_t za = le8(tail + at - 20 + 8);
		if (za > (uint64_t)st.st_size || !get(fd, z, 56, za) || le(z, 4) != 0x06064b50) return -1;
		count = le8(z + 32); size = le8(z + 40); off = le8(z + 48); end = za;
	}
	if (size > 64 << 20 || count > 200000 || size > end || off > end - size) return -1;
	uint64_t base = end - size - off; // archive auto-extractible : des octets devant
	uint8_t *cd = malloc(size + 1);
	ZEnt *v = calloc(count + 1, sizeof *v);
	int n = 0;
	if (!cd || !v || !get(fd, cd, size, base + off)) goto bad;
	for (size_t p = 0; (uint64_t)n < count;) {
		if (p + 46 > size || le(cd + p, 4) != 0x02014b50) goto bad;
		const uint8_t *h = cd + p;
		size_t nl = le(h + 28, 2), el = le(h + 30, 2), cl = le(h + 32, 2);
		if (p + 46 + nl + el + cl > size) goto bad;
		ZEnt *e = &v[n];
		e->flags = le(h + 8, 2); e->method = le(h + 10, 2); e->crc = le(h + 16, 4);
		e->csize = le(h + 20, 4); e->size = le(h + 24, 4); e->at = le(h + 42, 4);
		e->mtime = dos_time(le(h + 14, 2), le(h + 12, 2));
		e->link = h[5] == 3 && S_ISLNK(le(h + 38, 4) >> 16);
		for (const uint8_t *x = h + 46 + nl; x + 4 <= h + 46 + nl + el;) {
			size_t id = le(x, 2), l = le(x + 2, 2);
			const uint8_t *d = x + 4, *de = d + l;
			if (de > h + 46 + nl + el) break;
			if (id == 1) {
				if (e->size == 0xffffffff && d + 8 <= de) e->size = le8(d), d += 8;
				if (e->csize == 0xffffffff && d + 8 <= de) e->csize = le8(d), d += 8;
				if (e->at == 0xffffffff && d + 8 <= de) e->at = le8(d);
			}
			x = de;
		}
		e->at += base;
		const uint8_t *raw = h + 46;
		bool utf = (e->flags & 0x800) || utf8_ok(raw, nl);
		e->name = malloc(nl * 3 + 1);
		if (!e->name) goto bad;
		size_t w = 0;
		bool nul = false;
		for (size_t i = 0; i < nl; i++) {
			uint8_t c = raw[i];
			if (!c) nul = true;
			if (c == '\\') c = '/';
			if (utf || c < 128) e->name[w++] = c; else w += utf8_put(e->name + w, cp437[c - 128]);
		}
		while (w > 1 && e->name[w - 1] == '/') w--, e->dir = true;
		e->name[w] = 0;
		e->unsafe = nul || !safe(e->name) || (e->flags & 0x800 && !utf8_ok(raw, nl));
		n++;
		p += 46 + nl + el + cl;
	}
	free(cd);
	*out = v;
	return n;
bad:
	free(cd);
	zip_free(v, n);
	return -1;
}
int zip_list(const char *arc, ZEnt **out) {
	int fd = open(arc, O_RDONLY | O_CLOEXEC | O_NONBLOCK), n = fd < 0 ? -1 : read_index(fd, out);
	if (fd >= 0) close(fd);
	return n;
}
static bool under(const char *name, const char *sel) { size_t l = strlen(sel); return !l || (!strncmp(name, sel, l) && (!name[l] || name[l] == '/')); }
// ZIP_OK : tout peut etre extrait ici ; sinon la raison (les autres formats passent par les logiciels du SSD).
int zip_check(const ZEnt *v, int n, const char *sel, uint64_t *bytes) {
	int r = ZIP_OK;
	*bytes = 0;
	for (int i = 0; i < n; i++) {
		if (v[i].unsafe || !under(v[i].name, sel)) continue;
		if (v[i].flags & 1) return ZIP_LOCKED;
		if (v[i].method != 0 && v[i].method != 8) r = ZIP_METHOD;
		*bytes += v[i].size;
	}
	return r;
}
// Ouvre le dossier parent de rel sous root, en creant les etages, sans jamais suivre un lien.
static int parent_of(int root, const char *rel, const char **leaf) {
	int fd = fcntl(root, F_DUPFD_CLOEXEC, 0);
	const char *p = rel, *s;
	while (fd >= 0 && (s = strchr(p, '/'))) {
		char c[NAME_MAX + 1];
		snprintf(c, sizeof c, "%.*s", (int)(s - p), p);
		mkdirat(fd, c, 0755);
		int next = openat(fd, c, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		close(fd);
		fd = next;
		p = s + 1;
	}
	*leaf = p;
	return fd;
}
static int one(int in, int out, const ZEnt *e, ZipJob *j) { // 0 bon, 1 archive abimee, 2 disque plein, 3 annule
	uint8_t h[30], ib[65536], ob[65536];
	if (!get(in, h, 30, e->at) || le(h, 4) != 0x04034b50) return 1;
	uint64_t at = e->at + 30 + le(h + 26, 2) + le(h + 28, 2), left = e->csize, done = 0;
	uint32_t crc = crc32(0, NULL, 0);
	z_stream z = {0};
	bool deflate_ = e->method == 8;
	if (deflate_ && inflateInit2(&z, -15) != Z_OK) return 1;
	int r = 0, zr = Z_OK;
	while (!r && (deflate_ ? zr != Z_STREAM_END : left > 0)) {
		if (j->stop && *j->stop) { r = 3; break; }
		if (!z.avail_in) {
			size_t k = left < sizeof ib ? left : sizeof ib;
			if (!k || !get(in, ib, k, at)) { r = 1; break; }
			at += k; left -= k;
			z.next_in = ib; z.avail_in = k;
		}
		uint8_t *w = ib;
		size_t wn;
		if (deflate_) {
			z.next_out = ob; z.avail_out = sizeof ob;
			zr = inflate(&z, Z_NO_FLUSH);
			if (zr != Z_OK && zr != Z_STREAM_END) { r = 1; break; }
			w = ob; wn = sizeof ob - z.avail_out;
		} else wn = z.avail_in, z.avail_in = 0;
		if (wn > e->size - done) { r = 1; break; } // plus gros qu'annonce : bombe ou fichier abime
		crc = crc32(crc, w, wn);
		done += wn;
		for (size_t o = 0; o < wn;) { ssize_t k = write(out, w + o, wn - o); if (k <= 0) { r = 2; break; } o += k; }
		if (j->done) *j->done += wn;
		if (j->tick) j->tick();
	}
	if (deflate_) inflateEnd(&z);
	return r ? r : done != e->size || crc != e->crc ? 1 : 0;
}
static void extract(int in, int root, const ZEnt *v, int n, const char *sel, ZipJob *j) { // dans le processus sans droits
	const char *cut = strrchr(sel, '/'); // « a/b » choisi : on ecrit « b/... »
	size_t skip = cut ? (size_t)(cut + 1 - sel) : 0;
	for (int i = 0; i < n && !(j->stop && *j->stop); i++) {
		const ZEnt *e = &v[i];
		if (!under(e->name, sel)) continue;
		if (e->unsafe || e->link) { ++*j->skipped; continue; }
		const char *rel = e->name + skip, *leaf;
		int d = parent_of(root, rel, &leaf);
		if (d < 0) { ++*j->skipped; continue; }
		if (e->dir) { if (mkdirat(d, leaf, 0755) && errno != EEXIST) ++*j->skipped; close(d); continue; }
		if (j->cur) snprintf(j->cur, 256, "%s", leaf);
		int out = openat(d, leaf, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
		if (out < 0) { if (errno == ENOSPC) { *j->failed = 2; close(d); return; } ++*j->skipped; close(d); continue; }
		int r = one(in, out, e, j);
		struct timespec t[2] = {{.tv_sec = e->mtime}, {.tv_sec = e->mtime}};
		futimens(out, t);
		if (close(out) && !r) r = 2;
		if (r) unlinkat(d, leaf, 0);
		close(d);
		if (r) { *j->failed = r; return; }
	}
}
// Extrait sel (vide : tout) dans dest, dossier neuf. Rend faux si rien n'a pu etre fait.
bool zip_extract(const char *arc, const char *sel, const char *dest, ZipJob *j) {
	int in = open(arc, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
	if (mkdir(dest, 0755) && errno != EEXIST) { if (in >= 0) close(in); return false; }
	if (chown(dest, 1000, 1000)) {}
	int root = open(dest, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC), st = 0;
	pid_t p = in < 0 || root < 0 ? -1 : fork();
	if (!p) {
		// EINVAL : compte 1000 inconnu dans la racine d'essai ; sur la machine, l'abandon des droits doit reussir.
		if (!geteuid() && (setgroups(0, NULL) || setgid(1000) || setuid(1000)) && errno != EINVAL && errno != EPERM) _exit(1);
		ZEnt *v;
		int n = read_index(in, &v);
		if (n < 0) _exit(1);
		extract(in, root, v, n, sel, j);
		_exit(0);
	}
	if (in >= 0) close(in);
	if (root >= 0) close(root);
	while (p > 0 && !waitpid(p, &st, WNOHANG)) {
		if (j->stop && *j->stop) kill(p, SIGKILL);
		usleep(30000);
		if (j->tick) j->tick();
	}
	return p > 0 && WIFEXITED(st) && !WEXITSTATUS(st);
}
