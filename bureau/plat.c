// Ecran (KMS, tampons simples, curseur materiel), clavier et souris (evdev), branchement a chaud.
#include "wm_int.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <linux/netlink.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <xkbcommon/xkbcommon.h>

int W = 1920, H = 1080;
uint32_t *screen_px;
static bool headless, active, flipping, powered = true;
static int drm = -1, uevent = -1, tty = -1;
static uint32_t crtc, conn, dpms_prop;
static struct { uint32_t fb, handle, pitch; uint64_t size; uint8_t *map; Rect late; } buf[2];
static int back;
static struct { uint32_t handle; int hx, hy; } cur[CUR_COUNT + 1]; // la derniere : dessinee par une application
static uint32_t *own_px, own_pitch;
static int cur_kind = -1;
int cursor_kind; // forme voulue, meme sans ecran branche

// --- ecran -------------------------------------------------------------------
static void drop_buffers(void) {
	for (int i = 0; i < 2; i++) {
		if (buf[i].map) munmap(buf[i].map, buf[i].size);
		if (buf[i].fb) drmModeRmFB(drm, buf[i].fb);
		if (buf[i].handle) drmIoctl(drm, DRM_IOCTL_MODE_DESTROY_DUMB, &(struct drm_mode_destroy_dumb){buf[i].handle});
		memset(&buf[i], 0, sizeof buf[i]);
	}
}
static bool dumb(int w, int h, uint32_t *handle, uint32_t *pitch, uint64_t *size, uint8_t **map) {
	struct drm_mode_create_dumb c = {.width = w, .height = h, .bpp = 32};
	if (drmIoctl(drm, DRM_IOCTL_MODE_CREATE_DUMB, &c)) return false;
	struct drm_mode_map_dumb m = {.handle = c.handle};
	if (drmIoctl(drm, DRM_IOCTL_MODE_MAP_DUMB, &m)) return false;
	*handle = c.handle; *pitch = c.pitch; *size = c.size;
	*map = mmap(NULL, c.size, PROT_READ | PROT_WRITE, MAP_SHARED, drm, m.offset);
	return *map != MAP_FAILED;
}

