// Fausse aide pour essai-puce.py : meme protocole que jpeg.c, et toutes les facons de mal se conduire (/essai/mode).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <turbojpeg.h>
#include <unistd.h>
#include "../gpu.h"

int main(int argc, char **argv) {
	char mode[32] = "ok";
	FILE *f = fopen("/essai/mode", "r"), *log = fopen("/essai/fausse.log", "a");
	if (f) { if (fscanf(f, "%31s", mode) != 1) return 2; fclose(f); }
	struct stat st;
	if (argc != 5 || fstat(3, &st) || !log) return 2;
	int W = atoi(argv[1]), pitch = atoi(argv[3]), fds = 0;
	long at = atol(argv[4]);
	for (int i = 0; i < 1024; i++) { struct stat s; fds += !fstat(i, &s); }
	fprintf(log, "lancee %s %d descripteurs\n", mode, fds - 1); fflush(log); // sans le journal lui-meme
	if (!strcmp(mode, "sortie")) return 1;
	if (!strcmp(mode, "muette")) pause();
	uint8_t *mem = mmap(NULL, st.st_size, PROT_READ | PROT_WRITE, MAP_SHARED, 3, 0);
	int32_t n = 0;
	if (mem == MAP_FAILED || write(0, &n, 4) != 4) return 1;
	tjhandle tj = tjInitCompress();
	GpuJob j;
	while (read(0, &j, sizeof j) == sizeof j) {
		fprintf(log, "travail %dx%d\n", j.w, j.h); fflush(log);
		if (!strcmp(mode, "figee")) pause();
		if (!strcmp(mode, "morte")) return 1;
		uint8_t *out = mem + at;
		unsigned long len = st.st_size - at;
		int w = !strcmp(mode, "taille") ? j.w - 2 : j.w;
		if (!strcmp(mode, "noire")) { // bonne taille, mauvais contenu
			static uint32_t zero[4096 * 4096];
			tjCompress2(tj, (uint8_t *)zero, w, w * 4, j.h, TJPF_BGRX, &out, &len, TJSAMP_420, 85, TJFLAG_NOREALLOC);
		} else tjCompress2(tj, mem + (size_t)j.y * pitch + j.x * 4, w, pitch, j.h, TJPF_BGRX, &out, &len, TJSAMP_420, 85, TJFLAG_NOREALLOC);
		n = len;
		if (!strcmp(mode, "tronquee")) n = len / 2;
		if (!strcmp(mode, "abimee")) memset(mem + at + 20, 0x5a, 200);
		if (!strcmp(mode, "enorme")) n = 0x7fffffff;
		if (!strcmp(mode, "refus")) n = -1;
		if (write(0, &n, !strcmp(mode, "courte") ? 2 : 4) < 2) break;
	}
	(void)W;
	return 0;
}
