// Aide du bureau : compresse en JPEG par la puce Intel (VA-API) les grandes zones photo de l'ecran a distance.
// Programme a part, lie a libva : le bureau (statique) le lance dans les logiciels du SSD et s'en passe au moindre souci.
// Entree 0 : socket du bureau ; 3 : memoire partagee (l'image, puis la place du JPEG). Aucun droit : utilisateur "nobody".
// D'apres l'exemple jpegenc de libva-utils. Arguments : largeur et hauteur de l'ecran, pas en octets, decalage du JPEG.
#include <fcntl.h>
#include <grp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <va/va.h>
#include <va/va_drm.h>
#include <va/va_drmcommon.h>
#include <va/va_enc_jpeg.h>
#include <va/va_vpp.h>
#include "../gpu.h"

static const uint8_t zigzag[64] = {0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63};
static const uint8_t qlum[64] = {16,11,10,16,24,40,51,61,12,12,14,19,26,58,60,55,14,13,16,24,40,57,69,56,14,17,22,29,51,87,80,62,18,22,37,56,68,109,103,77,24,35,55,64,81,104,113,92,49,64,78,87,103,121,120,101,72,92,95,98,112,100,103,99};
static const uint8_t qchr[64] = {17,18,24,47,99,99,99,99,18,21,26,66,99,99,99,99,24,26,56,99,99,99,99,99,47,66,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99};
static const uint8_t dc_n[2][16] = {{0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0},{0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0}};
static const uint8_t dc_v[12] = {0,1,2,3,4,5,6,7,8,9,10,11};
static const uint8_t ac_n[2][16] = {{0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,0x7d},{0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,0x77}};
static const uint8_t ac_v[2][162] = {{
0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,0xf9,0xfa},{
0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,0xf9,0xfa}};

#define OK(x) do { VAStatus s_ = (x); if (s_ != VA_STATUS_SUCCESS) { fprintf(stderr, "jpeg-aide %d : %s\n", __LINE__, vaErrorStr(s_)); exit(1); } } while (0)
static VADisplay d;
static VAContextID ectx, vctx;
static VASurfaceID rgb, nv12;
static VABufferID coded;

