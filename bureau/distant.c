// Ecran a distance : un client a la fois. Le mini PC garde en memoire la copie exacte de ce que montre le PC et n'envoie que
// la difference, par carres de 64 pixels : deplacement de lignes (defilement), couleurs exactes (textes, interface)
// ou JPEG (photos, video), remplace par l'image exacte des que la zone ne bouge plus.
// Chemin : ssh ouvre la session et transmet une cle neuve ; l'image passe ensuite par une connexion directe chiffree
// par le noyau (TLS 1.3, AES-GCM), car le ssh de Windows ne depasse pas 7 Mo/s.
// Vers le client : [type u8][longueur u32][donnees]. S taille, M deplacement, R zone exacte, J zone JPEG, F fin d'image, C curseur, T presse-papiers,
// A son (PCM 48 kHz stereo 16 bits), glisse entre deux messages d'image pour ne pas les attendre.
// Depuis le client, meme forme : s taille voulue, m souris, b bouton, w molette, f molette fine, k touche, a image recue, t presse-papiers, p pret a jouer le son.
#include "wm_int.h"
#include "gpu.h"
#include "son.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/tls.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <turbojpeg.h>

#define MAX_IN (1 << 20)
#define TL 64
static int lst = -1, cli = -1;
static uint8_t *out, in[MAX_IN + 8];
static size_t out_len, out_off, out_cap, in_len, msg_end; // msg_end : fin du message d'image en cours d'envoi
static pthread_mutex_t tx = PTHREAD_MUTEX_INITIALIZER;    // socket partage avec le fil du son
static uint8_t snd[1 << 15];                              // son pas encore parti : 170 ms au plus
static size_t snd_len, snd_off;
static Rect todo[12];
static int ntodo, inflight, sent_w, sent_h, sent_cur, sent_clip;
static bool keys[256], btn[3];
extern int cursor_kind, clip_serial;
static bool hello;              // le client a dit quelle taille il veut
static int want_w, want_h;
static uint64_t *seen;          // ce que montre le PC : une empreinte par ligne de chaque carre, pas une copie de l'ecran
static struct Tile { double at; uint8_t kind, lossy; } *tiles;
static int tw, th, nlossy;
static double sent_at;

bool distant_on(void) { return cli >= 0; }
static const char *path(void) { return getenv("BUREAU_ECRAN") ?: "/run/beretos/ecran.sock"; }