static float seg(float x, float y, const float *s) {
	float dx = s[2] - s[0], dy = s[3] - s[1], t = ((x - s[0]) * dx + (y - s[1]) * dy) / (dx * dx + dy * dy);
	t = t < 0 ? 0 : t > 1 ? 1 : t;
	return hypotf(x - s[0] - t * dx, y - s[1] - t * dy);
}
static void make_cursors(void) {
	static const float arrow[7][2] = {{3, 2}, {3, 19}, {7.2, 15.4}, {10, 21.6}, {13, 20.2}, {10.3, 14.2}, {16, 14}};
	static const float axis[4][2] = {{1, 0}, {0, 1}, {0.707, 0.707}, {0.707, -0.707}};
	for (int k = 0; k < CUR_COUNT; k++) {
		uint32_t pitch; uint64_t size; uint8_t *map;
		if (!dumb(64, 64, &cur[k].handle, &pitch, &size, &map)) { cur[k].handle = 0; continue; }
		memset(map, 0, size);
		cur[k].hx = k == CUR_HAND ? 10 : k ? 12 : 3; cur[k].hy = k == CUR_HAND ? 4 : k ? 12 : 2;
		for (int y = 0; y < 26; y++) for (int x = 0; x < 26; x++) {
			float fx = x + 0.5f, fy = y + 0.5f, d = 99;
			if (k == CUR_ARROW) {
				bool in = false;
				for (int i = 0, j = 6; i < 7; j = i++) {
					const float *a = arrow[i], *b = arrow[j];
					if ((a[1] > fy) != (b[1] > fy) && fx < (b[0] - a[0]) * (fy - a[1]) / (b[1] - a[1]) + a[0]) in = !in;
					d = fminf(d, seg(fx, fy, (float[]){a[0], a[1], b[0], b[1]}));
				}
				if (in) d = -d;
			} else if (k >= CUR_TEXT) {
				static const struct { float w; float s[6][4]; } t[] = {
					[0] = {0.7, {{12, 5, 12, 19}, {9.5, 4, 14.5, 4}, {9.5, 20, 14.5, 20}}},
					[1] = {1.7, {{10, 5, 10, 14}, {13.4, 11, 13.4, 14}, {16.6, 12, 16.6, 15}, {10, 15, 15.5, 17}, {6.4, 13.5, 10.5, 19}, {11.5, 19.5, 15.5, 18}}},
					[2] = {1.1, {{8, 5, 16, 5}, {8, 19, 16, 19}, {8.5, 5, 15.5, 19}, {15.5, 5, 8.5, 19}}},
					[3] = {0.7, {{12, 3, 12, 21}, {3, 12, 21, 12}}},
					[4] = {1.0, {{12, 3, 12, 21}, {3, 12, 21, 12}, {12, 3, 9.5, 6}, {12, 3, 14.5, 6}, {12, 21, 9.5, 18}, {12, 21, 14.5, 18}}},
					[5] = {1.3, {{6.5, 6.5, 17.5, 17.5}}}};
				for (int e = 0; e < 6 && t[k - CUR_TEXT].s[e][0]; e++) d = fminf(d, seg(fx, fy, t[k - CUR_TEXT].s[e]) - t[k - CUR_TEXT].w);
				if (k == CUR_NO) d = fminf(d, fabsf(hypotf(fx - 12, fy - 12) - 8) - 1.3f);
			} else {
				float ax = axis[k - 1][0], ay = axis[k - 1][1];
				float s[5][4] = {{12 - 9 * ax, 12 - 9 * ay, 12 + 9 * ax, 12 + 9 * ay}};
				for (int e = 0; e < 4; e++) {
					float sg = e < 2 ? 1 : -1, sd = e & 1 ? 1 : -1, tx = 12 + sg * 9 * ax, ty = 12 + sg * 9 * ay;
					memcpy(s[e + 1], (float[]){tx, ty, tx - sg * 4 * ax - sd * 4 * ay, ty - sg * 4 * ay + sd * 4 * ax}, 16);
				}
				for (int e = 0; e < 5; e++) d = fminf(d, seg(fx, fy, s[e]));
				d -= 1;
			}
			float white = fminf(1, fmaxf(0, 0.5f - d)), all = fminf(1, fmaxf(0, 1.8f - d));
			uint32_t a = all * 255, c = white * 255;
			((uint32_t *)(map + y * pitch))[x] = a << 24 | c << 16 | c << 8 | c;
		}
		munmap(map, size);
	}
	uint64_t size; uint8_t *map;
	if (dumb(64, 64, &cur[CUR_COUNT].handle, &own_pitch, &size, &map)) own_px = (uint32_t *)map;
}

static bool pick_output(drmModeRes *res, drmModeModeInfo *mode) {
	conn = crtc = dpms_prop = 0;
	for (int i = 0; i < res->count_connectors && !conn; i++) {
		drmModeConnector *c = drmModeGetConnector(drm, res->connectors[i]);
		if (c && c->connection == DRM_MODE_CONNECTED && c->count_modes) {
			// Mode prefere, mais 1920x1200 au plus : lisible et leger meme sur un ecran 4K.
			int best = -1;
			for (int m = 0; m < c->count_modes; m++) {
				drmModeModeInfo *a = &c->modes[m], *b = best < 0 ? NULL : &c->modes[best];
				if (a->hdisplay > 1920 || a->vdisplay > 1200 || (a->flags & DRM_MODE_FLAG_INTERLACE)) continue;
				if (a->type & DRM_MODE_TYPE_PREFERRED) { best = m; break; }
				int da = abs((int)a->vrefresh - 60), db = b ? abs((int)b->vrefresh - 60) : 0;
				if (!b || a->hdisplay * a->vdisplay > b->hdisplay * b->vdisplay ||
				    (a->hdisplay == b->hdisplay && a->vdisplay == b->vdisplay && da < db)) best = m;
			}
			if (best < 0) best = 0;
			for (int e = 0; e < c->count_encoders && !crtc; e++) {
				drmModeEncoder *en = drmModeGetEncoder(drm, c->encoders[e]);
				for (int k = 0; en && k < res->count_crtcs && !crtc; k++)
					if (en->possible_crtcs & (1u << k)) crtc = res->crtcs[k];
				drmModeFreeEncoder(en);
			}
			if (crtc) { conn = c->connector_id; *mode = c->modes[best]; }
			for (int p = 0; crtc && p < c->count_props; p++) {
				drmModePropertyRes *pr = drmModeGetProperty(drm, c->props[p]);
				if (pr && !strcmp(pr->name, "DPMS")) dpms_prop = pr->prop_id;
				drmModeFreeProperty(pr);
			}
		}
		drmModeFreeConnector(c);
	}
	return conn != 0;
}

