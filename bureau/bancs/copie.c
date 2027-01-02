// Copies vers la memoire de l'ecran : memcpy (rep movsq de musl), rep movsb, AVX2, AVX2 non temporel.
// copie [largeur hauteur] : vers la RAM, puis vers un tampon KMS (ecriture combinee), sans toucher a l'affichage.
#define _GNU_SOURCE
#include <fcntl.h>
#include <immintrin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <drm/drm.h>

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void libc(uint8_t *d, const uint8_t *s, size_t n) { memcpy(d, s, n); }
static void movsb(uint8_t *d, const uint8_t *s, size_t n) { __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) :: "memory"); }
__attribute__((target("avx2"))) static void avx(uint8_t *d, const uint8_t *s, size_t n) {
	size_t i = 0;
	for (; i + 32 <= n; i += 32) _mm256_storeu_si256((void *)(d + i), _mm256_loadu_si256((const void *)(s + i)));
	memcpy(d + i, s + i, n - i);
}
__attribute__((target("avx2"))) static void nt(uint8_t *d, const uint8_t *s, size_t n) {
	size_t i = -(uintptr_t)d & 31;
	if (i > n) i = n;
	memcpy(d, s, i);
	for (; i + 32 <= n; i += 32) _mm256_stream_si256((void *)(d + i), _mm256_loadu_si256((const void *)(s + i)));
	memcpy(d + i, s + i, n - i);
	_mm_sfence();
}
static void essai(const char *ou, uint8_t *d, const uint8_t *s, int w, int h, int pitch, int rw, int rh) {
	static const struct { const char *n; void (*f)(uint8_t *, const uint8_t *, size_t); } m[] = {{"memcpy", libc}, {"movsb", movsb}, {"avx2", avx}, {"avx2-nt", nt}};
	(void)h;
	for (int k = 0; k < 4; k++) {
		double best = 1e9;
		for (int tour = 0; tour < 12; tour++) {
			double t = now();
			for (int y = 0; y < rh; y++) m[k].f(d + (size_t)y * pitch + 12, s + (size_t)y * w * 4 + 12, (size_t)rw * 4);
			t = now() - t;
			if (t < best) best = t;
		}
		printf("%-4s %4dx%-4d %-8s %7.3f ms  %5.1f Go/s\n", ou, rw, rh, m[k].n, best * 1000, rw * 4.0 * rh / best / 1e9);
	}
}
int main(int argc, char **argv) {
	int w = argc > 2 ? atoi(argv[1]) : 1920, h = argc > 2 ? atoi(argv[2]) : 1080;
	uint8_t *s = aligned_alloc(64, (size_t)w * h * 4 + 64), *d = aligned_alloc(64, (size_t)w * h * 4 + 64);
	memset(s, 5, (size_t)w * h * 4); memset(d, 1, (size_t)w * h * 4);
	essai("ram", d, s, w, h, w * 4, w - 8, h);
	essai("ram", d, s, w, h, w * 4, 400, 300);
	int fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
	struct drm_mode_create_dumb c = {.width = w, .height = h, .bpp = 32};
	if (fd < 0 || ioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &c)) { perror("tampon KMS"); return 0; }
	struct drm_mode_map_dumb mp = {.handle = c.handle};
	if (ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &mp)) { perror("map"); return 0; }
	uint8_t *kms = mmap(NULL, c.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, mp.offset);
	if (kms == MAP_FAILED) { perror("mmap"); return 0; }
	memset(kms, 0, c.size);
	essai("kms", kms, s, w, h, c.pitch, w - 8, h);
	essai("kms", kms, s, w, h, c.pitch, 400, 300);
	essai("kms", kms, s, w, h, c.pitch, 40, 30);
	ioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &(struct drm_mode_destroy_dumb){c.handle});
	return 0;
}