static bool room(size_t n) {
	if (out_len + n <= out_cap) return true;
	size_t c = (out_len + n) * 3 / 2;
	uint8_t *p = realloc(out, c);
	if (!p) return false;
	out = p; out_cap = c;
	return true;
}
static void u16(uint8_t *p, int v) { p[0] = v; p[1] = v >> 8; }
static void u32(uint8_t *p, uint32_t v) { u16(p, v); u16(p + 2, v >> 16); }
static int g16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t g32(const uint8_t *p) { return g16(p) | (uint32_t)g16(p + 2) << 16; }
static void msg(char type, const void *d, size_t n) {
	if (!room(n + 5)) return;
	out[out_len] = type; u32(out + out_len + 1, n);
	memcpy(out + out_len + 5, d, n);
	out_len += n + 5;
}
// Suites : 0-127 = 1 a 128 pixels bruts, 128+n = comme a gauche, 192+n = comme au-dessus (n = 63 : deux octets de plus).
static uint8_t *run(uint8_t *o, int op, int n) {
	while (n) {
		if (n < 64) { *o++ = op | (n - 1); return o; }
		int k = imin(n, 64 + 65535);
		*o++ = op | 63; u16(o, k - 64); o += 2; n -= k;
	}
	return o;
}
static void send_exact(Rect r) {
	size_t n = (size_t)r.w * r.h;
	if (!room(n * 3 + n / 128 + r.h * 8 + 64)) return;
	uint8_t *h = out + out_len, *o = h + 13, *lit = NULL;
	uint32_t left = 0;
	int rl = 0, ru = 0, nl = 0;
	for (int y = 0; y < r.h; y++) {
		const uint32_t *p = screen_px + (size_t)(r.y + y) * W + r.x, *u = p - W;
		for (int x = 0; x < r.w; x++) {
			uint32_t c = p[x] & 0xffffff;
			bool up = y && c == (u[x] & 0xffffff), lf = c == left;
			left = c;
			if (ru) { if (up) { ru++; continue; } o = run(o, 192, ru); ru = 0; }
			else if (rl) { if (lf) { rl++; continue; } o = run(o, 128, rl); rl = 0; }
			if (up) { ru = 1; nl = 0; continue; }
			if (lf) { rl = 1; nl = 0; continue; }
			if (!nl) lit = o++;
			*lit = nl; o[0] = c; o[1] = c >> 8; o[2] = c >> 16; o += 3;
			nl = (nl + 1) & 127;
		}
	}
	if (ru) o = run(o, 192, ru);
	if (rl) o = run(o, 128, rl);
	h[0] = 'R'; u32(h + 1, o - h - 5);
	u16(h + 5, r.x); u16(h + 7, r.y); u16(h + 9, r.w); u16(h + 11, r.h);
	out_len = o - out;
}
static void head(uint8_t *h, char type, size_t n, Rect r) {
	h[0] = type; u32(h + 1, n + 8);
	u16(h + 5, r.x); u16(h + 7, r.y); u16(h + 9, r.w); u16(h + 11, r.h);
}
// Compression par bandes sur trois coeurs : deux aides endormis le reste du temps, et le fil principal.
#define HELPERS 2
static struct Band { Rect r; uint8_t *b; unsigned long n, cap; } *band;
static int nband, cband, next_band, busy;
static pthread_mutex_t bm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t bgo = PTHREAD_COND_INITIALIZER, bdone = PTHREAD_COND_INITIALIZER;
static tjhandle tjs[HELPERS + 1];
static void squeeze(int who) { // sous bm
	while (next_band < nband) {
		struct Band *j = &band[next_band++];
		pthread_mutex_unlock(&bm);
		if (tjCompress2(tjs[who], (const uint8_t *)(screen_px + (size_t)j->r.y * W + j->r.x), j->r.w, W * 4, j->r.h, TJPF_BGRX, &j->b, &j->n, TJSAMP_420, 85, TJFLAG_NOREALLOC | TJFLAG_FASTDCT)) j->n = 0;
		pthread_mutex_lock(&bm);
	}
}
static void *helper(void *p) {
	pthread_mutex_lock(&bm);
	for (;;) {
		while (next_band >= nband) pthread_cond_wait(&bgo, &bm);
		busy++;
		squeeze((int)(intptr_t)p);
		if (!--busy) pthread_cond_signal(&bdone);
	}
	return NULL;
}
static bool codec_init(void) {
	static bool started;
	for (int i = 0; i <= HELPERS; i++) if (!tjs[i] && !(tjs[i] = tjInitCompress())) return false;
	pthread_attr_t a;
	pthread_t t;
	pthread_attr_init(&a); pthread_attr_setstacksize(&a, 256 << 10); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
	for (intptr_t i = 1; !started && i <= HELPERS; i++) if (pthread_create(&t, &a, helper, (void *)i)) perror("compression");
	started = true;
	return true;
}
static void add_band(Rect r) {
	if (nband == cband) {
		struct Band *n = realloc(band, (cband + 16) * sizeof *n);
		if (!n) return;
		band = n; memset(band + cband, 0, 16 * sizeof *n); cband += 16;
	}
	struct Band *j = &band[nband];
	j->r = r; j->n = tjBufSize(r.w, r.h, TJSAMP_420);
	if (j->n > j->cap) { free(j->b); j->b = malloc(j->n); j->cap = j->b ? j->n : 0; if (!j->b) return; }
	nband++;
}
static void send_photos(void) {
	if (!nband) return;
	pthread_mutex_lock(&bm);
	next_band = 0;
	if (nband > 1) pthread_cond_broadcast(&bgo);
	squeeze(0);
	while (busy) pthread_cond_wait(&bdone, &bm);
	int n = nband;
	nband = next_band = 0;
	pthread_mutex_unlock(&bm);
	for (int i = 0; i < n; i++) {
		struct Band *j = &band[i];
		if (!j->n || !room(j->n + 13)) { send_exact(j->r); continue; }
		head(out + out_len, 'J', j->n, j->r);
		memcpy(out + out_len + 13, j->b, j->n);
		out_len += j->n + 13;
	}
}
// Grande zone (video) : par la puce Intel si elle est prete, sinon comme les autres, par le processeur.
static int gpu_min(void) { // en pixels ; BUREAU_JPEG_MIN : essais
	static int m;
	if (!m) m = getenv("BUREAU_JPEG_MIN") ? imax(1 << 12, atoi(getenv("BUREAU_JPEG_MIN"))) : 1 << 17;
	return m;
}
static bool by_gpu(Rect r) {
	const uint8_t *j;
	if (r.w * r.h < gpu_min() || (r.w | r.h) & 1) return false;
	size_t n = gpu_jpeg(screen_px, r.x, r.y, r.w, r.h, 85, &j); // 0 aussi quand l'aide n'est pas (ou plus) la
	if (!n) return false;
	if (!room(n + 13)) return false;
	head(out + out_len, 'J', n, r);
	memcpy(out + out_len + 13, j, n);
	out_len += n + 13;
	return true;
}
static Rect tile_rect(int x, int y, int w, int h) { return intersect(rect(x * TL, y * TL, w * TL, h * TL), rect(0, 0, W, H)); }
static void lossy(struct Tile *t, bool on) { nlossy += on - t->lossy; t->lossy = on; }
static uint64_t row_hash(int col, int y) { // la ligne y de la colonne de carres col, telle qu'a l'ecran
	int n = imin(TL, W - col * TL);
	const uint32_t *p = screen_px + (size_t)y * W + col * TL;
	uint64_t h = 1469598103934665603ull, v;
	for (int i = 0; i + 1 < n; i += 2) { memcpy(&v, p + i, 8); h = (h ^ v) * 0x9e3779b97f4a7c15ull; h ^= h >> 29; }
	if (n & 1) { h = (h ^ p[n - 1]) * 0x9e3779b97f4a7c15ull; h ^= h >> 29; }
	return h;
}
static bool tile_note(int col, Rect c) { // note les empreintes du carre ; vrai si quelque chose a change
	bool diff = false;
	for (int y = c.y; y < c.y + c.h; y++) {
		uint64_t h = row_hash(col, y), *s = &seen[(size_t)y * tw + col];
		diff |= *s != h;
		*s = h;
	}
	return diff;
}
static bool photo(Rect r, int pct) { // beaucoup de pixels differents de leurs deux voisins : ni texte ni interface
	int n = 0;
	for (int y = r.y + 3; y < r.y + r.h; y += 8) {
		const uint32_t *p = screen_px + (size_t)y * W, *u = p - W;
		for (int x = r.x + 1; x < r.x + r.w; x++) n += (p[x] != p[x - 1]) & (p[x] != u[x]);
	}
	return n * 800 > pct * r.w * r.h;
}
// Defilement : retrouve les memes lignes plus haut ou plus bas dans l'image du PC et ordonne un simple deplacement.
static void scroll(Rect r) {
	if (r.w < 256 || r.h < 128 || r.h > 4096) return;
	static uint64_t ho[4096], hn[4096];
	static int16_t slot[16384];
	static uint16_t votes[8192];
	for (int band = 1; band <= 3; band++) {
		int col = (r.x + r.w * band / 4) / TL, two = (col - 1) * TL >= r.x, moved = 0, best = 0, dy = 0;
		for (int i = 0; i < r.h; i++) {
			ho[i] = seen[(size_t)(r.y + i) * tw + col]; hn[i] = row_hash(col, r.y + i);
			if (two) { ho[i] = ho[i] * 3 ^ seen[(size_t)(r.y + i) * tw + col - 1]; hn[i] = hn[i] * 3 ^ row_hash(col - 1, r.y + i); }
			moved += ho[i] != hn[i];
		}
		if (moved * 4 < r.h) continue;
		memset(slot, -1, sizeof slot); memset(votes, 0, sizeof votes);
		for (int i = 0; i < r.h; i++) { // -2 : ligne presente plusieurs fois, elle ne prouve rien
			int k = ho[i] >> 50;
			while (slot[k] != -1 && ho[slot[k] & 4095] != ho[i]) k = (k + 1) & 16383;
			slot[k] = slot[k] == -1 ? i : (slot[k] & 4095) | 4096;
		}
		for (int i = 0; i < r.h; i++) {
			int k = hn[i] >> 50;
			while (slot[k] != -1 && ho[slot[k] & 4095] != hn[i]) k = (k + 1) & 16383;
			if (slot[k] < 0 || slot[k] & 4096 || slot[k] == i) continue;
			int v = ++votes[slot[k] - i + 4096];
			if (v > best) { best = v; dy = slot[k] - i; }
		}
		if (best < 24) continue;
		int y0 = 0, y1 = 0, from = -1, last = 0; // plus longue suite de lignes deplacees, petits trous admis
		for (int i = imax(0, -dy); i < imin(r.h, r.h - dy); i++) {
			if (hn[i] != ho[i + dy]) continue;
			if (from < 0 || i - last > 64) from = i;
			last = i;
			if (last + 1 - from > y1 - y0) { y0 = from; y1 = last + 1; }
		}
		if (y1 - y0 < 64) continue;
		int x0 = col * TL, x1 = x0; // colonnes qui suivent le meme mouvement
		for (int side = 0; side < 2; side++)
			for (int x = side ? x0 : x0 - TL; side ? imin(x + TL, W) <= r.x + r.w && x < W : x >= r.x; x += side ? TL : -TL) { // carres entiers
				int ok = 0, seen_rows = 0;
				for (int i = y0; i < y1; i += imax(1, (y1 - y0) / 24)) {
					if (hn[i] != ho[i + dy]) continue;
					seen_rows++;
					ok += row_hash(x / TL, r.y + i) == seen[(size_t)(r.y + i + dy) * tw + x / TL];
				}
				if (ok * 8 < seen_rows * 7) break;
				if (side) x1 = imin(x + TL, W); else x0 = x;
			}
		if (x1 - x0 < 128) continue;
		Rect m = rect(x0, r.y + y0, x1 - x0, y1 - y0);
		uint8_t b[10];
		u16(b, m.x); u16(b + 2, m.y); u16(b + 4, m.w); u16(b + 6, m.h); u16(b + 8, dy);
		msg('M', b, 10);
		for (int i = 0; i < m.h; i++) {
			int y = dy > 0 ? m.y + i : m.y + m.h - 1 - i;
			memcpy(seen + (size_t)y * tw + m.x / TL, seen + (size_t)(y + dy) * tw + m.x / TL, (size_t)((m.w + TL - 1) / TL) * sizeof *seen);
		}
		if (nlossy) { // les morceaux encore approches ont bouge avec le reste
			bool any = false;
			Rect z = unite(m, rect(m.x, m.y + dy, m.w, m.h));
			int a = z.x / TL, c = (z.x + z.w - 1) / TL, d = z.y / TL, e = (z.y + z.h - 1) / TL;
			for (int y = d; y <= e; y++) for (int x = a; x <= c; x++) any |= tiles[y * tw + x].lossy;
			if (any) for (int y = d; y <= e; y++) for (int x = a; x <= c; x++) { lossy(&tiles[y * tw + x], true); tiles[y * tw + x].at = now(); }
		}
		return;
	}
}
static void emit(int x0, int y0, int x1, int y1, int kind) { // regroupe les carres voisins de meme nature
	for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
		if (tiles[y * tw + x].kind != kind) continue;
		int w = 1, h = 1;
		while (x + w <= x1 && tiles[y * tw + x + w].kind == kind) w++;
		for (bool ok = true; y + h <= y1; h++) {
			for (int i = 0; i < w && ok; i++) ok = tiles[(y + h) * tw + x + i].kind == kind;
			if (!ok) break;
		}
		for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
			struct Tile *t = &tiles[(y + j) * tw + x + i];
			t->kind = 0; lossy(t, kind == 2); t->at = sent_at;
		}
		Rect r = tile_rect(x, y, w, h);
		// l'aide n'est lancee qu'a la premiere grande zone photo, sans attendre ; la puce aime les grands morceaux
		int step = (kind == 2 && r.w * r.h >= gpu_min() && gpu_ready(W, H) ? 6 : 3) * TL;
		for (int k = 0; k < r.h; k += step) { // par bandes : le son passe entre deux messages
			Rect b = rect(r.x, r.y + k, r.w, imin(step, r.h - k));
			if (kind != 2) send_exact(b);
			else if (!by_gpu(b)) for (int i = 0; i < b.h; i += 3 * TL) add_band(rect(b.x, b.y + i, b.w, imin(3 * TL, b.h - i)));
		}
	}
}
static void send_diff(Rect r) {
	int x0 = r.x / TL, y0 = r.y / TL, x1 = (r.x + r.w - 1) / TL, y1 = (r.y + r.h - 1) / TL, photos = 0, film = 0;
	for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) film += tiles[y * tw + x].lossy && sent_at - tiles[y * tw + x].at < 0.1;
	if (film * 3 < (x1 - x0 + 1) * (y1 - y0 + 1)) scroll(r); // une video en cours n'est pas un defilement
	for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
		struct Tile *t = &tiles[y * tw + x];
		Rect c = tile_rect(x, y, 1, 1);
		t->kind = 0;
		if (!tile_note(x, c)) continue;
		t->kind = photo(c, t->lossy ? 12 : 35) ? 2 : 1;
		photos += t->kind == 2;
	}
	if (photos && photos < 6) for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) if (tiles[y * tw + x].kind == 2) tiles[y * tw + x].kind = 1;
	emit(x0, y0, x1, y1, 2);
	send_photos();
	emit(x0, y0, x1, y1, 1);
}
static void refine(void) { // ce qui ne bouge plus devient exact, sans bloquer le reste
	int left = 48;
	if (!nlossy) return;
	for (int i = 0; i < tw * th && left; i++) if (tiles[i].lossy && sent_at - tiles[i].at > 0.3) { tiles[i].kind = 1; left--; }
	if (left < 48) for (int y = 0; y < th; y++) emit(0, y, tw - 1, y, 1);
}
void distant_damage(const Rect *d, int n) {
	if (cli < 0) return;
	for (int i = 0; i < n; i++) {
		Rect r = d[i];
		for (int k = 0; k < ntodo; k++) if (!empty(intersect(todo[k], r))) { r = unite(todo[k], r); todo[k] = todo[--ntodo]; k = -1; }
		if (ntodo == 12) { for (int k = 0; k < ntodo; k++) r = unite(r, todo[k]); ntodo = 0; }
		todo[ntodo++] = r;
	}
}
static void drop(void) {
	pthread_mutex_lock(&tx);
	if (cli >= 0) close(cli);
	cli = -1; snd_len = snd_off = msg_end = 0;
	pthread_mutex_unlock(&tx);
	sound_remote(false);
	gpu_stop();
	for (int i = 0; i < 256; i++) if (keys[i]) { keys[i] = false; plat_key_code(i, false); } // rien ne reste enfonce
	for (int i = 0; i < 3; i++) if (btn[i]) { btn[i] = false; wm_button(i, false); }
	free(out); out = NULL; out_cap = out_len = out_off = in_len = 0;
	free(seen); free(tiles); seen = NULL; tiles = NULL; nlossy = 0;
	for (int i = 0; i < cband; i++) free(band[i].b);
	free(band); band = NULL; cband = nband = 0;
	for (int i = 0; i <= HELPERS; i++) if (tjs[i]) { tjDestroy(tjs[i]); tjs[i] = NULL; }
	hello = false;
}
static bool sound_flush(void) { // sous tx, entre deux messages d'image ; faux : le socket est plein
	while (snd_off < snd_len) {
		ssize_t n = send(cli, snd + snd_off, snd_len - snd_off, MSG_NOSIGNAL);
		if (n < 0) return false;
		snd_off += n;
	}
	snd_len = snd_off = 0;
	return true;
}
void distant_sound(const int16_t *s, int frames) { // fil du son : part tout de suite si le socket est libre
	size_t n = (size_t)frames * 4;
	pthread_mutex_lock(&tx);
	if (cli >= 0 && snd_len + n + 5 <= sizeof snd) {
		uint8_t *o = snd + snd_len;
		o[0] = 'A'; u32(o + 1, n);
		memcpy(o + 5, s, n);
		snd_len += n + 5;
	}
	if (cli >= 0 && out_off == msg_end) sound_flush();
	pthread_mutex_unlock(&tx);
}
static void pump(void) {
	bool lost = false;
	pthread_mutex_lock(&tx);
	for (;;) {
		bool fresh = out_off == msg_end; // entre deux messages
		if (fresh) {
			if (!sound_flush()) { lost = errno != EAGAIN && errno != EINTR; break; }
			if (out_off >= out_len) break;
			msg_end = out_off + 5 + g32(out + out_off + 1);
		}
		ssize_t n = send(cli, out + out_off, msg_end - out_off, MSG_NOSIGNAL);
		if (n < 0) {
			lost = errno != EAGAIN && errno != EINTR;
			if (fresh) msg_end = out_off; // rien n'est parti : le son peut encore passer devant
			break;
		}
		out_off += n;
	}
	if (out_off == out_len) out_len = out_off = msg_end = 0;
	pthread_mutex_unlock(&tx);
	if (lost) drop();
	else if (!out_len && out_cap > 1 << 18) { free(out); out = NULL; out_cap = 0; }
}
static bool can_send(void) { return cli >= 0 && hello && !out_len && inflight < 2; }
// Sans ecran branche, c'est le PC qui donne le rythme : 120 images par seconde au plus, jamais plus que ce qu'il affiche.
bool distant_ready(void) { return can_send() && now() - sent_at >= 0.008; }
int distant_timeout(void) { // en ms, -1 : rien a attendre
	if (!can_send()) return -1;
	if (wm_dirty() || ntodo) return imax(1, 9 - (now() - sent_at) * 1000);
	return nlossy ? 60 : -1;
}
// Apres chaque tour de boucle : l'image envoyee est toujours la plus recente.
void distant_flush(void) {
	if (cli < 0 || !hello) return;
	if (out_len || snd_len) { pump(); if (cli < 0 || out_len) return; }
	if (want_w && (W != want_w || H != want_h) && !plat_screen()) { plat_virtual(want_w, want_h); return; }
	if (sent_w != W || sent_h != H) {
		uint8_t b[4];
		tw = (W + TL - 1) / TL; th = (H + TL - 1) / TL; nlossy = 0;
		free(seen); free(tiles);
		seen = calloc((size_t)tw * H, sizeof *seen); tiles = calloc(tw * th, sizeof *tiles);
		if (!seen || !tiles || !codec_init()) { drop(); return; }
		u16(b, W); u16(b + 2, H); msg('S', b, 4);
		sent_w = W; sent_h = H; ntodo = 1; todo[0] = rect(0, 0, W, H);
	}
	if (sent_cur != cursor_kind) { sent_cur = cursor_kind; msg('C', (uint8_t[]){sent_cur}, 1); }
	if (sent_clip != clip_serial) { sent_clip = clip_serial; size_t n = strlen(clip_get()); if (n && n < MAX_IN) msg('T', clip_get(), n); }
	if (inflight < 2 && now() - sent_at >= 0.008) {
		size_t n0 = out_len;
		if (ntodo || nlossy) sent_at = now();
		for (int i = 0; i < ntodo; i++) { Rect r = intersect(todo[i], rect(0, 0, W, H)); if (!empty(r)) send_diff(r); }
		ntodo = 0;
		refine();
		if (out_len > n0) { inflight++; msg('F', "", 0); }
	}
	if (out_len) pump();
}
static bool handle(int type, const uint8_t *d, uint32_t n) { // vrai si quelqu'un agit
	if (type == 'm' && n == 4) wm_motion(g16(d), g16(d + 2));
	else if (type == 'b' && n == 2 && d[0] < 3) { btn[d[0]] = d[1]; wm_button(d[0], d[1]); }
	else if (type == 'w' && n == 1) wm_wheel((int8_t)d[0]);
	else if (type == 'f' && n == 2) wm_wheel_fine((int16_t)g16(d));
	else if (type == 's' && n == 4) {
		int w = g16(d), h = g16(d + 2);
		want_w = w ? iclamp(w, 1024, 3840) : 0; want_h = iclamp(h, 600, 2400);
		hello = true;
		return false;
	}
	else if (type == 'p' && n == 1) { sound_remote(d[0]); return false; }
	else if (type == 'k' && n == 2) {
		if (!d[1] && !keys[d[0]]) return false;
		if (d[1] && keys[d[0]]) return true; // la repetition est faite ici
		keys[d[0]] = d[1]; plat_key_code(d[0], d[1]);
	} else if (type == 't') { clip_set((const char *)d, n); sent_clip = clip_serial; return false; }
	else { if (type == 'a') inflight = imax(0, inflight - 1); return false; }
	return true;
}
void distant_init(void) {
	struct sockaddr_un a = {.sun_family = AF_UNIX};
	snprintf(a.sun_path, sizeof a.sun_path, "%s", path());
	unlink(a.sun_path);
	lst = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	mode_t m = umask(0177);
	if (bind(lst, (void *)&a, sizeof a) || listen(lst, 2)) { perror("ecran distant"); close(lst); lst = -1; }
	umask(m);
}
int distant_poll_fds(struct pollfd *p) {
	int n = 0;
	if (lst >= 0) p[n++] = (struct pollfd){lst, POLLIN, 0};
	if (cli >= 0) p[n++] = (struct pollfd){cli, POLLIN | (out_len || (snd_len && hello) ? POLLOUT : 0), 0};
	return n;
}
bool distant_handle(void) {
	bool acted = false;
	int c = lst >= 0 ? accept4(lst, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK) : -1;
	if (c >= 0) { // le dernier arrive prend la main
		drop();
		cli = c; inflight = ntodo = 0; sent_w = sent_h = 0; sent_cur = -1; sent_clip = clip_serial;
		acted = true;
	}
	for (int k = 0; k < 16 && cli >= 0; k++) { // borne : un PC qui inonde le lien ne fige pas le bureau, la suite attend le tour suivant
		ssize_t n = recv(cli, in + in_len, MAX_IN + 5 - in_len, 0);
		if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) { drop(); break; }
		if (n < 0) break;
		in_len += n;
		size_t o = 0;
		while (in_len - o >= 5) {
			uint32_t l = g32(in + o + 1);
			if (l > MAX_IN) { drop(); return acted; }
			if (in_len - o < l + 5) break;
			acted |= handle(in[o], in + o + 5, l);
			if (cli < 0) return acted;
			o += l + 5;
		}
		memmove(in, in + o, in_len -= o);
	}
	return acted;
}