bool plat_open_display(void) {
	if (headless) return true;
	drmModeRes *res = drmModeGetResources(drm);
	drmModeModeInfo mode;
	if (!res) return false;
	uint32_t old = conn;
	bool ok = pick_output(res, &mode);
	drmModeFreeResources(res);
	if (!ok) { active = false; return false; }
	if (active && old == conn && mode.hdisplay == W && mode.vdisplay == H) return true;
	active = flipping = false;
	drop_buffers();
	W = mode.hdisplay; H = mode.vdisplay;
	free(screen_px);
	screen_px = calloc(W * H, 4);
	if (!screen_px) return false;
	for (int i = 0; i < 2; i++) {
		if (!dumb(W, H, &buf[i].handle, &buf[i].pitch, &buf[i].size, &buf[i].map) ||
		    drmModeAddFB(drm, W, H, 24, 32, buf[i].pitch, buf[i].handle, &buf[i].fb)) { perror("tampon"); return false; }
		buf[i].late = rect(0, 0, W, H);
	}
	if (drmModeSetCrtc(drm, crtc, buf[0].fb, 0, 0, &conn, 1, &mode)) { perror("mode"); return false; }
	back = 1;
	active = powered = true;
	cur_kind = -1;
	plat_cursor(CUR_ARROW);
	fprintf(stderr, "ecran %dx%d @%d\n", W, H, mode.vrefresh);
	return true;
}

static void on_flip(int fd, unsigned s, unsigned a, unsigned b, void *d) { (void)fd; (void)s; (void)a; (void)b; (void)d; flipping = false; }
bool plat_ready(void) { return headless || (active && powered ? !flipping : distant_ready()); }
bool plat_screen(void) { return active; }
bool plat_live(void) { return headless || (active && powered) || distant_on(); } // quelqu'un peut voir
void plat_virtual(int w, int h) {
	uint32_t *p = calloc((size_t)w * h, 4);
	if (!p) return;
	free(screen_px);
	screen_px = p; W = w; H = h;
	wm_resized();
}

void plat_present(const Rect *d, int n) {
	if (headless) return;
	Rect all = {0};
	for (int i = 0; i < n; i++) all = unite(all, d[i]);
	buf[0].late = unite(buf[0].late, all);
	buf[1].late = unite(buf[1].late, all);
	if (!active || !powered) return; // seul l'ecran distant regarde
	Rect r = intersect(buf[back].late, rect(0, 0, W, H));
	for (int y = r.y; y < r.y + r.h; y++)
		memcpy(buf[back].map + y * buf[back].pitch + r.x * 4, screen_px + y * W + r.x, r.w * 4);
	buf[back].late = rect(0, 0, 0, 0);
	if (drmModePageFlip(drm, crtc, buf[back].fb, DRM_MODE_PAGE_FLIP_EVENT, NULL) == 0) flipping = true;
	else drmModeSetCrtc(drm, crtc, buf[back].fb, 0, 0, &conn, 1, NULL);
	back ^= 1;
}
void plat_cursor(int k) {
	cursor_kind = k;
	if (headless || !active || k == cur_kind) return;
	if (k < 0) drmModeSetCursor(drm, crtc, 0, 0, 0);
	else drmModeSetCursor2(drm, crtc, cur[k].handle, 64, 64, cur[k].hx, cur[k].hy);
	cur_kind = k;
}
void plat_cursor_image(const uint32_t *px, int w, int h, int hx, int hy) {
	extern int mouse_x, mouse_y;
	cursor_kind = CUR_ARROW; // a distance, le PC garde sa propre fleche
	if (headless || !active || !own_px) return;
	memset(own_px, 0, own_pitch * 64);
	for (int y = 0; y < imin(h, 64); y++) memcpy((uint8_t *)own_px + y * own_pitch, px + y * w, imin(w, 64) * 4);
	cur[CUR_COUNT].hx = hx; cur[CUR_COUNT].hy = hy;
	drmModeSetCursor2(drm, crtc, cur[CUR_COUNT].handle, 64, 64, hx, hy);
	cur_kind = CUR_COUNT;
	plat_cursor_move(mouse_x, mouse_y);
}
void plat_cursor_move(int x, int y) {
	if (!headless && active) drmModeMoveCursor(drm, crtc, x - cur[imax(cur_kind, 0)].hx, y - cur[imax(cur_kind, 0)].hy);
}
void plat_power(bool on) {
	if (on == powered) return;
	powered = on;
	if (!headless && active && dpms_prop)
		drmModeConnectorSetProperty(drm, conn, dpms_prop, on ? DRM_MODE_DPMS_ON : DRM_MODE_DPMS_OFF);
}

