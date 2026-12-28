// Couleurs (roles), fond d'ecran peint par le programme, icones.
#include "bureau.h"

// Gris seulement : la selection se lit a la clarte et a la graisse. Le rouge est reserve aux alertes.
static const Theme dark = {
	.bar = 0xff202020, .surface = 0xff222222, .panel = 0xff1c1c1c, .hover = 0xff343434, .line = 0xff353535,
	.raised = 0xff2e2e2e, .pick = 0xff474747, .track = 0xff181818, .field = 0xff1a1a1a, .edge = 0x20ffffff, .wall = 0xff050505,
	.text = 0xfff2f2f2, .dim = 0xffacacac, .accent = 0xffdcdcdc, .on_accent = 0xff141414, .soft = 0x20ffffff,
	.warn = 0xffff9a8d, .danger = 0xffff8577, .on_danger = 0xff2b0704, .shadow = 100,
};
static const Theme light = {
	.bar = 0xfff3f3f3, .surface = 0xfffbfbfb, .panel = 0xfff2f2f2, .hover = 0xffe9e9e9, .line = 0xffe0e0e0,
	.raised = 0xffffffff, .pick = 0xffffffff, .track = 0xffe7e7e7, .field = 0xffffffff, .edge = 0x22000000, .wall = 0xff404040,
	.text = 0xff1a1a1a, .dim = 0xff595959, .accent = 0xff333333, .on_accent = 0xffffffff, .soft = 0x16000000,
	.warn = 0xffa62b1f, .danger = 0xffb3261e, .on_danger = 0xffffffff, .shadow = 46,
};
Theme T;
bool theme_light;
void theme_set(bool l) { theme_light = l; T = l ? light : dark; }

// --- fond d'ecran : une grande corolle de voiles gris, peinte par le programme ------------------
typedef struct { float r, g, b; } Rgb;
static Rgb rgb(uint32_t c) { return (Rgb){c >> 16 & 255, c >> 8 & 255, c & 255}; }
static Rgb blend(Rgb a, Rgb b, float t) { return (Rgb){a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
static float smooth(float a, float b, float x) { float t = fminf(1, fmaxf(0, (x - a) / (b - a))); return t * t * (3 - 2 * t); }
typedef struct { float ang, len, wid, bend; } Petal; // du plus lointain au plus proche ; angle depuis la verticale
static const Petal petals[] = {
	{-1.62f, 0.80f, 0.17f, -0.30f}, {1.62f, 0.80f, 0.17f, 0.30f}, {-1.28f, 0.84f, 0.20f, -0.26f}, {1.28f, 0.84f, 0.20f, 0.26f},
	{-0.94f, 0.80f, 0.21f, -0.20f}, {0.94f, 0.80f, 0.21f, 0.20f}, {-0.62f, 0.74f, 0.20f, -0.14f}, {0.62f, 0.74f, 0.20f, 0.14f},
	{-0.31f, 0.68f, 0.18f, -0.07f}, {0.31f, 0.68f, 0.18f, 0.07f}, {0, 0.62f, 0.16f, 0}};
#define NPETAL ((int)(sizeof petals / sizeof *petals))
// Peint a demi-resolution : seule cette petite image reste en memoire, gfx_wall l'agrandit a l'affichage.
uint8_t *theme_paint(int w, int h) {
	int sw = w / 2 + 2, sh = h / 2 + 2;
	uint8_t *small = malloc((size_t)sw * sh * 3), *o = small; // bleu, vert, rouge
	Rgb edge = rgb(theme_light ? 0xb9bdc3 : 0x0b0c0e), core = rgb(theme_light ? 0xeceef0 : 0x2c3035);
	Rgb dark_ = rgb(theme_light ? 0x9298a0 : 0x14161a), lit = rgb(theme_light ? 0xffffff : 0xaab0b8);
	if (!small) return NULL;
	float inv = 2.f / h, aspect = (float)w / h, cs[NPETAL], sn[NPETAL];
	for (int k = 0; k < NPETAL; k++) { cs[k] = cosf(petals[k].ang); sn[k] = sinf(petals[k].ang); }
	for (int j = 0; j < sh; j++) for (int i = 0; i < sw; i++) {
		float x = i * inv - aspect * 0.5f, y = 0.93f - j * inv; // origine : le pied de la corolle
		float d = sqrtf(x * x * 0.55f + (y - 0.36f) * (y - 0.36f));
		Rgb c = blend(core, edge, smooth(0.05f, 1.0f, d));
		if (y > -0.2f && x * x + y * y < 0.98f) for (int k = 0; k < NPETAL; k++) {
			const Petal *p = &petals[k];
			float a = (x * sn[k] + y * cs[k]) / p->len, b = x * cs[k] - y * sn[k];
			if (a <= 0 || a >= 1) continue;
			b -= p->bend * a * a * 0.5f; // la courbure du voile
			float t = fminf(1, a), half = p->wid * powf(t, 0.55f) * sqrtf(fmaxf(0, 1 - t * t * t)) + 1e-4f, e = fabsf(b) / half;
			if (e > 1.35f) continue;
			float sh_ = e > 1 ? 1 - smooth(1, 1.35f, e) : 1;      // ombre portee sur les voiles derriere
			c = blend(c, edge, 0.28f * sh_ * smooth(1, 0.9f, a) * (theme_light ? 0.35f : 1) * smooth(0, 0.25f, a));
			if (e >= 1) continue;
			float u = b / half * (p->ang < 0 ? -1 : 1);           // -1 : bord interieur, 1 : bord exterieur
			float fold = 0.5f + 0.5f * u, tone = 0.10f + 0.62f * fold * fold * (0.35f + 0.65f * a) + 0.16f * expf(-18 * (u + 0.35f) * (u + 0.35f)) * a;
			tone += 0.42f * smooth(0.90f, 0.995f, e) * a * smooth(1, 0.90f, a);         // un filet de lumiere sur l'arete
			Rgb v = blend(dark_, lit, fminf(1, tone));
			float cover = smooth(0, 1, fminf((half - fabsf(b)) / inv, (1 - a) * p->len / inv * 0.8f + 0.0f)) * smooth(0.02f, 0.30f, a) * 0.93f;
			c = blend(c, v, cover);
		}
		*o++ = c.b + 0.5f; *o++ = c.g + 0.5f; *o++ = c.r + 0.5f;
	}
	return small;
}

// Icones Fluent de Microsoft (licence MIT), dans une police : nettes a toute taille, gardees dans le cache des glyphes.
void icon(enum Icon i, int cx, int cy, int size, Color c) { glyph(F_ICON, size, cx - size / 2, cy - size / 2 + size, c, 0xe000 + i); }