// Lance par ssh. "--pont" : relie l'entree et la sortie de sshd au socket du bureau (essais).
// "--direct" : ouvre un port pour ce seul PC, une seule fois, et donne par ssh l'adresse et deux cles neuves.
static int relay(int in0, int out0, int s) {
	static char b[1 << 17];
	struct pollfd p[2] = {{in0, POLLIN, 0}, {s, POLLIN, 0}};
	while (poll(p, 2, -1) >= 0)
		for (int i = 0; i < 2; i++) if (p[i].revents) {
			ssize_t n = read(p[i].fd, b, sizeof b);
			if (n <= 0) return 0;
			for (ssize_t o = 0, w; o < n; o += w) if ((w = write(i ? out0 : s, b + o, n - o)) <= 0) return 0;
		}
	return 1;
}
static bool chiffre(int fd, int way, const uint8_t *k) { // k : cle 16, vecteur 12
	struct tls12_crypto_info_aes_gcm_128 c = {.info = {TLS_1_3_VERSION, TLS_CIPHER_AES_GCM_128}};
	memcpy(c.key, k, 16); memcpy(c.salt, k + 16, 4); memcpy(c.iv, k + 20, 8);
	return !setsockopt(fd, 282 /* SOL_TLS */, way, &c, sizeof c);
}
static int direct(void) {
	char pc[64], me[64], hex[113];
	uint8_t k[56];
	struct in_addr from;
	struct sockaddr_in a = {.sin_family = AF_INET}, q;
	socklen_t l = sizeof a;
	const char *c = getenv("SSH_CONNECTION");
	if (!c || sscanf(c, "%63s %*d %63s", pc, me) != 2 || inet_pton(AF_INET, pc, &from) != 1 || inet_pton(AF_INET, me, &a.sin_addr) != 1) { fprintf(stderr, "bureau: a lancer par ssh\n"); return -1; }
	int t = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0), one = 1;
	if (t < 0 || bind(t, (void *)&a, sizeof a) || listen(t, 2) || getsockname(t, (void *)&a, &l) || getrandom(k, sizeof k, 0) != sizeof k) { perror("bureau: port"); return -1; }
	for (int i = 0; i < 56; i++) sprintf(hex + 2 * i, "%02x", k[i]);
	printf("BERET2 %s %d %s\n", me, ntohs(a.sin_port), hex);
	fflush(stdout);
	for (double end = now() + 8; now() < end;) {
		struct pollfd p = {t, POLLIN, 0};
		if (poll(&p, 1, imax(1, (end - now()) * 1000)) <= 0) break;
		l = sizeof q;
		int s = accept4(t, (void *)&q, &l, SOCK_CLOEXEC);
		if (s < 0) continue;
		if (q.sin_addr.s_addr != from.s_addr) { close(s); continue; }
		close(t);
		setsockopt(s, IPPROTO_TCP, TCP_CONGESTION, "reno", 4); // cable ou reseau local : pas de lissage des envois
		setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
		if (setsockopt(s, IPPROTO_TCP, TCP_ULP, "tls", 4) || !chiffre(s, TLS_TX, k) || !chiffre(s, TLS_RX, k + 28)) { perror("bureau: chiffrement"); return -1; }
		return s;
	}
	fprintf(stderr, "bureau: le PC n'a pas ouvert la connexion directe\n");
	return -1;
}
int distant_bridge(bool tcp) {
	struct sockaddr_un a = {.sun_family = AF_UNIX};
	snprintf(a.sun_path, sizeof a.sun_path, "%s", path());
	int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0), t = tcp ? direct() : 0;
	if (t < 0) return 1;
	// Affichage coupe (beretos-affichage off) : quelqu'un veut le voir, on le rallume et on attend le bureau.
	bool woke = !unlink("/run/beretos/affichage-coupe");
	for (int i = 0; connect(s, (void *)&a, sizeof a); i++) {
		if (!woke || i == 100) { perror("bureau"); return 1; }
		usleep(100000);
	}
	return relay(t, tcp ? t : 1, s);
}
