// Écran BeretOS : voir et piloter le mini PC depuis ce PC. ssh.exe (fourni avec Windows) ouvre la session avec la clé du projet
// et transmet une clé neuve ; l'image passe ensuite par une connexion directe chiffrée (TLS 1.3, AES-GCM).
// Le son du mini PC arrive par la même connexion (lecteur.h). Protocole : voir bureau/distant.c. Construire : appli/construire.sh
#define _WIN32_WINNT 0x0A00
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <bcrypt.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "../bureau/flux.h"
#include "lecteur.h"

#define WM_IMAGE (WM_APP + 1)
#define WM_ETAT (WM_APP + 2)
#define WM_CURSEUR (WM_APP + 3)
#define WM_TEXTE (WM_APP + 4)
#define VERT RGB(20, 63, 47)

static HWND win;
static CRITICAL_SECTION lock, qlock, slock; // image ; file d'envoi ; connexion
static Flux fx;                      // image distante
#define px fx.px
static HDC mem;
static int W, H, kind;
static volatile LONG linked;
static HANDLE qevent;
static SOCKET sock = INVALID_SOCKET;
static uint8_t queue[1 << 21];
static size_t qlen;
static wchar_t line1[128] = L"Connexion au mini PC", line2[256] = L"";
static wchar_t base[MAX_PATH], custom[1024], test_out[MAX_PATH];
static bool full, keys[256];
static uint8_t mouse_btn;
static WINDOWPLACEMENT before = {.length = sizeof before};
static HHOOK hook;
static Lecteur lecteur;
static Sortie sortie = {.l = &lecteur};

// --- chiffrement : enregistrements TLS 1.3, comme le noyau du mini PC ---
typedef struct { BCRYPT_KEY_HANDLE k; uint8_t iv[12]; uint64_t seq; } Cle;
static Cle rx, tx;
static bool cle(Cle *c, const uint8_t *k) {
	static BCRYPT_ALG_HANDLE alg;
	if (!alg && (BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, NULL, 0) || BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof BCRYPT_CHAIN_MODE_GCM, 0))) return false;
	if (c->k) BCryptDestroyKey(c->k);
	c->k = NULL; c->seq = 0;
	memcpy(c->iv, k + 16, 12);
	return !BCryptGenerateSymmetricKey(alg, &c->k, NULL, 0, (PUCHAR)k, 16, 0);
}
static bool gcm(Cle *c, bool seal, uint8_t *hd, uint8_t *d, uint32_t n) { // n octets, puis 16 de contrôle
	uint8_t iv[12];
	memcpy(iv, c->iv, 12);
	for (int i = 0; i < 8; i++) iv[11 - i] ^= c->seq >> (8 * i);
	c->seq++;
	BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO m;
	BCRYPT_INIT_AUTH_MODE_INFO(m);
	m.pbNonce = iv; m.cbNonce = 12; m.pbAuthData = hd; m.cbAuthData = 5; m.pbTag = d + n; m.cbTag = 16;
	ULONG o;
	return !(seal ? BCryptEncrypt(c->k, d, n, &m, NULL, 0, d, n, &o, 0) : BCryptDecrypt(c->k, d, n, &m, NULL, 0, d, n, &o, 0));
}
static bool send_all(SOCKET s, const uint8_t *p, int n) { while (n) { int w = send(s, (const char *)p, n, 0); if (w <= 0) return false; p += w; n -= w; } return true; }
static bool seal_send(const uint8_t *p, size_t n) { // sous slock
	static uint8_t r[5 + 16384 + 17];
	while (n) {
		uint32_t k = n < 16384 ? n : 16384, l = k + 17;
		r[0] = 23; r[1] = 3; r[2] = 3; r[3] = l >> 8; r[4] = l;
		memcpy(r + 5, p, k); r[5 + k] = 23;
		if (!gcm(&tx, true, r, r + 5, k + 1) || !send_all(sock, r, l + 5)) return false;
		p += k; n -= k;
	}
	return true;
}