// --- entrees -----------------------------------------------------------------
#define DEVS 32
static struct { int fd, num; int ax, ay, aw, ah; } dev[DEVS];
static int ndev;
static struct xkb_state *xkb;
static struct xkb_keymap *keymap;
static int layout, dead, rep_code;
static double rep_at;

static void open_dev(int num) {
	for (int i = 0; i < ndev; i++) if (dev[i].num == num) return;
	char p[64];
	snprintf(p, sizeof p, "/dev/input/event%d", num);
	int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0 || ndev == DEVS) { if (fd >= 0) close(fd); return; }
	dev[ndev].fd = fd; dev[ndev].num = num;
	struct input_absinfo a;
	dev[ndev].aw = dev[ndev].ah = 0;
	if (!ioctl(fd, EVIOCGABS(ABS_X), &a)) { dev[ndev].ax = a.minimum; dev[ndev].aw = a.maximum - a.minimum; }
	if (!ioctl(fd, EVIOCGABS(ABS_Y), &a)) { dev[ndev].ay = a.minimum; dev[ndev].ah = a.maximum - a.minimum; }
	ndev++;
}
static void scan_devs(void) {
	DIR *d = opendir("/dev/input");
	struct dirent *e;
	int n;
	while (d && (e = readdir(d))) if (sscanf(e->d_name, "event%d", &n) == 1) open_dev(n);
	if (d) closedir(d);
}

