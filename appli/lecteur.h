// Le son du mini PC sur ce PC : un tampon qui absorbe les à-coups du réseau, puis WASAPI en mode partagé.
// Le mini PC et le PC n'ont pas la même horloge : la lecture va jusqu'à 0,5 % plus vite ou plus lentement (inaudible)
// pour garder le tampon à sa cible. Aucune donnée pendant le silence : la sortie s'arrête, le PC peut se mettre en veille.
#pragma once
#define COBJMACROS
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define AN (1u << 16)          // anneau : 1,3 s en stéréo à 48 kHz (puissance de deux)
#define CIBLE 2880             // 60 ms d'avance
#define CIBLE_MAX 7200         // 150 ms sur un réseau irrégulier
typedef struct {
	CRITICAL_SECTION lock;
	HANDLE arrive;             // réveille la sortie arrêtée
	int16_t a[AN][2];
	uint32_t w, r;             // échantillons écrits et lus
	double frac, niveau;       // position entre deux échantillons ; remplissage moyen
	int cible;
	bool joue;
	uint32_t coupures, sauts;  // tampon vide en pleine lecture ; retard jeté
	int calme;                 // échantillons lus depuis la dernière coupure
} Lecteur;

static void lecteur_init(Lecteur *l) {
	InitializeCriticalSection(&l->lock);
	l->arrive = CreateEventW(NULL, FALSE, FALSE, NULL);
	l->cible = CIBLE;
}
static void lecteur_vide(Lecteur *l) { // nouvelle connexion, ou sortie changée
	EnterCriticalSection(&l->lock);
	l->r = l->w; l->frac = 0; l->joue = false;
	LeaveCriticalSection(&l->lock);
}
static void lecteur_donne(Lecteur *l, const uint8_t *d, uint32_t octets) {
	uint32_t n = octets / 4;
	if (!n || n > AN / 2) return;
	EnterCriticalSection(&l->lock);
	if (l->w - l->r + n > (uint32_t)l->cible + 9600) { // plus de 200 ms de trop (réseau bloqué puis débloqué) : on rattrape d'un coup
		l->r = l->w + n - l->cible; l->sauts++; l->niveau = l->cible;
	}
	for (uint32_t i = 0; i < n; i++) memcpy(l->a[(l->w + i) % AN], d + 4 * i, 4);
	l->w += n;
	LeaveCriticalSection(&l->lock);
	SetEvent(l->arrive);
}
static void lecteur_lit(Lecteur *l, int16_t *out, int n) {
	memset(out, 0, (size_t)n * 4);
	EnterCriticalSection(&l->lock);
	int niveau = l->w - l->r;
	if (!l->joue && niveau >= l->cible) { l->joue = true; l->niveau = niveau; }
	if (l->joue) {
		l->niveau += (niveau - l->niveau) * 0.02; // environ une demi-seconde
		double e = (l->niveau - l->cible) / l->cible * 0.01, pas = 1 + (e > 0.005 ? 0.005 : e < -0.005 ? -0.005 : e);
		if ((l->calme += n) > 48000 * 300) { l->calme = 0; if (l->cible > CIBLE) l->cible -= 480; } // le réseau s'est calmé : on redescend
		for (int i = 0; i < n; i++) {
			if (l->w - l->r < 2) { // à sec : on reprend de l'avance avant de rejouer
				l->joue = false;
				const int16_t *q = l->a[(l->w - 1) % AN];
				if (q[0] || q[1]) { l->coupures++; l->calme = 0; l->cible = l->cible + 960 < CIBLE_MAX ? l->cible + 960 : CIBLE_MAX; } // pas la fin d'un son
				break;
			}
			const int16_t *a = l->a[l->r % AN], *b = l->a[(l->r + 1) % AN];
			for (int k = 0; k < 2; k++) out[2 * i + k] = (int16_t)lrint(a[k] + (b[k] - a[k]) * l->frac);
			l->frac += pas;
			while (l->frac >= 1) { l->frac -= 1; l->r++; }
		}
	}
	LeaveCriticalSection(&l->lock);
}

// --- sortie Windows ------------------------------------------------------------------
// prete(true/false) : un périphérique de sortie existe ou non (le mini PC garde alors le son chez lui).
typedef struct { Lecteur *l; void (*prete)(bool); const wchar_t *wav; volatile LONG ok; } Sortie;