// --- envoi -------------------------------------------------------------------
static void post(char type, const void *d, uint32_t n) {
	if (!linked) return;
	EnterCriticalSection(&qlock);
	if (type == 'm' && qlen >= 9 && queue[qlen - 9] == 'm' && queue[qlen - 8] == 4 && !memcmp(queue + qlen - 7, "\0\0\0", 3)) qlen -= 9; // seule la dernière position compte
	if (qlen + n + 5 <= sizeof queue) {
		queue[qlen] = type; memcpy(queue + qlen + 1, &n, 4); memcpy(queue + qlen + 5, d, n);
		qlen += n + 5;
	}
	LeaveCriticalSection(&qlock);
	SetEvent(qevent);
}
static DWORD WINAPI writer(void *p) {
	(void)p;
	static uint8_t b[sizeof queue];
	for (;;) {
		WaitForSingleObject(qevent, INFINITE);
		EnterCriticalSection(&qlock);
		size_t n = qlen;
		memcpy(b, queue, n); qlen = 0;
		LeaveCriticalSection(&qlock);
		EnterCriticalSection(&slock);
		if (n && sock != INVALID_SOCKET) seal_send(b, n);
		LeaveCriticalSection(&slock);
	}
	return 0;
}
static void sound_ready(bool ok) { post('p', (uint8_t[]){ok}, 1); } // sans périphérique, le son reste au mini PC
static void send_key(int code, bool down) {
	if (code <= 0 || code > 255 || (!down && !keys[code])) return;
	keys[code] = down;
	post('k', (uint8_t[]){code, down}, 2);
}
static void release_all(void) {
	for (int i = 1; i < 256; i++) if (keys[i]) send_key(i, false);
	for (int i = 0; i < 3; i++) if (mouse_btn & (1 << i)) post('b', (uint8_t[]){i, 0}, 2);
	mouse_btn = 0;
}

// --- réception -----------------------------------------------------------------
static uint8_t net[1 << 18];
static uint32_t net_o, net_n; // reçu, encore chiffré
static uint8_t *clear;
static uint32_t clear_n;      // déchiffré, pas encore lu
static bool fill_net(uint32_t n) {
	if (net_n - net_o >= n) return true;
	memmove(net, net + net_o, net_n -= net_o); net_o = 0;
	while (net_n < n) { int r = recv(sock, (char *)net + net_n, sizeof net - net_n, 0); if (r <= 0) return false; net_n += r; }
	return true;
}
static bool get(void *d, uint32_t n) {
	for (uint8_t *p = d; n;) {
		if (!clear_n) {
			if (!fill_net(5)) return false;
			uint32_t l = net[net_o + 3] << 8 | net[net_o + 4];
			if (net[net_o] != 23 || l < 18 || l > 16384 + 256 || !fill_net(l + 5)) return false;
			uint8_t *r = net + net_o;
			if (!gcm(&rx, false, r, r + 5, l - 16)) return false;
			net_o += l + 5; clear = r + 5; clear_n = l - 16;
			while (clear_n && !clear[clear_n - 1]) clear_n--;
			if (!clear_n || clear[--clear_n] != 23) return false;
			continue;
		}
		uint32_t k = n < clear_n ? n : clear_n;
		memcpy(p, clear, k); p += k; n -= k; clear += k; clear_n -= k;
	}
	return true;
}
static void ask_size(void) { // le mini PC sans écran prend la taille de la fenêtre : un pixel pour un pixel
	static RECT c = {0, 0, 1920, 1080};
	RECT r;
	GetClientRect(win, &r);
	if (r.right >= 64 && r.bottom >= 64) c = r; // fenêtre réduite : la dernière taille connue, sinon le mini PC attendrait toujours
	post('s', (uint8_t[]){c.right, c.right >> 8, c.bottom, c.bottom >> 8}, 4);
}
static bool resize(int w, int h) {
	if (w < 1 || h < 1 || w > 8192 || h > 8192) return false;
	BITMAPINFO bi = {{sizeof bi.bmiHeader, w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0}, {{0}}};
	void *p;
	HBITMAP b = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &p, NULL, 0);
	if (!b) return false;
	EnterCriticalSection(&lock);
	HBITMAP old = SelectObject(mem, b);
	static bool first = true;
	if (!first) DeleteObject(old);
	first = false;
	memset(p, 0, (size_t)w * h * 4);
	px = p; W = fx.w = w; H = fx.h = h;
	LeaveCriticalSection(&lock);
	return true;
}
static void session(void) {
	uint8_t *b = NULL, hd[5];
	uint32_t cap = 0;
	if (!fx.tj) fx.tj = tjInitDecompress();
	fx.x1 = fx.x0 = 0;
	while (get(hd, 5)) {
		uint32_t n;
		memcpy(&n, hd + 1, 4);
		if (n > 64u << 20) break;
		if (n + 1 > cap) { free(b); b = malloc(cap = n + 1); if (!b) break; }
		if (!get(b, n)) break;
		b[n] = 0;
		if (hd[0] == 'S' && n == 4) { if (!resize(b[0] | b[1] << 8, b[2] | b[3] << 8)) break; InterlockedExchange(&linked, 1); PostMessage(win, WM_ETAT, 1, 0); }
		else if (hd[0] == 'R' || hd[0] == 'J' || hd[0] == 'M') {
			EnterCriticalSection(&lock);
			GdiFlush();
			bool ok = px && (hd[0] == 'R' ? flux_rect : hd[0] == 'J' ? flux_jpeg : flux_move)(&fx, b, n);
			LeaveCriticalSection(&lock);
			if (!ok) break;
		} else if (hd[0] == 'A') lecteur_donne(&lecteur, b, n);
		else if (hd[0] == 'F') {
			RECT *r = malloc(sizeof *r);
			if (r) { *r = (RECT){fx.x0, fx.y0, fx.x1, fx.y1}; if (!PostMessage(win, WM_IMAGE, 0, (LPARAM)r)) free(r); }
			fx.x1 = fx.x0 = 0;
		} else if (hd[0] == 'C' && n == 1) PostMessage(win, WM_CURSEUR, b[0], 0);
		else if (hd[0] == 'T') {
			int k = MultiByteToWideChar(CP_UTF8, 0, (char *)b, n + 1, NULL, 0);
			wchar_t *t = malloc(k * sizeof *t);
			if (t) { MultiByteToWideChar(CP_UTF8, 0, (char *)b, n + 1, t, k); PostMessage(win, WM_TEXTE, 0, (LPARAM)t); }
		}
	}
	free(b);
}

