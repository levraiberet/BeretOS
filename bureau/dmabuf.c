// Images calculees par la puce graphique (linux-dmabuf) : l'application dessine sur le GPU, le bureau lit le resultat
// dans la memoire qu'ils partagent (meme cache L3 sur les puces Intel), sans pilote graphique dans le bureau.
// Seule la disposition lineaire est proposee : elle se lit comme une image ordinaire.
#include "wm_int.h"
#include "dmabuf.h"
#include "linux-dmabuf.h"
#include <drm_fourcc.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <linux/magic.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <xf86drm.h>

typedef struct { int fd; uint32_t off, stride, fmt; int w, h; size_t size; uint8_t *map; } Dma;
typedef struct { Dma d; int planes; bool used; } Params;
static const uint32_t formats[] = {DRM_FORMAT_ARGB8888, DRM_FORMAT_XRGB8888};
#define NFMT 2
static dev_t gpu;
static int table_fd = -1;

static void destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static const struct wl_buffer_interface buffer_impl = {destroy};
static void dma_free(Dma *d) { if (d->map) munmap(d->map, d->size); if (d->fd >= 0) close(d->fd); free(d); }
static void buffer_gone(struct wl_resource *r) { dma_free(wl_resource_get_user_data(r)); }

bool dma_begin(struct wl_resource *b, Img *o) {
	if (!wl_resource_instance_of(b, &wl_buffer_interface, &buffer_impl)) return false;
	Dma *d = wl_resource_get_user_data(b);
	struct dma_buf_sync s = {DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ}; // attend la fin du dessin par le GPU
	drmIoctl(d->fd, DMA_BUF_IOCTL_SYNC, &s);
	*o = (Img){d->map + d->off, d->w, d->h, (int)d->stride, d->fmt == DRM_FORMAT_ARGB8888};
	return true;
}
void dma_end(struct wl_resource *b) {
	Dma *d = wl_resource_get_user_data(b);
	drmIoctl(d->fd, DMA_BUF_IOCTL_SYNC, &(struct dma_buf_sync){DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ});
}

// --- creation d'une image a partir d'un descripteur de l'application : tout est verifie avant usage
static void params_gone(struct wl_resource *r) { Params *p = wl_resource_get_user_data(r); if (p->d.fd >= 0) close(p->d.fd); free(p); }
static void p_add(struct wl_client *c, struct wl_resource *r, int fd, uint32_t plane, uint32_t off, uint32_t stride, uint32_t hi, uint32_t lo) {
	(void)c;
	Params *p = wl_resource_get_user_data(r);
	uint64_t mod = (uint64_t)hi << 32 | lo;
	if (p->used || plane || p->d.fd >= 0 || (mod != DRM_FORMAT_MOD_LINEAR && mod != DRM_FORMAT_MOD_INVALID)) {
		close(fd);
		wl_resource_post_error(r, p->used ? ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED : ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_FORMAT, "une seule image lineaire");
		return;
	}
	p->d.fd = fd; p->d.off = off; p->d.stride = stride;
}
static Dma *finish(struct wl_resource *r, int w, int h, uint32_t fmt, uint32_t flags) {
	Params *p = wl_resource_get_user_data(r);
	bool ok = false;
	if (p->used) { wl_resource_post_error(r, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED, "deja utilise"); return NULL; }
	p->used = true;
	for (int i = 0; i < NFMT; i++) ok |= formats[i] == fmt;
	off_t size = p->d.fd < 0 ? -1 : lseek(p->d.fd, 0, SEEK_END);
	if (!ok || flags || w < 1 || h < 1 || w > 16384 || h > 16384 || p->d.stride < (uint32_t)w * 4 || size < 0 ||
	    (uint64_t)p->d.off + (uint64_t)p->d.stride * (h - 1) + (uint64_t)w * 4 > (uint64_t)size) return NULL;
	struct statfs fs; // un fichier ordinaire pourrait etre raccourci apres coup (SIGBUS), un vrai dmabuf non
	if (fstatfs(p->d.fd, &fs) || fs.f_type != DMA_BUF_MAGIC) return NULL;
	Dma *d = malloc(sizeof *d);
	if (!d) return NULL;
	*d = p->d;
	d->w = w; d->h = h; d->fmt = fmt; d->size = size;
	d->map = mmap(NULL, size, PROT_READ, MAP_SHARED, d->fd, 0);
	p->d.fd = -1;
	if (d->map == MAP_FAILED) { d->map = NULL; dma_free(d); return NULL; }
	return d;
}
static struct wl_resource *buffer(struct wl_client *c, uint32_t id, Dma *d) {
	struct wl_resource *b = wl_resource_create(c, &wl_buffer_interface, 1, id);
	if (!b) { dma_free(d); wl_client_post_no_memory(c); return NULL; }
	wl_resource_set_implementation(b, &buffer_impl, d, buffer_gone);
	return b;
}
static void p_create(struct wl_client *c, struct wl_resource *r, int w, int h, uint32_t fmt, uint32_t flags) {
	Dma *d = finish(r, w, h, fmt, flags);
	struct wl_resource *b = d ? buffer(c, 0, d) : NULL;
	if (b) zwp_linux_buffer_params_v1_send_created(r, b); else zwp_linux_buffer_params_v1_send_failed(r);
}
static void p_immed(struct wl_client *c, struct wl_resource *r, uint32_t id, int w, int h, uint32_t fmt, uint32_t flags) {
	Dma *d = finish(r, w, h, fmt, flags);
	if (d) buffer(c, id, d); else wl_resource_post_error(r, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_WL_BUFFER, "image refusee");
}
static const struct zwp_linux_buffer_params_v1_interface params_impl = {.destroy = destroy, .add = p_add, .create = p_create, .create_immed = p_immed};
static void d_params(struct wl_client *c, struct wl_resource *r, uint32_t id) {
	struct wl_resource *n = wl_resource_create(c, &zwp_linux_buffer_params_v1_interface, wl_resource_get_version(r), id);
	Params *p = calloc(1, sizeof *p);
	if (!n || !p) { free(p); wl_client_post_no_memory(c); return; }
	p->d.fd = -1;
	wl_resource_set_implementation(n, &params_impl, p, params_gone);
}