static int mods(void) {
	int m = 0;
	static const struct { const char *n; int m; } t[] = {{XKB_MOD_NAME_SHIFT, M_SHIFT}, {XKB_MOD_NAME_CTRL, M_CTRL},
		{XKB_MOD_NAME_ALT, M_ALT}, {XKB_MOD_NAME_LOGO, M_SUPER}};
	for (int i = 0; i < 4; i++) if (xkb_state_mod_name_is_active(xkb, t[i].n, XKB_STATE_MODS_EFFECTIVE) > 0) m |= t[i].m;
	return m;
}
// Accents en deux frappes : ^ puis e, etc.
static uint32_t compose(uint32_t acc, uint32_t c) {
	static const struct { uint32_t dead; const char *from; uint32_t to[13]; } t[] = {
		{XKB_KEY_dead_circumflex, "aeiouAEIOU ", {0xe2, 0xea, 0xee, 0xf4, 0xfb, 0xc2, 0xca, 0xce, 0xd4, 0xdb, '^'}},
		{XKB_KEY_dead_diaeresis, "aeiouyAEIOU ", {0xe4, 0xeb, 0xef, 0xf6, 0xfc, 0xff, 0xc4, 0xcb, 0xcf, 0xd6, 0xdc, 0xa8}},
		{XKB_KEY_dead_grave, "aeiouAEIOU ", {0xe0, 0xe8, 0xec, 0xf2, 0xf9, 0xc0, 0xc8, 0xcc, 0xd2, 0xd9, '`'}},
		{XKB_KEY_dead_acute, "aeiouAEIOU ", {0xe1, 0xe9, 0xed, 0xf3, 0xfa, 0xc1, 0xc9, 0xcd, 0xd3, 0xda, '\''}},
		{XKB_KEY_dead_tilde, "anoANO ", {0xe3, 0xf1, 0xf5, 0xc3, 0xd1, 0xd5, '~'}}};
	for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
		const char *p = c && c < 128 && t[i].dead == acc ? strchr(t[i].from, (int)c) : NULL;
		if (p) return t[i].to[p - t[i].from];
	}
	return c;
}
static void send_key(int code) {
	Key k = {.code = code, .sym = xkb_state_key_get_one_sym(xkb, code + 8), .cp = xkb_state_key_get_utf32(xkb, code + 8), .mods = mods()};
	if (k.sym >= XKB_KEY_dead_grave && k.sym <= XKB_KEY_dead_greek && !way_focused()) { dead = k.sym; return; }
	if (dead && k.cp) { k.cp = compose(dead, k.cp); dead = 0; }
	wm_key(k, true);
}
void plat_key_code(int code, bool down) {
	if (!xkb) return;
	if (down) {
		send_key(code);
		if (xkb_keymap_key_repeats(keymap, code + 8)) { rep_code = code; rep_at = now() + 0.4; }
	} else if (code == rep_code) rep_code = 0;
	xkb_state_update_key(xkb, code + 8, down ? XKB_KEY_DOWN : XKB_KEY_UP);
	way_mods();
	if (!down) wm_key((Key){.code = code, .sym = xkb_state_key_get_one_sym(xkb, code + 8), .mods = mods()}, false);
}
void plat_mods(uint32_t *d, uint32_t *l, uint32_t *k, uint32_t *g) {
	if (!xkb) { *d = *l = *k = *g = 0; return; }
	*d = xkb_state_serialize_mods(xkb, XKB_STATE_MODS_DEPRESSED); *l = xkb_state_serialize_mods(xkb, XKB_STATE_MODS_LATCHED);
	*k = xkb_state_serialize_mods(xkb, XKB_STATE_MODS_LOCKED); *g = xkb_state_serialize_layout(xkb, XKB_STATE_LAYOUT_EFFECTIVE);
}
int plat_repeat_timeout(void) { return rep_code ? imax(0, (rep_at - now()) * 1000) : -1; }
void plat_repeat(void) {
	if (rep_code && now() >= rep_at) { rep_at = now() + 0.033; send_key(rep_code); }
}
void plat_layout(int i) {
	layout = i;
	// Verr. num actif des le depart ; la disposition est verrouillee, pas basculee.
	xkb_mod_index_t num = xkb ? xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_NUM) : XKB_MOD_INVALID;
	if (xkb) xkb_state_update_mask(xkb, 0, 0, num == XKB_MOD_INVALID ? 0 : 1u << num, 0, 0, layout);
	way_mods();
}
static void read_dev(int i) {
	struct input_event ev[64];
	static int dx, dy, wheel, ax = -1, ay = -1;
	ssize_t n;
	while ((n = read(dev[i].fd, ev, sizeof ev)) > 0)
		for (size_t k = 0; k < n / sizeof *ev; k++) {
			struct input_event *e = &ev[k];
			if (e->type == EV_REL && e->code == REL_X) dx += e->value;
			else if (e->type == EV_REL && e->code == REL_Y) dy += e->value;
			else if (e->type == EV_REL && e->code == REL_WHEEL) wheel += e->value;
			else if (e->type == EV_ABS && e->code == ABS_X && dev[i].aw > 0) ax = (int64_t)(e->value - dev[i].ax) * (W - 1) / dev[i].aw;
			else if (e->type == EV_ABS && e->code == ABS_Y && dev[i].ah > 0) ay = (int64_t)(e->value - dev[i].ay) * (H - 1) / dev[i].ah;
			else if (e->type == EV_KEY && e->code >= BTN_LEFT && e->code <= BTN_MIDDLE) wm_button(e->code - BTN_LEFT, e->value);
			else if (e->type == EV_KEY && e->code < BTN_MISC && e->value != 2) plat_key_code(e->code, e->value);
			else if (e->type == EV_SYN && e->code == SYN_REPORT) {
				extern int mouse_x, mouse_y;
				if (dx || dy) {
					float v = hypotf(dx, dy), g = v < 4 ? 1 : v < 20 ? 1 + (v - 4) / 16 : 2; // acceleration douce
					wm_motion(mouse_x + lroundf(dx * g), mouse_y + lroundf(dy * g));
				}
				if (ax >= 0 || ay >= 0) wm_motion(ax >= 0 ? ax : mouse_x, ay >= 0 ? ay : mouse_y);
				if (wheel) wm_wheel(wheel);
				dx = dy = wheel = 0; ax = ay = -1;
			}
		}
	if (n < 0 && errno == ENODEV) { close(dev[i].fd); dev[i].fd = -1; }
}