// --- connexion --------------------------------------------------------------------
static bool json(const char *s, const char *key, wchar_t *out, int n) { // "cle": "adresse IPv4"
	char k[40], v[40] = "";
	snprintf(k, sizeof k, "\"%s\"", key);
	const char *p = strstr(s, k);
	if (!p || sscanf(p + strlen(k), " : \"%39[0-9.]\"", v) != 1) return false;
	MultiByteToWideChar(CP_UTF8, 0, v, -1, out, n);
	return true;
}
static wchar_t here[40]; // adresse du PC sur le câble
static bool command(wchar_t *cmd, size_t n) {
	if (custom[0]) { wcscpy(cmd, custom); return true; }
	wchar_t p[MAX_PATH], pc[40], machine[40], known[MAX_PATH];
	static char b[1 << 16];
	swprintf(p, MAX_PATH, L"%ls\\deploy\\data\\state.json", base);
	FILE *f = _wfopen(p, L"rb");
	if (!f) return false;
	b[fread(b, 1, sizeof b - 1, f)] = 0;
	fclose(f);
	if (!json(b, "server_ip", pc, 40) || !json(b, "machine_ip", machine, 40)) return false;
	wcscpy(here, pc);
	ExpandEnvironmentStringsW(L"%LOCALAPPDATA%\\BeretOS", known, MAX_PATH);
	CreateDirectoryW(known, NULL);
	swprintf(cmd, n, L"C:\\Windows\\System32\\OpenSSH\\ssh.exe -T -b %ls -i \"%ls\\keys\\beretos_ed25519\" -o IdentitiesOnly=yes -o BatchMode=yes "
		L"-o ConnectTimeout=4 -o ServerAliveInterval=3 -o ServerAliveCountMax=2 -o StrictHostKeyChecking=accept-new "
		L"-o \"UserKnownHostsFile=\\\"%ls\\known_hosts\\\"\" -o LogLevel=ERROR root@%ls \"exec beretos-bureau --direct\"", pc, base, known, machine);
	return true;
}
static bool dial(HANDLE h) { // lit "BERET2 adresse port clés" puis se connecte
	char l[256], ip[64], hex[128];
	int n = 0, port;
	for (DWORD r; n < 255 && ReadFile(h, l + n, 1, &r, NULL) && r && l[n] != '\n';) n++;
	l[n] = 0;
	uint8_t k[56];
	if (sscanf(l, "BERET2 %63s %d %127s", ip, &port, hex) != 3 || strlen(hex) < 112) return false;
	for (int i = 0; i < 56; i++) { unsigned v; if (sscanf(hex + 2 * i, "%2x", &v) != 1) return false; k[i] = v; }
	SecureZeroMemory(l, sizeof l); SecureZeroMemory(hex, sizeof hex);
	struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port)}, me = {.sin_family = AF_INET};
	if (InetPtonA(AF_INET, ip, &a.sin_addr) != 1) return false;
	SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
	if (here[0] && !custom[0] && InetPtonW(AF_INET, here, &me.sin_addr) == 1) bind(s, (void *)&me, sizeof me);
	int one = 1, big = 4 << 20;
	struct tcp_keepalive ka = {1, 3000, 1000}; // mini PC débranché sans un mot : la connexion est abandonnée au lieu d'attendre toujours
	DWORD nb;
	WSAIoctl(s, SIO_KEEPALIVE_VALS, &ka, sizeof ka, NULL, 0, &nb, NULL, NULL);
	setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char *)&one, sizeof one);
	setsockopt(s, SOL_SOCKET, SO_RCVBUF, (char *)&big, sizeof big);
	if (connect(s, (void *)&a, sizeof a) || !cle(&rx, k) || !cle(&tx, k + 28)) { closesocket(s); return false; }
	SecureZeroMemory(k, sizeof k);
	net_o = net_n = clear_n = 0;
	EnterCriticalSection(&slock); sock = s; LeaveCriticalSection(&slock);
	return true;
}
static void hang_up(void) {
	if (sock == INVALID_SOCKET) return;
	shutdown(sock, SD_BOTH);
	EnterCriticalSection(&slock); closesocket(sock); sock = INVALID_SOCKET; LeaveCriticalSection(&slock);
}
static void state(const wchar_t *a, const wchar_t *b) {
	EnterCriticalSection(&lock);
	wcscpy(line1, a); wcscpy(line2, b);
	LeaveCriticalSection(&lock);
	PostMessage(win, WM_ETAT, 0, 0);
}
static void explain(const char *e) {
	if (strstr(e, "Permission denied")) state(L"Le mini PC refuse la connexion", L"Redémarrez-le : béret, Redémarrer, Redémarrer maintenant.");
	else if (strstr(e, "IDENTIFICATION") || strstr(e, "verification failed")) state(L"Le mini PC a changé d'identité", L"Normal après l'effacement de son disque : supprimez %LOCALAPPDATA%\\BeretOS\\known_hosts. Sinon, vérifiez le câble.");
	else if (strstr(e, "invalid option") || strstr(e, "not found") || strstr(e, "bureau:")) state(L"Le bureau du mini PC ne répond pas", L"Il démarre encore, ou sa version est antérieure à la 0.5.");
	else state(L"Recherche du mini PC", L"Vérifiez qu'il est allumé et relié par le câble Ethernet.");
}
static DWORD WINAPI link_loop(void *p) {
	(void)p;
	HANDLE job = CreateJobObjectW(NULL, NULL);
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {0};
	li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; // ssh.exe se ferme avec l'appli
	SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li);
	for (DWORD pause = 0;; Sleep(pause)) { // liaison perdue après avoir marché : on retente tout de suite
		pause = 2000;
		wchar_t cmd[2048];
		if (!command(cmd, 2048)) { state(L"Adresse du mini PC inconnue", L"Lancez le serveur du projet une fois : python deploy/pxe_server.py"); continue; }
		HANDLE ir, iw, or, ow, er, ew;
		SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
		if (!CreatePipe(&ir, &iw, &sa, 1 << 16) || !CreatePipe(&or, &ow, &sa, 1 << 20) || !CreatePipe(&er, &ew, &sa, 1 << 16)) return 1;
		SetHandleInformation(iw, HANDLE_FLAG_INHERIT, 0); SetHandleInformation(or, HANDLE_FLAG_INHERIT, 0); SetHandleInformation(er, HANDLE_FLAG_INHERIT, 0);
		STARTUPINFOW si = {.cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES, .hStdInput = ir, .hStdOutput = ow, .hStdError = ew};
		PROCESS_INFORMATION pi;
		BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, NULL, &si, &pi);
		CloseHandle(ir); CloseHandle(ow); CloseHandle(ew);
		if (ok) {
			AssignProcessToJobObject(job, pi.hProcess); ResumeThread(pi.hThread);
			EnterCriticalSection(&qlock); qlen = 0; LeaveCriticalSection(&qlock);
			if (dial(or)) {
				lecteur_vide(&lecteur);
				InterlockedExchange(&linked, 1); ask_size(); sound_ready(sortie.ok); InterlockedExchange(&linked, 0);
				session();
				pause = 300;
			}
			InterlockedExchange(&linked, 0);
			hang_up();
			TerminateProcess(pi.hProcess, 0);
			WaitForSingleObject(pi.hProcess, 3000);
			char e[2048] = "";
			DWORD n = 0;
			if (PeekNamedPipe(er, NULL, 0, NULL, &n, NULL) && n) { ReadFile(er, e, sizeof e - 1, &n, NULL); e[n] = 0; }
			explain(e);
			CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
		} else state(L"ssh.exe est introuvable", L"Installez « Client OpenSSH » dans les fonctionnalités facultatives de Windows.");
		CloseHandle(iw); CloseHandle(or); CloseHandle(er);
	}
}