// --- ce que le bureau accepte : quelle puce, quels formats
static const struct zwp_linux_dmabuf_feedback_v1_interface feedback_impl = {destroy};
static void feedback(struct wl_client *c, struct wl_resource *r, uint32_t id) {
	struct wl_resource *f = wl_resource_create(c, &zwp_linux_dmabuf_feedback_v1_interface, wl_resource_get_version(r), id);
	if (!f) { wl_client_post_no_memory(c); return; }
	wl_resource_set_implementation(f, &feedback_impl, NULL, NULL);
	uint16_t idx[NFMT] = {0, 1};
	struct wl_array dev = {sizeof gpu, sizeof gpu, &gpu}, ix = {sizeof idx, sizeof idx, idx};
	zwp_linux_dmabuf_feedback_v1_send_format_table(f, table_fd, NFMT * 16);
	zwp_linux_dmabuf_feedback_v1_send_main_device(f, &dev);
	zwp_linux_dmabuf_feedback_v1_send_tranche_target_device(f, &dev);
	zwp_linux_dmabuf_feedback_v1_send_tranche_flags(f, 0);
	zwp_linux_dmabuf_feedback_v1_send_tranche_formats(f, &ix);
	zwp_linux_dmabuf_feedback_v1_send_tranche_done(f);
	zwp_linux_dmabuf_feedback_v1_send_done(f);
}
static void d_surface(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *s) { (void)s; feedback(c, r, id); }
static const struct zwp_linux_dmabuf_v1_interface dmabuf_impl = {destroy, d_params, feedback, d_surface};
static void bind_dmabuf(struct wl_client *c, void *data, uint32_t v, uint32_t id) {
	(void)data;
	struct wl_resource *r = wl_resource_create(c, &zwp_linux_dmabuf_v1_interface, v, id);
	if (!r) { wl_client_post_no_memory(c); return; }
	wl_resource_set_implementation(r, &dmabuf_impl, NULL, NULL);
	for (int i = 0; v < 4 && i < NFMT; i++) {
		if (v == 3) zwp_linux_dmabuf_v1_send_modifier(r, formats[i], 0, 0);
		else zwp_linux_dmabuf_v1_send_format(r, formats[i]);
	}
}
void dma_init(struct wl_display *dpy) {
	struct stat st;
	int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC); // absent : tout passe par la memoire ordinaire
	if (fd < 0) return;
	drmVersion *v = drmGetVersion(fd);
	bool intel = v && !strcmp(v->name, "i915"); // lecture rapide par le processeur : verifiee seulement la
	drmFreeVersion(v);
	if (!intel || fstat(fd, &st)) { close(fd); return; }
	fchmod(fd, 0666); // noeud de calcul seulement : aucun acces a l'ecran
	close(fd);
	gpu = st.st_rdev;
	struct { uint32_t fmt, pad; uint64_t mod; } t[NFMT];
	for (int i = 0; i < NFMT; i++) { t[i].fmt = formats[i]; t[i].pad = 0; t[i].mod = DRM_FORMAT_MOD_LINEAR; }
	table_fd = memfd_create("formats", MFD_CLOEXEC | MFD_ALLOW_SEALING);
	if (table_fd < 0 || write(table_fd, t, sizeof t) != sizeof t) return;
	fcntl(table_fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL);
	wl_global_create(dpy, &zwp_linux_dmabuf_v1_interface, 4, NULL, bind_dmabuf);
}