// --- boucle ------------------------------------------------------------------
bool plat_init(bool hl) {
	headless = hl;
	char *map = calloc(1, 1 << 20);
	const char *dir = getenv("BUREAU_DATA") ?: "/usr/share/beretos";
	char p[256];
	snprintf(p, sizeof p, "%s/clavier.xkb", dir);
	if (map && read_file(p, map, 1 << 20)) {
		struct xkb_context *c = xkb_context_new(XKB_CONTEXT_NO_DEFAULT_INCLUDES);
		keymap = xkb_keymap_new_from_string(c, map, XKB_KEYMAP_FORMAT_TEXT_V1, 0);
		if (keymap) xkb = xkb_state_new(keymap);
	}
	free(map);
	if (!xkb) fprintf(stderr, "clavier : %s illisible\n", p);
	if (!(screen_px = calloc(W * H, 4))) return false; // sert aussi sans ecran, pour l'acces a distance
	if (headless) return true;

	for (int i = 0; i < 100 && drm < 0; i++) { // i915 peut arriver apres nous
		for (int k = 0; k < 4 && drm < 0; k++) {
			snprintf(p, sizeof p, "/dev/dri/card%d", k);
			drm = open(p, O_RDWR | O_CLOEXEC);
			uint64_t cap = 0;
			if (drm >= 0 && (drmGetCap(drm, DRM_CAP_DUMB_BUFFER, &cap) || !cap)) { close(drm); drm = -1; }
		}
		if (drm < 0) usleep(100000);
	}
	if (drm < 0) { fprintf(stderr, "aucune carte graphique\n"); return false; }
	if (drmSetMaster(drm)) perror("drmSetMaster");
	tty = open("/dev/tty1", O_RDWR | O_CLOEXEC | O_NOCTTY);
	if (tty >= 0) { ioctl(tty, KDSETMODE, KD_GRAPHICS); ioctl(tty, KDSKBMODE, K_OFF); }
	make_cursors();
	uevent = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
	struct sockaddr_nl a = {.nl_family = AF_NETLINK, .nl_groups = 1};
	if (uevent >= 0 && bind(uevent, (void *)&a, sizeof a)) perror("uevent");
	scan_devs();
	return true;
}
void plat_text_mode(void) {
	if (tty < 0) tty = open("/dev/tty1", O_RDWR | O_CLOEXEC | O_NOCTTY);
	if (tty >= 0) { ioctl(tty, KDSKBMODE, K_UNICODE); ioctl(tty, KDSETMODE, KD_TEXT); }
}
void plat_close(void) {
	plat_text_mode();
	if (drm >= 0) drmDropMaster(drm);
}
int plat_poll_fds(struct pollfd *p, int max) {
	int n = 0;
	if (drm >= 0) p[n++] = (struct pollfd){drm, POLLIN, 0};
	if (uevent >= 0) p[n++] = (struct pollfd){uevent, POLLIN, 0};
	for (int i = 0; i < ndev && n < max; i++) p[n++] = (struct pollfd){dev[i].fd, POLLIN, 0};
	return n;
}
void plat_handle(void) {
	if (headless) return;
	struct pollfd p = {drm, POLLIN, 0};
	if (poll(&p, 1, 0) > 0) drmHandleEvent(drm, &(drmEventContext){.version = 2, .page_flip_handler = on_flip});
	char b[4096];
	bool display = false;
	ssize_t n;
	while (uevent >= 0 && (n = recv(uevent, b, sizeof b - 1, 0)) > 0) {
		b[n] = 0;
		for (char *s = b; s < b + n; s += strlen(s) + 1) {
			if (!strcmp(s, "SUBSYSTEM=drm")) display = true;
			if (!strcmp(s, "SUBSYSTEM=input")) scan_devs(); // devtmpfs a deja cree le fichier
		}
	}
	if (display) {
		bool was = active;
		int w = W, h = H;
		if (plat_open_display() && (!was || w != W || h != H)) wm_resized();
	}
	for (int i = 0; i < ndev; i++) read_dev(i);
	for (int i = 0; i < ndev; i++) if (dev[i].fd < 0) dev[i--] = dev[--ndev];
}