// --- fenêtre ------------------------------------------------------------------------
static RECT view(void) { // l'image garde ses proportions, au centre ; 1 pour 1 si la place suffit exactement
	RECT c;
	GetClientRect(win, &c);
	if (!W || !H) return c;
	int w = c.right, h = MulDiv(w, H, W);
	if (h > c.bottom) { h = c.bottom; w = MulDiv(h, W, H); }
	int x = (c.right - w) / 2, y = (c.bottom - h) / 2;
	return (RECT){x, y, x + w, y + h};
}
static void set_full(bool on) {
	if (on == full) return;
	full = on;
	LONG s = GetWindowLongW(win, GWL_STYLE);
	if (on) {
		MONITORINFO m = {.cbSize = sizeof m};
		GetWindowPlacement(win, &before);
		GetMonitorInfoW(MonitorFromWindow(win, MONITOR_DEFAULTTONEAREST), &m);
		SetWindowLongW(win, GWL_STYLE, s & ~WS_OVERLAPPEDWINDOW);
		SetWindowPos(win, HWND_TOP, m.rcMonitor.left, m.rcMonitor.top, m.rcMonitor.right - m.rcMonitor.left, m.rcMonitor.bottom - m.rcMonitor.top, SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
	} else {
		SetWindowLongW(win, GWL_STYLE, s | WS_OVERLAPPEDWINDOW);
		SetWindowPlacement(win, &before);
		SetWindowPos(win, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
	}
}
static int evdev(DWORD sc, bool ext) { // codes clavier PC vers codes Linux
	static const struct { uint8_t s, l; } t[] = {{0x1c, 96}, {0x1d, 97}, {0x35, 98}, {0x37, 99}, {0x38, 100}, {0x47, 102}, {0x48, 103}, {0x49, 104}, {0x4b, 105},
		{0x4d, 106}, {0x4f, 107}, {0x50, 108}, {0x51, 109}, {0x52, 110}, {0x53, 111}, {0x5b, 125}, {0x5c, 126}, {0x5d, 127}, {0x45, 69}};
	if (!ext) return sc == 0x45 ? 119 : sc <= 0x58 ? (int)sc : 0;
	for (size_t i = 0; i < sizeof t / sizeof *t; i++) if (t[i].s == sc) return t[i].l;
	return 0;
}
// Actif seulement quand cette fenêtre a le clavier. En plein écran, tout va au mini PC (Windows, Alt+Tab compris).
static LRESULT CALLBACK on_key(int n, WPARAM wp, LPARAM lp) {
	const KBDLLHOOKSTRUCT *k = (void *)lp;
	if (n != HC_ACTION || GetForegroundWindow() != win || !linked) return CallNextHookEx(NULL, n, wp, lp);
	bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN, ext = k->flags & LLKHF_EXTENDED;
	if (k->scanCode == 0x21d) return full ? 1 : CallNextHookEx(NULL, n, wp, lp); // Ctrl factice d'AltGr
	int code = evdev(k->scanCode, ext);
	bool ctrl = keys[29] || keys[97], alt = keys[56];
	if (down && ctrl && alt && code == 28) { PostMessage(win, WM_APP + 5, 0, 0); return 1; }
	bool mod = code == 29 || code == 97 || code == 42 || code == 54 || code == 56 || code == 100 || code == 58 || code == 69;
	if (!full && (code == 125 || code == 126 || code == 99 || (alt && (code == 15 || code == 62)))) return CallNextHookEx(NULL, n, wp, lp);
	send_key(code, down);
	return !full && mod ? CallNextHookEx(NULL, n, wp, lp) : 1;
}
static void send_clip(void) {
	if (GetClipboardOwner() == win || !OpenClipboard(win)) return;
	HANDLE h = GetClipboardData(CF_UNICODETEXT);
	const wchar_t *t = h ? GlobalLock(h) : NULL;
	if (t) {
		static char b[1 << 20];
		int n = WideCharToMultiByte(CP_UTF8, 0, t, -1, b, sizeof b, NULL, NULL), o = 0;
		for (int i = 0; i < n - 1; i++) if (b[i] != '\r') b[o++] = b[i];
		if (n > 1) post('t', b, o);
		GlobalUnlock(h);
	}
	CloseClipboard();
}
static void draw_state(HDC dc, RECT c) {
	static HBRUSH bg;
	if (!bg) bg = CreateSolidBrush(VERT);
	FillRect(dc, &c, bg);
	int dpi = GetDpiForWindow(win), m = (c.top + c.bottom) / 2;
	HFONT a = CreateFontW(-MulDiv(26, dpi, 96), 0, 0, 0, 600, 0, 0, 0, 0, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI"), b = CreateFontW(-MulDiv(15, dpi, 96), 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, RGB(255, 255, 255));
	HFONT old = SelectObject(dc, a);
	RECT r = {c.left + 24, m - MulDiv(44, dpi, 96), c.right - 24, m};
	EnterCriticalSection(&lock);
	DrawTextW(dc, line1, -1, &r, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
	SelectObject(dc, b);
	SetTextColor(dc, RGB(196, 220, 208));
	r = (RECT){c.left + 24, m + MulDiv(6, dpi, 96), c.right - 24, m + MulDiv(80, dpi, 96)};
	DrawTextW(dc, line2, -1, &r, DT_CENTER | DT_WORDBREAK);
	LeaveCriticalSection(&lock);
	SelectObject(dc, old); DeleteObject(a); DeleteObject(b);
}
static void button(int b, bool down) {
	if (down) { mouse_btn |= 1 << b; SetCapture(win); } else { mouse_btn &= ~(1 << b); if (!mouse_btn) ReleaseCapture(); }
	post('b', (uint8_t[]){b, down}, 2);
}
static void wheel(int d) {
	if (d % WHEEL_DELTA) post('f', (uint8_t[]){d, d >> 8}, 2); // pavé tactile
	else { int8_t n = d / WHEEL_DELTA; post('w', &n, 1); }
}
static void motion(LPARAM l) {
	RECT v = view();
	if (!W || v.right <= v.left) return;
	int x = (GET_X_LPARAM(l) - v.left) * W / (v.right - v.left), y = (GET_Y_LPARAM(l) - v.top) * H / (v.bottom - v.top);
	x = x < 0 ? 0 : x >= W ? W - 1 : x; y = y < 0 ? 0 : y >= H ? H - 1 : y;
	post('m', (uint8_t[]){x, x >> 8, y, y >> 8}, 4);
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
	switch (m) {
	case WM_IMAGE: {
		RECT *r = (RECT *)lp, v = view();
		if (test_out[0]) { // essai : enregistre l'image reçue
			post('a', "", 0);
			FILE *f = _wfopen(test_out, L"wb");
			EnterCriticalSection(&lock);
			if (f) { fprintf(f, "P6\n%d %d\n255\n", W, H); for (int i = 0; i < W * H; i++) { uint8_t c[3] = {px[i] >> 16, px[i] >> 8, px[i]}; fwrite(c, 1, 3, f); } fclose(f); }
			LeaveCriticalSection(&lock);
			free(r);
			return 0;
		}
		if (W && H) {
			int vw = v.right - v.left, vh = v.bottom - v.top;
			RECT d = {v.left + r->left * vw / W - 2, v.top + r->top * vh / H - 2, v.left + r->right * vw / W + 3, v.top + r->bottom * vh / H + 3};
			InvalidateRect(w, &d, FALSE);
		}
		free(r);
		UpdateWindow(w);
		post('a', "", 0);
		return 0;
	}
	case WM_ETAT:
		SetWindowTextW(w, wp ? L"BeretOS (Ctrl+Alt+Entrée : plein écran)" : L"BeretOS");
		if (wp) send_clip(); else { memset(keys, 0, sizeof keys); mouse_btn = 0; ReleaseCapture(); if (full) set_full(false); }
		InvalidateRect(w, NULL, FALSE);
		return 0;
	case WM_CURSEUR: kind = wp; PostMessage(w, WM_SETCURSOR, (WPARAM)w, HTCLIENT); return 0;
	case WM_TEXTE: {
		const wchar_t *t = (void *)lp;
		HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (wcslen(t) + 1) * 2);
		if (g) { wcscpy(GlobalLock(g), t); GlobalUnlock(g); if (OpenClipboard(w)) { EmptyClipboard(); if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g); CloseClipboard(); } else GlobalFree(g); }
		free((void *)lp);
		return 0;
	}
	case WM_APP + 5: release_all(); set_full(!full); return 0;
	case WM_CLIPBOARDUPDATE: send_clip(); return 0;
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(w, &ps);
		RECT c, v = view();
		GetClientRect(w, &c);
		if (!linked || !px) draw_state(dc, c);
		else {
			HRGN out = CreateRectRgnIndirect(&c), in = CreateRectRgnIndirect(&v);
			CombineRgn(out, out, in, RGN_DIFF);
			FillRgn(dc, out, GetStockObject(BLACK_BRUSH));
			DeleteObject(out); DeleteObject(in);
			EnterCriticalSection(&lock);
			RECT p = ps.rcPaint;
			if (v.right - v.left == W && v.bottom - v.top == H) BitBlt(dc, p.left, p.top, p.right - p.left, p.bottom - p.top, mem, p.left - v.left, p.top - v.top, SRCCOPY);
			else { SetStretchBltMode(dc, HALFTONE); SetBrushOrgEx(dc, 0, 0, NULL); StretchBlt(dc, v.left, v.top, v.right - v.left, v.bottom - v.top, mem, 0, 0, W, H, SRCCOPY); }
			GdiFlush();
			LeaveCriticalSection(&lock);
		}
		EndPaint(w, &ps);
		return 0;
	}
	case WM_ERASEBKGND: return 1;
	case WM_SIZE: InvalidateRect(w, NULL, FALSE); if (wp != SIZE_MINIMIZED) SetTimer(w, 1, 120, NULL); return 0;
	case WM_TIMER: KillTimer(w, 1); ask_size(); return 0;
	case WM_DPICHANGED: { RECT *r = (RECT *)lp; if (!full) SetWindowPos(w, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
	case WM_SETCURSOR:
		if (LOWORD(lp) == HTCLIENT) {
			static const LPCWSTR c[] = {IDC_ARROW, IDC_SIZEWE, IDC_SIZENS, IDC_SIZENWSE, IDC_SIZENESW, IDC_IBEAM, IDC_HAND, IDC_WAIT, IDC_CROSS, IDC_SIZEALL, IDC_NO};
			SetCursor(linked && kind == 255 ? NULL : LoadCursorW(NULL, linked && kind < 11 ? c[kind] : IDC_ARROW));
			return TRUE;
		}
		break;
	case WM_MOUSEMOVE: motion(lp); return 0;
	case WM_LBUTTONDOWN: motion(lp); button(0, true); return 0;
	case WM_LBUTTONUP: motion(lp); button(0, false); return 0;
	case WM_RBUTTONDOWN: motion(lp); button(1, true); return 0;
	case WM_RBUTTONUP: button(1, false); return 0;
	case WM_MBUTTONDOWN: motion(lp); button(2, true); return 0;
	case WM_MBUTTONUP: button(2, false); return 0;
	case WM_MOUSEWHEEL: {
		wheel(GET_WHEEL_DELTA_WPARAM(wp));
		return 0;
	}
	case WM_MOUSEHWHEEL: { // défilement horizontal : Maj + molette, que Firefox et le bureau comprennent
		bool shift = keys[42] || keys[54];
		if (!shift) send_key(42, true);
		wheel(-GET_WHEEL_DELTA_WPARAM(wp));
		if (!shift) send_key(42, false);
		return 0;
	}
	case WM_SETFOCUS: if (!hook) hook = SetWindowsHookExW(WH_KEYBOARD_LL, on_key, GetModuleHandleW(NULL), 0); return 0;
	case WM_KILLFOCUS: if (hook) UnhookWindowsHookEx(hook); hook = NULL; release_all(); return 0;
	case WM_SYSCOMMAND: if ((wp & 0xfff0) == SC_KEYMENU && linked) return 0; break; // Alt seul n'ouvre pas le menu système
	case WM_DESTROY: if (hook) UnhookWindowsHookEx(hook); PostQuitMessage(0); return 0;
	}
	return DefWindowProcW(w, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR args, int show) {
	(void)prev; (void)args;
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	GetModuleFileNameW(NULL, base, MAX_PATH);
	for (int i = 0; i < 2; i++) { wchar_t *s = wcsrchr(base, L'\\'); if (s) *s = 0; } // appli\ est dans le dossier du projet
	int n;
	wchar_t **a = CommandLineToArgvW(GetCommandLineW(), &n);
	for (int i = 1; i + 1 < n; i += 2) {
		if (!wcscmp(a[i], L"--commande")) wcsncpy(custom, a[i + 1], 1023);
		if (!wcscmp(a[i], L"--essai")) wcsncpy(test_out, a[i + 1], MAX_PATH - 1);
		if (!wcscmp(a[i], L"--son")) sortie.wav = a[i + 1]; // essai : le son reçu dans un fichier WAV, rien aux haut-parleurs
	}
	SetLastError(0);
	// une seule fenêtre : deux se reprendraient l'écran et le son sans fin
	bool seule = !test_out[0] && !custom[0];
	if (seule) CreateMutexW(NULL, FALSE, L"Local\\BeretOS-ecran");
	if (seule && GetLastError() == ERROR_ALREADY_EXISTS) {
		HWND w = NULL;
		for (int i = 0; i < 20 && !(w = FindWindowW(L"BeretOS", NULL)); i++) Sleep(100);
		if (w) { if (IsIconic(w)) ShowWindow(w, SW_RESTORE); SetForegroundWindow(w); }
		return 0;
	}
	InitializeCriticalSection(&lock); InitializeCriticalSection(&qlock); InitializeCriticalSection(&slock);
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
	qevent = CreateEventW(NULL, FALSE, FALSE, NULL);
	mem = CreateCompatibleDC(NULL);
	WNDCLASSEXW c = {.cbSize = sizeof c, .lpfnWndProc = proc, .hInstance = inst, .hCursor = LoadCursorW(NULL, IDC_ARROW), .lpszClassName = L"BeretOS",
		.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)), .hIconSm = LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0)};
	RegisterClassExW(&c);
	RECT wa;
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
	int h = (wa.bottom - wa.top) * 4 / 5, w = h * 16 / 9;
	if (w > (wa.right - wa.left) * 9 / 10) { w = (wa.right - wa.left) * 9 / 10; h = w * 9 / 16; }
	win = CreateWindowExW(0, L"BeretOS", L"BeretOS", WS_OVERLAPPEDWINDOW, (wa.left + wa.right - w) / 2, (wa.top + wa.bottom - h) / 2, w, h, NULL, NULL, inst, NULL);
	BOOL dark = TRUE;
	DwmSetWindowAttribute(win, 20 /* barre de titre sombre */, &dark, sizeof dark);
	AddClipboardFormatListener(win);
	CreateThread(NULL, 0, writer, NULL, 0, NULL);
	lecteur_init(&lecteur);
	sortie.prete = sound_ready;
	CreateThread(NULL, 0, sortie_fil, &sortie, 0, NULL);
	CreateThread(NULL, 0, link_loop, NULL, 0, NULL);
	if (!test_out[0]) ShowWindow(win, show == SW_SHOWNORMAL || show == SW_SHOWDEFAULT ? SW_SHOWMAXIMIZED : show); // comme un vrai poste
	MSG m;
	while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
	return 0;
}
