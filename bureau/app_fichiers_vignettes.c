// Miniatures : decodees a la demande par un processus a part, gardees dans une memoire bornee
// (deux reserves de 5,6 et 7 Mo, prises seulement si l'on s'en sert).
#include "app_fichiers.h"

enum { S_FREE, S_WANT, S_DOING, S_OK, S_BAD };
typedef struct { volatile int state; short w, h; uint32_t px[]; } Slot;
typedef struct { const int side, n; char *mem; struct { char *path; time_t mtime; off_t size; unsigned used; } key[160]; } Pool;
static Pool pools[2] = {{.side = THUMB, .n = 160}, {.side = THUMB_BIG, .n = 48}};
static unsigned clk;
static bool running;
static size_t slot_bytes(const Pool *p) { return sizeof(Slot) + (size_t)p->side * p->side * 4; }
static Slot *slot_at(const Pool *p, int i) { return (Slot *)(p->mem + (size_t)i * slot_bytes(p)); }

static void one(Pool *p, int i) { // dans le processus copie
	Slot *s = slot_at(p, i);
	int ow, oh, o;
	if (!image_info(p->key[i].path, &ow, &oh, &o) || (int64_t)ow * oh > 50 * 1000 * 1000 || p->key[i].size > 64 << 20) { s->state = S_BAD; return; }
	float k = fminf(1, (float)p->side / imax(ow, oh));
	int w = imax(1, ow * k), h = imax(1, oh * k);
	uint32_t *t = malloc((size_t)w * h * 4);
	if (!t || !image_decode(p->key[i].path, t, w, h)) { free(t); s->state = S_BAD; return; }
	int dw = o & 1 ? h : w, dh = o & 1 ? w : h; // orientation EXIF
	for (int y = 0; y < dh; y++)
		for (int x = 0; x < dw; x++) {
			int sx = o == 0 ? x : o == 1 ? y : o == 2 ? w - 1 - x : w - 1 - y, sy = o == 0 ? y : o == 1 ? h - 1 - x : o == 2 ? h - 1 - y : x;
			uint32_t c_ = t[sy * w + sx], a = c_ >> 24, q = a << 24;
			for (int c = 0; c < 24; c += 8) q |= (c_ >> c & 255) * a / 255 << c;
			s->px[y * dw + x] = q;
		}
	free(t);
	s->w = dw; s->h = dh;
	s->state = S_OK;
}
static void work(void) {
	for (int k = 0; k < 2; k++) for (int i = 0; pools[k].mem && i < pools[k].n; i++) {
		Slot *s = slot_at(&pools[k], i);
		if (s->state == S_WANT) { alarm(8); s->state = S_DOING; one(&pools[k], i); }
	}
}
static void done(char *out, int status, int arg) {
	(void)out; (void)status; (void)arg;
	running = false;
	for (int k = 0; k < 2; k++) for (int i = 0; pools[k].mem && i < pools[k].n; i++) if (slot_at(&pools[k], i)->state == S_DOING) slot_at(&pools[k], i)->state = S_BAD; // le decodeur est mort dessus
	wm_damage_app(&app_fichiers);
	wm_damage_app(&app_visionneuse);
}
void thumb_flush(void) {
	if (running) return;
	for (int k = 0; k < 2; k++) for (int i = 0; pools[k].mem && i < pools[k].n; i++)
		if (slot_at(&pools[k], i)->state == S_WANT) { running = true; job_call(work, done, 0); return; }
}
static const uint32_t *get(Pool *p, const char *path, time_t mtime, off_t size, int *w, int *h) {
	if (!p->mem) {
		void *m = mmap(NULL, slot_bytes(p) * p->n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
		if (m == MAP_FAILED) return NULL;
		p->mem = m;
	}
	int old = -1;
	for (int i = 0; i < p->n; i++) {
		Slot *s = slot_at(p, i);
		if (p->key[i].path && p->key[i].mtime == mtime && p->key[i].size == size && !strcmp(p->key[i].path, path)) {
			p->key[i].used = ++clk;
			if (s->state != S_OK) return NULL;
			*w = s->w; *h = s->h;
			return s->px;
		}
		if ((!running || s->state >= S_OK || s->state == S_FREE) && (old < 0 || p->key[i].used < p->key[old].used)) old = i;
	}
	if (old < 0 || running) return NULL; // le decodeur a sa propre copie des noms : on attend qu'il finisse
	free(p->key[old].path);
	p->key[old].path = strdup(path);
	p->key[old].mtime = mtime; p->key[old].size = size; p->key[old].used = ++clk;
	slot_at(p, old)->state = p->key[old].path ? S_WANT : S_FREE;
	return NULL;
}
const uint32_t *thumb_get(const char *path, time_t mtime, off_t size, int *w, int *h) { return get(&pools[0], path, mtime, size, w, h); }
const uint32_t *thumb_get_big(const char *path, time_t mtime, off_t size, int *w, int *h) { return get(&pools[1], path, mtime, size, w, h); }
void thumb_free(void) {
	if (running) return;
	for (int k = 0; k < 2; k++) {
		Pool *p = &pools[k];
		for (int i = 0; i < p->n; i++) { free(p->key[i].path); p->key[i].path = NULL; p->key[i].used = 0; }
		if (p->mem) munmap(p->mem, slot_bytes(p) * p->n);
		p->mem = NULL;
	}
}