static int va_header(uint8_t *o, int w, int h, int q) {
	uint8_t *p = o;
	int s = q < 50 ? 5000 / q : 200 - q * 2;
	#define B(x) (*p++ = (x))
	#define W(x) (B((x) >> 8), B((x) & 255))
	W(0xffd8);
	for (int t = 0; t < 2; t++) {
		W(0xffdb); W(67); B(t);
		for (int i = 0; i < 64; i++) { int v = ((t ? qchr : qlum)[zigzag[i]] * s + 50) / 100; B(v < 1 ? 1 : v > 255 ? 255 : v); }
	}
	W(0xffc0); W(17); B(8); W(h); W(w); B(3);
	B(1); B(0x22); B(0); B(2); B(0x11); B(1); B(3); B(0x11); B(1);
	for (int t = 0; t < 2; t++) {
		W(0xffc4); W(19 + 12); B(t); for (int i = 0; i < 16; i++) B(dc_n[t][i]); for (int i = 0; i < 12; i++) B(dc_v[i]);
		W(0xffc4); W(19 + 162); B(0x10 | t); for (int i = 0; i < 16; i++) B(ac_n[t][i]); for (int i = 0; i < 162; i++) B(ac_v[t][i]);
	}
	W(0xffda); W(12); B(3); B(1); B(0); B(2); B(0x11); B(3); B(0x11); B(0); B(63); B(0);
	#undef B
	#undef W
	return p - o;
}
// Une surface RGB posee sur la memoire partagee (la puce la lit sans copie), une surface NV12, deux contextes, a la taille de l'ecran.
static void setup(int W, int H, int pitch, void *mem) {
	int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC), ma, mi, w = (W + 15) & ~15, h = (H + 15) & ~15;
	if (fd < 0) { perror("jpeg-aide : renderD128"); exit(1); }
	d = vaGetDisplayDRM(fd);
	vaSetInfoCallback(d, NULL, NULL);
	OK(vaInitialize(d, &ma, &mi));
	VAConfigID ec, vc;
	VAConfigAttrib a = {VAConfigAttribRTFormat, VA_RT_FORMAT_YUV420};
	OK(vaCreateConfig(d, VAProfileJPEGBaseline, VAEntrypointEncPicture, &a, 1, &ec));
	OK(vaCreateConfig(d, VAProfileNone, VAEntrypointVideoProc, NULL, 0, &vc));
	uintptr_t ptr = (uintptr_t)mem;
	VASurfaceAttribExternalBuffers x = {.pixel_format = VA_FOURCC_BGRX, .width = W, .height = H, .data_size = (uint32_t)pitch * ((H + 31) & ~31), .num_planes = 1, .pitches = {(uint32_t)pitch}, .buffers = &ptr, .num_buffers = 1};
	VASurfaceAttrib at[3] = {
		{VASurfaceAttribMemoryType, VA_SURFACE_ATTRIB_SETTABLE, {VAGenericValueTypeInteger, {.i = VA_SURFACE_ATTRIB_MEM_TYPE_USER_PTR}}},
		{VASurfaceAttribExternalBufferDescriptor, VA_SURFACE_ATTRIB_SETTABLE, {VAGenericValueTypePointer, {.p = &x}}},
		{VASurfaceAttribPixelFormat, VA_SURFACE_ATTRIB_SETTABLE, {VAGenericValueTypeInteger, {.i = VA_FOURCC_BGRX}}}};
	OK(vaCreateSurfaces(d, VA_RT_FORMAT_RGB32, W, H, &rgb, 1, at, 3));
	VASurfaceAttrib nv = {VASurfaceAttribPixelFormat, VA_SURFACE_ATTRIB_SETTABLE, {VAGenericValueTypeInteger, {.i = VA_FOURCC_NV12}}};
	OK(vaCreateSurfaces(d, VA_RT_FORMAT_YUV420, w, h, &nv12, 1, &nv, 1));
	OK(vaCreateContext(d, ec, w, h, VA_PROGRESSIVE, &nv12, 1, &ectx));
	OK(vaCreateContext(d, vc, w, h, VA_PROGRESSIVE, &nv12, 1, &vctx));
	OK(vaCreateBuffer(d, ectx, VAEncCodedBufferType, (unsigned)w * h * 2, 1, NULL, &coded));
}
static void convert(const GpuJob *j) { // RGB -> NV12 pleine echelle BT.601, comme JPEG, par la puce
	VARectangle from = {j->x, j->y, j->w, j->h}, to = {0, 0, j->w, j->h};
	VAProcPipelineParameterBuffer p = {.surface = rgb, .surface_region = &from, .output_region = &to, .output_color_standard = VAProcColorStandardBT601,
		.input_color_properties.color_range = VA_SOURCE_RANGE_FULL, .output_color_properties.color_range = VA_SOURCE_RANGE_FULL};
	VABufferID b;
	OK(vaCreateBuffer(d, vctx, VAProcPipelineParameterBufferType, sizeof p, 1, &p, &b));
	OK(vaBeginPicture(d, vctx, nv12));
	OK(vaRenderPicture(d, vctx, &b, 1));
	OK(vaEndPicture(d, vctx));
	vaDestroyBuffer(d, b);
}
static int encode(int w, int h, int q, uint8_t *o, int cap) {
	VAEncPictureParameterBufferJPEG pp = {.reconstructed_picture = nv12, .picture_width = w, .picture_height = h, .coded_buf = coded,
		.pic_flags.bits = {.huffman = 1}, .sample_bit_depth = 8, .num_scan = 1, .num_components = 3, .component_id = {1, 2, 3}, .quantiser_table_selector = {0, 1, 1}, .quality = q};
	VAQMatrixBufferJPEG qm = {.load_lum_quantiser_matrix = 1, .load_chroma_quantiser_matrix = 1};
	for (int i = 0; i < 64; i++) { qm.lum_quantiser_matrix[i] = qlum[zigzag[i]]; qm.chroma_quantiser_matrix[i] = qchr[zigzag[i]]; }
	static VAHuffmanTableBufferJPEGBaseline hf = {.load_huffman_table = {1, 1}};
	for (int t = 0; t < 2; t++) {
		memcpy(hf.huffman_table[t].num_dc_codes, dc_n[t], 16); memcpy(hf.huffman_table[t].dc_values, dc_v, 12);
		memcpy(hf.huffman_table[t].num_ac_codes, ac_n[t], 16); memcpy(hf.huffman_table[t].ac_values, ac_v[t], 162);
	}
	VAEncSliceParameterBufferJPEG sl = {.num_components = 3, .components = {{1, 0, 0}, {2, 1, 1}, {3, 1, 1}}};
	uint8_t hd[700];
	int n = va_header(hd, w, h, q), len = 0;
	VAEncPackedHeaderParameterBuffer ph = {.type = VAEncPackedHeaderRawData, .bit_length = (uint32_t)n * 8};
	const struct { VABufferType t; unsigned n; void *p; } list[6] = {{VAEncPictureParameterBufferType, sizeof pp, &pp}, {VAQMatrixBufferType, sizeof qm, &qm},
		{VAHuffmanTableBufferType, sizeof hf, &hf}, {VAEncPackedHeaderParameterBufferType, sizeof ph, &ph}, {VAEncPackedHeaderDataBufferType, n, hd}, {VAEncSliceParameterBufferType, sizeof sl, &sl}};
	VABufferID b[6];
	for (int i = 0; i < 6; i++) OK(vaCreateBuffer(d, ectx, list[i].t, list[i].n, 1, list[i].p, &b[i]));
	OK(vaBeginPicture(d, ectx, nv12));
	OK(vaRenderPicture(d, ectx, b, 6));
	OK(vaEndPicture(d, ectx));
	OK(vaSyncSurface(d, nv12));
	VACodedBufferSegment *s;
	OK(vaMapBuffer(d, coded, (void **)&s));
	for (VACodedBufferSegment *k = s; k; k = (VACodedBufferSegment *)k->next) {
		if (len + (int)k->size > cap) { len = -1; break; }
		memcpy(o + len, k->buf, k->size); len += k->size;
	}
	vaUnmapBuffer(d, coded);
	for (int i = 0; i < 6; i++) vaDestroyBuffer(d, b[i]);
	return len;
}
int main(int argc, char **argv) {
	struct stat st;
	if (argc != 5 || fstat(3, &st)) return 2;
	int W = atoi(argv[1]), H = atoi(argv[2]), pitch = atoi(argv[3]);
	long at = atol(argv[4]);
	if (W < 64 || H < 64 || W > 8192 || H > 8192 || pitch < W * 4 || at < (long)pitch * H || at >= st.st_size) return 2;
	uint8_t *mem = mmap(NULL, st.st_size, PROT_READ | PROT_WRITE, MAP_SHARED, 3, 0);
	if (mem == MAP_FAILED) return 1;
	// plus aucun droit : la carte de rendu est ouverte a tous, le reste arrive par les descripteurs herites
	if (!getuid() && (setgroups(0, NULL) || setgid(65534) || setuid(65534))) return 1;
	prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
	setup(W, H, pitch, mem);
	int32_t len = 0;
	if (write(0, &len, 4) != 4) return 1; // pret
	GpuJob j;
	while (read(0, &j, sizeof j) == sizeof j) {
		len = -1;
		if (j.x >= 0 && j.y >= 0 && j.w >= 16 && j.h >= 16 && j.x + j.w <= W && j.y + j.h <= H && j.q > 0 && j.q <= 100) {
			convert(&j);
			len = encode(j.w, j.h, j.q, mem + at, st.st_size - at);
		}
		if (write(0, &len, 4) != 4) break;
	}
	return 0;
}