static bool appareil(IMMDeviceEnumerator *en, IMMDevice **d, wchar_t *id, int n) { // sortie par défaut et son nom
	LPWSTR s;
	*d = NULL;
	if (FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, eConsole, d))) return false;
	if (FAILED(IMMDevice_GetId(*d, &s))) { IMMDevice_Release(*d); *d = NULL; return false; }
	wcsncpy(id, s, n - 1); id[n - 1] = 0;
	CoTaskMemFree(s);
	return true;
}
static void dis(Sortie *s, bool ok) {
	if (InterlockedExchange(&s->ok, ok) != ok && s->prete) s->prete(ok);
}
// Joue sur un périphérique jusqu'à ce qu'il disparaisse ou que Windows en choisisse un autre.
static bool joue_sur(Sortie *s, IMMDeviceEnumerator *en, IMMDevice *dev, const wchar_t *id, HANDLE ev) {
	IAudioClient *c = NULL;
	IAudioRenderClient *r = NULL;
	UINT32 taille = 0, reste;
	bool ouvert = false;
	WAVEFORMATEX f = {WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};
	if (FAILED(IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&c))) return false;
	if (FAILED(IAudioClient_Initialize(c, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 200000, 0, &f, NULL)) ||
		FAILED(IAudioClient_SetEventHandle(c, ev)) || FAILED(IAudioClient_GetBufferSize(c, &taille)) || FAILED(IAudioClient_GetService(c, &IID_IAudioRenderClient, (void **)&r))) goto fin;
	dis(s, true); ouvert = true;
	bool marche = false;
	DWORD vu = GetTickCount(), donne = vu - 10000;
	uint32_t w = s->l->w;
	for (;;) {
		if (marche) { if (WaitForSingleObject(ev, 200) == WAIT_FAILED) break; }
		else WaitForSingleObject(s->l->arrive, 500);
		DWORD t = GetTickCount();
		if (w != s->l->w) { w = s->l->w; donne = t; }
		if (t - vu >= 500) { // la sortie par défaut a-t-elle changé ?
			IMMDevice *d;
			wchar_t autre[256];
			vu = t;
			if (!appareil(en, &d, autre, 256)) break;
			IMMDevice_Release(d);
			if (wcscmp(autre, id)) break;
		}
		if (!marche && t - donne > 1000) continue;
		if (marche && t - donne > 2000) { if (FAILED(IAudioClient_Stop(c))) break; IAudioClient_Reset(c); marche = false; lecteur_vide(s->l); continue; }
		if (FAILED(IAudioClient_GetCurrentPadding(c, &reste))) break;
		if (taille > reste) {
			BYTE *p;
			if (FAILED(IAudioRenderClient_GetBuffer(r, taille - reste, &p))) break;
			lecteur_lit(s->l, (int16_t *)p, taille - reste);
			IAudioRenderClient_ReleaseBuffer(r, taille - reste, 0);
		}
		if (!marche) { if (FAILED(IAudioClient_Start(c))) break; marche = true; }
	}
	IAudioClient_Stop(c);
fin:
	if (r) IAudioRenderClient_Release(r);
	IAudioClient_Release(c);
	return ouvert;
}
static DWORD WINAPI sortie_fil(void *arg) {
	Sortie *s = arg;
	if (s->wav) { // essai : un fichier à la place des haut-parleurs, à la même cadence
		FILE *f = _wfopen(s->wav, L"wb");
		if (!f) return 1;
		static const char h[] = "RIFF\0\0\0\x7fWAVEfmt \x10\0\0\0\x01\0\x02\0\x80\xbb\0\0\0\xee\x02\0\x04\0\x10\0data\0\0\0\x7f";
		fwrite(h, 1, 44, f);
		dis(s, true);
		LARGE_INTEGER hz, t0, t;
		QueryPerformanceFrequency(&hz); QueryPerformanceCounter(&t0);
		for (long long n = 0;;) {
			Sleep(5);
			QueryPerformanceCounter(&t);
			for (; n + 480 <= (t.QuadPart - t0.QuadPart) * 48000 / hz.QuadPart; n += 480) {
				int16_t b[960];
				lecteur_lit(s->l, b, 480);
				fwrite(b, 4, 480, f);
			}
			fflush(f);
		}
	}
	CoInitializeEx(NULL, COINIT_MULTITHREADED);
	DWORD index = 0;
	AvSetMmThreadCharacteristicsW(L"Pro Audio", &index);
	HANDLE ev = CreateEventW(NULL, FALSE, FALSE, NULL);
	IMMDeviceEnumerator *en = NULL;
	if (FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&en))) return 1;
	for (;;) {
		IMMDevice *d;
		wchar_t id[256];
		if (appareil(en, &d, id, 256)) {
			lecteur_vide(s->l);
			bool ok = joue_sur(s, en, d, id, ev);
			IMMDevice_Release(d);
			if (!ok) dis(s, false); // périphérique inutilisable : le son reste au mini PC en attendant
			Sleep(ok ? 100 : 1000);
		} else { dis(s, false); Sleep(1000); }
	}
}
