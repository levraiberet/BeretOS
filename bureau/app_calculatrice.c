// Calculatrice : standard, scientifique, programmeur et conversions, historique, memoire, clavier.
#include "app_commun.h"
#include <ctype.h>
#include <xkbcommon/xkbcommon-keysyms.h>

enum { Z_KEY = 1, Z_HIST, Z_NAV, Z_MENU, Z_PANEL, Z_CLEARH, Z_MEM, Z_BASE, Z_UNIT, Z_SIDE };
enum { M_STD, M_SCI, M_PROG, M_CONV }; // puis une par grandeur
#define NH 24
static int mode, nh, base = 10, bits = 64, side, unit_a, unit_b = 1;
static char expr[200], last[220], past[NH][220], res[NH][48];
static bool failed, fresh, rad, inv, has_mem, panel; // fresh : un resultat est affiche ; panel : historique par-dessus
static double mem;
static Menu menu;

// --- calcul ------------------------------------------------------------------------------
static const char *p;
static int depth;
static bool flat; // standard : les operations dans l'ordre de la saisie, comme une calculette
static double sum(void);
static bool eat(const char *t) { size_t n = strlen(t); if (strncmp(p, t, n)) return false; p += n; return true; }
static double unary(void);
static double atom(void) {
	static const char *const fn[] = {"asin(", "acos(", "atan(", "sin(", "cos(", "tan(", "ln(", "log(", "exp(", "abs(", "√(", "("};
	for (int i = 0; i < 12; i++)
		if (eat(fn[i])) {
			if (++depth > 40) { failed = true; return 0; }
			double v = sum(), k = rad ? 1 : M_PI / 180;
			depth--;
			if (*p == ')') p++; else if (*p) failed = true; // parenthese finale facultative
			double r = i == 0 ? asin(v) / k : i == 1 ? acos(v) / k : i == 2 ? atan(v) / k : i == 3 ? sin(v * k) : i == 4 ? cos(v * k) : i == 5 ? tan(v * k) :
				i == 6 ? log(v) : i == 7 ? log10(v) : i == 8 ? exp(v) : i == 9 ? fabs(v) : i == 10 ? sqrt(v) : v;
			return i >= 3 && i <= 5 && fabs(r) < 1e-14 ? 0 : r;
		}
	if (eat("π")) return M_PI;
	if (eat("e")) return M_E;
	char num[64];
	int n = 0;
	while (n < 40 && ((*p >= '0' && *p <= '9') || *p == '.')) num[n++] = *p++;
	if (!n) { failed = true; return 0; }
	if (*p == 'E') { num[n++] = *p++; if (*p == '+' || *p == '-') num[n++] = *p++; while (n < 60 && *p >= '0' && *p <= '9') num[n++] = *p++; }
	num[n] = 0;
	return strtod(num, NULL);
}
static bool percent; // le dernier terme etait un pourcentage
static double postfix(void) {
	double v = atom();
	for (;;) {
		if (eat("²")) v *= v;
		else if (eat("!")) { if (v < 0 || v != floor(v) || v > 170) { failed = v <= 170; return v > 170 ? INFINITY : 0; } double r = 1; for (int i = 2; i <= v; i++) r *= i; v = r; }
		else if (eat("%")) { v /= 100; percent = true; }
		else return v;
	}
}
static double unary(void) {
	if (*p == '-') { p++; return -unary(); }
	if (*p == '+') { p++; return unary(); }
	double v = postfix();
	if (eat("^")) v = pow(v, unary());
	return v;
}
static double product(void) {
	percent = false;
	double v = unary();
	while (!failed) {
		int o = eat("×") ? 1 : eat("÷") ? 2 : eat("mod") ? 3 : *p == '(' || *p == 'e' || !strncmp(p, "π", 2) || !strncmp(p, "√", 3) ? 1 : 0;
		if (!o) break;
		double r = unary();
		percent = false;
		v = o == 1 ? v * r : o == 2 ? v / r : fmod(v, r);
	}
	return v;
}
static double sum(void) {
	if (flat && !depth) {
		double v = unary();
		while (!failed) {
			int o = eat("+") ? 1 : eat("-") ? 2 : eat("×") ? 3 : eat("÷") ? 4 : 0;
			if (!o) break;
			percent = false;
			double r = unary();
			if (percent && o <= 2) r *= v; // 200 + 10 % = 220
			v = o == 1 ? v + r : o == 2 ? v - r : o == 3 ? v * r : v / r;
		}
		return v;
	}
	double v = product();
	while (!failed && (*p == '+' || *p == '-')) { char o = *p++; double r = product(); if (percent) r *= v; v = o == '+' ? v + r : v - r; }
	return v;
}
static bool evaluate(const char *s, double *out) {
	failed = false; depth = 0; p = s; flat = mode == M_STD;
	double v = sum();
	if (*p) failed = true;
	bool ok = !failed;
	failed = false;
	*out = v;
	return ok;
}
// --- programmeur : entiers sur 64, 32, 16 ou 8 bits --------------------------------------
static uint64_t trim_bits(uint64_t v) { return bits == 64 ? v : v & ((1ull << bits) - 1); }
static int64_t as_signed(uint64_t v) { v = trim_bits(v); return bits < 64 && v >> (bits - 1) ? (int64_t)(v | ~((1ull << bits) - 1)) : (int64_t)v; }
static uint64_t por(void);
static uint64_t patom(void) {
	if (*p == '-') { p++; return 0 - patom(); }
	if (eat("NOT ")) return ~patom();
	if (eat("(")) { if (++depth > 40) { failed = true; return 0; } uint64_t v = por(); depth--; if (*p == ')') p++; else if (*p) failed = true; return v; }
	uint64_t v = 0;
	int n = 0;
	for (;; p++, n++) {
		int c = *p >= '0' && *p <= '9' ? *p - '0' : *p >= 'A' && *p <= 'F' ? *p - 'A' + 10 : 99;
		if (c >= base) break;
		v = v * base + c;
	}
	if (!n) failed = true;
	return v;
}
static int prec(const char **len) {
	static const struct { const char *t; int pr; } ops[] = {{" OR ", 1}, {" XOR ", 2}, {" AND ", 3}, {" << ", 4}, {" >> ", 4}, {"+", 5}, {"-", 5}, {"×", 6}, {"÷", 6}, {" mod ", 6}};
	for (int i = 0; i < 10; i++) if (!strncmp(p, ops[i].t, strlen(ops[i].t))) { *len = ops[i].t; return i; }
	return -1;
}
static uint64_t pbin(int min) {
	static const int pr[] = {1, 2, 3, 4, 4, 5, 5, 6, 6, 6};
	uint64_t v = patom();
	const char *t;
	for (int o; !failed && (o = prec(&t)) >= 0 && pr[o] >= min;) {
		p += strlen(t);
		uint64_t r = pbin(pr[o] + 1);
		int64_t a = as_signed(v), b = as_signed(r);
		if ((o == 8 || o == 9) && !b) { failed = true; return 0; }
		v = o == 0 ? v | r : o == 1 ? v ^ r : o == 2 ? v & r : o == 3 ? (r < 64 ? v << r : 0) : o == 4 ? (uint64_t)(a >> (r < 63 ? r : 63)) : o == 5 ? v + r : o == 6 ? v - r : o == 7 ? v * r :
			b == -1 ? (o == 8 ? 0 - v : 0) : (uint64_t)(o == 8 ? a / b : a % b);
		v = trim_bits(v);
	}
	return trim_bits(v);
}
static uint64_t por(void) { return pbin(1); }
static bool peval(const char *s, uint64_t *out) {
	failed = false; depth = 0; p = s;
	uint64_t v = por();
	if (*p) failed = true;
	bool ok = !failed;
	failed = false;
	*out = v;
	return ok;
}
static void pformat(char *o, size_t n, uint64_t v, int b) {
	v = trim_bits(v);
	if (b == 10) { snprintf(o, n, "%lld", (long long)as_signed(v)); return; }
	char t[72];
	int k = 71;
	t[k] = 0;
	do t[--k] = "0123456789ABCDEF"[v % b]; while (v /= b);
	snprintf(o, n, "%s", t + k);
}
static void number(char *o, size_t n, double v) { // sans le bruit des derniers chiffres
	snprintf(o, n, "%.14g", v == 0 ? 0 : v);
	for (char *c = o; *c; c++) if (*c == 'e') *c = 'E';
}
static void shown(char *o, size_t n, const char *s) { // virgule francaise
	snprintf(o, n, "%s", s);
	for (char *c = o; *c; c++) if (*c == '.') *c = ',';
}

// --- saisie ------------------------------------------------------------------------------
static void add(const char *k) {
	bool op = strchr("+-%^!", k[0]) || !strcmp(k, "×") || !strcmp(k, "÷") || !strcmp(k, "²") || !strcmp(k, "mod") || (k[0] == ' ');
	if (fresh && !op) expr[0] = 0;
	fresh = failed = false;
	size_t n = strlen(expr);
	// Un operateur en remplace un autre ; « - » reste possible comme signe.
	if ((!strcmp(k, "+") || !strcmp(k, "×") || !strcmp(k, "÷"))) {
		while (n && (expr[n - 1] == '+' || expr[n - 1] == '-')) expr[--n] = 0;
		if (n >= 2 && (!strcmp(expr + n - 2, "×") || !strcmp(expr + n - 2, "÷"))) expr[n -= 2] = 0;
	}
	if (n + strlen(k) < 120) strcat(expr, k);
}
static void equal(void) {
	if (!expr[0] || mode >= M_CONV) return;
	int open_ = 0; // les parentheses oubliees sont fermees, comme sous Windows
	for (const char *c = expr; *c; c++) open_ += *c == '(' ? 1 : *c == ')' ? -1 : 0;
	for (size_t n = strlen(expr); open_ > 0 && n + 1 < sizeof expr; open_--) expr[n++] = ')', expr[n] = 0;
	char a[220], r[80];
	if (mode == M_PROG) {
		uint64_t v;
		if (!peval(expr, &v)) { snprintf(last, sizeof last, "Calcul impossible"); failed = true; return; }
		pformat(r, sizeof r, v, base);
	} else {
		double v;
		if (!evaluate(expr, &v)) { snprintf(last, sizeof last, "Calcul incomplet"); failed = true; return; }
		if (!isfinite(v)) { snprintf(last, sizeof last, "%s", isnan(v) ? "Entrée non valide" : "Division par zéro ou nombre trop grand"); failed = true; return; }
		number(r, sizeof r, v);
	}
	shown(a, sizeof a, expr);
	snprintf(last, sizeof last, "%s =", a);
	snprintf(expr, sizeof expr, "%s", r);
	fresh = true; failed = false;
	if (nh == NH) { memmove(past, past + 1, sizeof past - sizeof *past); memmove(res, res + 1, sizeof res - sizeof *res); nh--; }
	snprintf(past[nh], sizeof *past, "%s", last);
	snprintf(res[nh++], sizeof *res, "%.47s", r);
}
// Debut du dernier terme : un nombre, une parenthese et sa fonction, leurs suites ² ! %.
static int operand(void) {
	int i = strlen(expr);
	for (;;) {
		if (i >= 2 && !strncmp(expr + i - 2, "²", 2)) i -= 2;
		else if (i && (expr[i - 1] == '!' || expr[i - 1] == '%')) i--;
		else break;
	}
	if (i && expr[i - 1] == ')') {
		int d = 0;
		while (i) { i--; if (expr[i] == ')') d++; else if (expr[i] == '(' && !--d) break; }
		while (i && (islower((unsigned char)expr[i - 1]))) i--;
		if (i >= 3 && !strncmp(expr + i - 3, "√", 3)) i -= 3;
	} else if (i >= 2 && !strncmp(expr + i - 2, "π", 2)) i -= 2;
	else if (i && expr[i - 1] == 'e') i--;
	else {
		while (i && (isxdigit((unsigned char)expr[i - 1]) || expr[i - 1] == '.' || ((expr[i - 1] == '+' || expr[i - 1] == '-') && i >= 2 && expr[i - 2] == 'E'))) i -= expr[i - 1] == '+' || expr[i - 1] == '-' ? 2 : 1;
	}
	if (i && expr[i - 1] == '-' && (i == 1 || strchr("+-(^", expr[i - 2]) || (i >= 3 && (!strncmp(expr + i - 3, "×", 2) || !strncmp(expr + i - 3, "÷", 2))))) i--;
	return i;
}
static void wrap_last(const char *before, const char *after) { // √, 1/x, x², +/-
	int i = operand();
	if (!expr[i]) { if (strcmp(before, "")) add(before); return; }
	char t[400];
	snprintf(t, sizeof t, "%.*s%s%s%s", i, expr, before, expr + i, after);
	if (strlen(t) < 120) strcpy(expr, t);
	fresh = failed = false;
}
static void negate(void) {
	int i = operand();
	if (!expr[i]) { add("-"); return; }
	if (expr[i] == '-') memmove(expr + i, expr + i + 1, strlen(expr + i));
	else if (strlen(expr) < 120) { memmove(expr + i + 1, expr + i, strlen(expr + i) + 1); expr[i] = '-'; }
	fresh = failed = false;
}
static void erase(void) {
	if (fresh) { fresh = false; last[0] = 0; return; }
	failed = false;
	size_t n = strlen(expr);
	if (!n) return;
	if (expr[n - 1] == ' ') { n--; while (n && expr[n - 1] != ' ') n--; if (n) n--; } // « AND »
	else if (expr[n - 1] == '(') { n--; while (n && islower((unsigned char)expr[n - 1])) n--; if (n >= 3 && !strncmp(expr + n - 3, "√", 3)) n -= 3; }
	else if (n >= 3 && !strcmp(expr + n - 3, "mod")) n -= 3;
	else { while (n && (expr[n - 1] & 0xc0) == 0x80) n--; n--; }
	expr[n] = 0;
}
static void clear_entry(void) { if (fresh) { expr[0] = last[0] = 0; } else expr[operand()] = 0; fresh = failed = false; }

// --- conversions : un facteur vers l'unite de base ----------------------------------------
typedef struct { const char *name; double k, z; } Unit; // base = valeur * k + z
static const Unit u_len[] = {{"Mètres", 1, 0}, {"Kilomètres", 1000, 0}, {"Centimètres", .01, 0}, {"Millimètres", .001, 0}, {"Miles", 1609.344, 0}, {"Yards", .9144, 0}, {"Pieds", .3048, 0}, {"Pouces", .0254, 0}, {"Milles marins", 1852, 0}};
static const Unit u_mass[] = {{"Kilogrammes", 1, 0}, {"Grammes", .001, 0}, {"Tonnes", 1000, 0}, {"Milligrammes", 1e-6, 0}, {"Livres", .45359237, 0}, {"Onces", .028349523125, 0}};
static const Unit u_temp[] = {{"Celsius", 1, 273.15}, {"Fahrenheit", 5. / 9, 273.15 - 160. / 9}, {"Kelvin", 1, 0}};
static const Unit u_vol[] = {{"Litres", 1, 0}, {"Millilitres", .001, 0}, {"Mètres cubes", 1000, 0}, {"Gallons (US)", 3.785411784, 0}, {"Gallons (RU)", 4.54609, 0}, {"Tasses (US)", .2365882365, 0}, {"Cuillères à soupe", .015, 0}, {"Cuillères à café", .005, 0}};
static const Unit u_area[] = {{"Mètres carrés", 1, 0}, {"Kilomètres carrés", 1e6, 0}, {"Centimètres carrés", 1e-4, 0}, {"Hectares", 1e4, 0}, {"Ares", 100, 0}, {"Acres", 4046.8564224, 0}, {"Pieds carrés", .09290304, 0}};
static const Unit u_speed[] = {{"Kilomètres par heure", 1 / 3.6, 0}, {"Mètres par seconde", 1, 0}, {"Miles par heure", .44704, 0}, {"Nœuds", 1852 / 3600., 0}};
static const Unit u_time[] = {{"Minutes", 60, 0}, {"Secondes", 1, 0}, {"Millisecondes", .001, 0}, {"Heures", 3600, 0}, {"Jours", 86400, 0}, {"Semaines", 604800, 0}, {"Années", 31557600, 0}};
static const Unit u_data[] = {{"Gigaoctets", 1e9, 0}, {"Mégaoctets", 1e6, 0}, {"Kilooctets", 1e3, 0}, {"Octets", 1, 0}, {"Téraoctets", 1e12, 0}, {"Gibioctets", 1073741824, 0}, {"Mébioctets", 1048576, 0}, {"Bits", .125, 0}, {"Mégabits", 125000, 0}};
#define U(n, t) {n, t, sizeof t / sizeof *t}
static const struct { const char *name; const Unit *u; int n; } kinds[] = {U("Longueur", u_len), U("Poids et masse", u_mass), U("Température", u_temp), U("Volume", u_vol), U("Surface", u_area), U("Vitesse", u_speed), U("Temps", u_time), U("Données", u_data)};
#define NKIND 8
static const char *mode_name(int m) { return m == M_STD ? "Standard" : m == M_SCI ? "Scientifique" : m == M_PROG ? "Programmeur" : kinds[m - M_CONV].name; }
static void set_mode(int m) {
	if ((m >= M_CONV) != (mode >= M_CONV) || (m == M_PROG) != (mode == M_PROG) || m >= M_CONV) { expr[0] = last[0] = 0; fresh = failed = false; }
	mode = m; inv = false; unit_a = 0; unit_b = 1; panel = false;
}

// --- clavier a l'ecran --------------------------------------------------------------------
static const char *const k_std[] = {"%", "CE", "C", "⌫", "1/x", "x²", "√x", "÷", "7", "8", "9", "×", "4", "5", "6", "-", "1", "2", "3", "+", "+/-", "0", ",", "="};
static const char *const k_sci[] = {"deg", "sin", "cos", "tan", "⌫", "inv", "π", "e", "CE", "C", "x²", "1/x", "|x|", "exp", "mod", "√x", "(", ")", "n!", "÷",
	"x^y", "7", "8", "9", "×", "10^x", "4", "5", "6", "-", "log", "1", "2", "3", "+", "ln", "+/-", "0", ",", "="};
static const char *const k_prog[] = {"A", "<<", ">>", "C", "⌫", "B", "(", ")", "mod", "÷", "C_", "7", "8", "9", "×", "D", "4", "5", "6", "-", "E", "1", "2", "3", "+", "F", "+/-", "0", "NOT", "=", "AND", "OR", "XOR", "size", "CE"};
static const char *const k_conv[] = {"CE", "C", "⌫", "7", "8", "9", "4", "5", "6", "1", "2", "3", "+/-", "0", ","};
static const char *const *keys(int *n, int *cols) {
	if (mode == M_STD) { *n = 24; *cols = 4; return k_std; }
	if (mode == M_SCI) { *n = 40; *cols = 5; return k_sci; }
	if (mode == M_PROG) { *n = 35; *cols = 5; return k_prog; }
	*n = 15; *cols = 3; return k_conv;
}
static bool enabled(const char *k) { // chiffres hors de la base
	if (mode == M_PROG && !strcmp(k, "C_")) return base == 16;
	if (mode != M_PROG || k[1]) return true;
	int c = *k >= '0' && *k <= '9' ? *k - '0' : *k >= 'A' && *k <= 'F' ? *k - 'A' + 10 : -1;
	if (!strcmp(k, "C")) return true;
	return c < 0 || c < base;
}
static const char *label(const char *k) {
	if (!strcmp(k, "C_")) return "C"; // le chiffre hexadecimal C
	if (!strcmp(k, "deg")) return rad ? "RAD" : "DEG";
	if (!strcmp(k, "inv")) return "2nde";
	if (inv && !strcmp(k, "sin")) return "asin";
	if (inv && !strcmp(k, "cos")) return "acos";
	if (inv && !strcmp(k, "tan")) return "atan";
	if (!strcmp(k, "size")) return bits == 64 ? "QWORD" : bits == 32 ? "DWORD" : bits == 16 ? "WORD" : "BYTE";
	return k;
}
static void press(const char *k) {
	if (!enabled(k)) return;
	bool hex_c = !strcmp(k, "C_");
	if (!strcmp(k, "C")) { expr[0] = last[0] = 0; failed = fresh = false; }
	else if (!strcmp(k, "CE")) clear_entry();
	else if (!strcmp(k, "⌫")) erase();
	else if (!strcmp(k, "=")) equal();
	else if (!strcmp(k, "+/-")) negate();
	else if (!strcmp(k, "1/x")) wrap_last("1÷(", ")");
	else if (!strcmp(k, "√x")) wrap_last("√(", ")");
	else if (!strcmp(k, "|x|")) wrap_last("abs(", ")");
	else if (!strcmp(k, "exp") || !strcmp(k, "ln") || !strcmp(k, "log")) { char f[8]; snprintf(f, sizeof f, "%s(", k); wrap_last(f, ")"); }
	else if (!strcmp(k, "sin") || !strcmp(k, "cos") || !strcmp(k, "tan")) { char f[8]; snprintf(f, sizeof f, "%s%s(", inv ? "a" : "", k); wrap_last(f, ")"); }
	else if (!strcmp(k, "10^x")) add("10^");
	else if (!strcmp(k, "x²")) add("²");
	else if (!strcmp(k, "n!")) add("!");
	else if (!strcmp(k, "x^y")) add("^");
	else if (!strcmp(k, ",")) { int i = operand(); if (!strchr(expr + i, '.') || fresh) { if (fresh || !expr[0] || !isdigit((unsigned char)expr[strlen(expr) - 1])) add("0"); add("."); } }
	else if (!strcmp(k, "deg")) rad = !rad;
	else if (!strcmp(k, "inv")) inv = !inv;
	else if (!strcmp(k, "size")) { bits = bits == 8 ? 64 : bits / 2; }
	else if (!strcmp(k, "<<") || !strcmp(k, ">>") || !strcmp(k, "AND") || !strcmp(k, "OR") || !strcmp(k, "XOR")) { char f[8]; snprintf(f, sizeof f, " %s ", k); add(f); }
	else if (!strcmp(k, "mod")) add(mode == M_PROG ? " mod " : "mod");
	else if (!strcmp(k, "NOT")) wrap_last("NOT ", "");
	else add(hex_c ? "C" : k);
}
static double current(void) { // la valeur affichee, pour la memoire et les conversions
	double v = 0;
	if (mode == M_PROG) { uint64_t u; return peval(expr, &u) ? (double)as_signed(u) : 0; }
	return expr[0] && evaluate(expr, &v) && isfinite(v) ? v : 0;
}
static void memory(int what) { // MC MR M+ M- MS
	if (what == 0) { has_mem = false; mem = 0; }
	else if (what == 1) { if (has_mem) { char b[48]; number(b, sizeof b, mem); if (fresh) expr[0] = 0; fresh = false; int i = operand(); expr[i] = 0; strncat(expr, b, 40); } }
	else if (expr[0]) { double v = current(); mem = what == 2 ? mem + v : what == 3 ? mem - v : v; has_mem = true; fresh = true; }
}

// --- dessin ------------------------------------------------------------------------------
static void key_draw(Rect k, const char *s, int i, bool on) {
	bool eq = !strcmp(s, "="), digit = (s[0] >= '0' && s[0] <= '9' && !s[1]) || !strcmp(s, ",") || !strcmp(s, "+/-") || (mode == M_PROG && !s[1] && s[0] >= 'A' && s[0] <= 'F') || !strcmp(s, "C_");
	if (mode == M_PROG && !strcmp(s, "C")) digit = false;
	bool h = on && ui_zone(k, Z_KEY, i);
	fill_round(k, 5, C_ALL, eq ? T.accent : digit ? T.raised : T.panel);
	stroke_round(k, 5, T.edge);
	if (!strcmp(s, "inv") && inv) fill_round(k, 5, C_ALL, T.line);
	if (h) fill_round(k, 5, C_ALL, T.soft);
	if (on && ui_pressed(k, Z_KEY, i)) fill_round(k, 5, C_ALL, T.line);
	int size = k.h < 30 ? 13 : k.w < 56 ? 14 : 17;
	Color c = eq ? T.on_accent : on ? T.text : T.line;
	if (!strcmp(s, "⌫")) { int x = k.x + k.w / 2, y = k.y + k.h / 2; line(x - 11, y, x - 5, y - 6, 1.3f, c); line(x - 11, y, x - 5, y + 6, 1.3f, c); line(x - 5, y - 6, x + 10, y - 6, 1.3f, c); line(x - 5, y + 6, x + 10, y + 6, 1.3f, c); line(x + 10, y - 6, x + 10, y + 6, 1.3f, c); line(x - 1, y - 3, x + 5, y + 3, 1.3f, c); line(x + 5, y - 3, x - 1, y + 3, 1.3f, c); return; }
	while (size > 10 && text_w(F_REG, size, label(s)) > k.w - 4) size--; // « QWORD » dans une touche etroite
	text(k, CENTER, digit ? F_BOLD : F_REG, size, c, label(s));
}
static void draw_history(Rect r, bool over) {
	if (over) { ui_zone(r, Z_PANEL, 0); fill(r, T.surface); }
	text(rect(r.x + 12, r.y + 8, r.w - 24, 24), LEFT, F_BOLD, 14, T.text, "Historique");
	int y = r.y + 40;
	for (int i = nh - 1; i >= 0 && y + 46 < r.y + r.h - 40; i--, y += 48) {
		Rect l = rect(r.x + 8, y, r.w - 16, 46);
		if (ui_zone(l, Z_HIST, i)) fill_round(l, 5, C_ALL, T.hover);
		char b[64];
		shown(b, sizeof b, res[i]);
		text(rect(l.x + 6, y + 2, l.w - 12, 20), RIGHT, F_REG, 12, T.dim, past[i]);
		text(rect(l.x + 6, y + 20, l.w - 12, 24), RIGHT, F_BOLD, 17, T.text, b);
	}
	if (!nh) text(rect(r.x + 12, r.y + 40, r.w - 24, 24), LEFT, F_REG, 13, T.dim, "Aucun calcul pour l'instant.");
	else ui_button(r.x + 12, r.y + r.h - 40, "Effacer", B_GHOST, true, Z_CLEARH, 0);
}
static void big_value(Rect r, const char *s, int max) {
	int size = max;
	while (size > 16 && text_w(F_BOLD, size, s) > r.w) size -= 3;
	Rect old = gfx_clip(r);
	text_at(F_BOLD, size, r.x + r.w - text_w(F_BOLD, size, s), r.y + (r.h + size * 3 / 4) / 2, failed ? T.danger : T.text, s);
	gfx_unclip(old);
}
static void draw(Win *w, Rect r) {
	(void)w;
	fill_round(r, 8, C_BL | C_BR, T.surface);
	side = r.w >= 560 && mode < M_PROG ? 240 : 0;
	Rect m = rect(r.x + 8, r.y + 6, r.w - 16 - side, r.h - 14);
	Rect nav = rect(m.x, m.y, 34, 32);
	if (ui_zone(nav, Z_NAV, 0)) fill_round(nav, 5, C_ALL, T.hover);
	for (int i = 0; i < 3; i++) fill(rect(nav.x + 9, nav.y + 10 + i * 5, 16, 2), T.text);
	text(rect(m.x + 44, m.y, m.w - 120, 32), LEFT, F_BOLD, 18, T.text, mode_name(mode));
	if (mode < M_PROG && !side) {
		Rect h = rect(m.x + m.w - 34, m.y, 34, 32);
		if (ui_zone(h, Z_SIDE, 0) || panel) fill_round(h, 5, C_ALL, T.hover);
		ring(h.x + 17, h.y + 16, 8, 1.4f, T.text);
		line(h.x + 17, h.y + 12, h.x + 17, h.y + 16, 1.4f, T.text); line(h.x + 17, h.y + 16, h.x + 20, h.y + 18, 1.4f, T.text);
	}
	int y = m.y + 36, n, cols;
	const char *const *k = keys(&n, &cols);
	int rows = (n + cols - 1) / cols, gap = 3;
	char s[220];
	if (mode >= M_CONV) { // deux champs, deux unites
		const Unit *u = kinds[mode - M_CONV].u;
		double v = current(), o = (v * u[unit_a].k + u[unit_a].z - u[unit_b].z) / u[unit_b].k;
		char out[48];
		number(out, sizeof out, fabs(o) < 1e-9 ? 0 : o);
		int each = iclamp((r.h - 260) / 2, 58, 92);
		for (int i = 0; i < 2; i++, y += each) {
			shown(s, sizeof s, i ? out : expr[0] ? expr : "0");
			big_value(rect(m.x + 8, y, m.w - 16, each - 32), s, i ? 28 : 34);
			const char *un = u[i ? unit_b : unit_a].name;
			Rect b = rect(m.x + 6, y + each - 32, text_w(F_REG, 14, un) + 40, 28);
			fill_round(b, 5, C_ALL, ui_zone(b, Z_UNIT, i) ? T.hover : T.panel);
			text(rect(b.x + 10, b.y, b.w, b.h), LEFT, F_REG, 14, T.text, un);
			icon(I_DOWN, b.x + b.w - 14, b.y + 14, 10, T.dim);
		}
		y += 6;
	} else {
		int disp = iclamp((r.h - 300) / 3, mode == M_PROG ? 62 : 70, 120);
		shown(s, sizeof s, last);
		text(rect(m.x + 8, y, m.w - 16, 20), RIGHT, F_REG, 13, failed ? T.danger : T.dim, s);
		shown(s, sizeof s, expr[0] ? expr : "0");
		big_value(rect(m.x + 8, y + 20, m.w - 16, disp - 20), s, mode == M_PROG ? 30 : 40);
		y += disp;
		if (mode == M_PROG) { // la meme valeur dans les quatre bases
			static const char *const names[] = {"HEX", "DEC", "OCT", "BIN"};
			static const int b[] = {16, 10, 8, 2};
			uint64_t v = 0;
			bool ok = !expr[0] || peval(expr, &v);
			int lh = r.h < 600 ? 20 : 24;
			for (int i = 0; i < 4; i++, y += lh) {
				Rect l = rect(m.x, y, m.w, lh);
				bool h = ui_zone(l, Z_BASE, b[i]);
				if (h) fill_round(l, 4, C_ALL, T.hover);
				if (base == b[i]) fill_round(rect(l.x + 1, y + 3, 3, lh - 6), 1, C_ALL, T.accent);
				text(rect(l.x + 12, y, 40, lh), LEFT, base == b[i] ? F_BOLD : F_REG, 12, T.text, names[i]);
				char t[72] = "";
				if (ok) pformat(t, sizeof t, v, b[i]);
				text(rect(l.x + 56, y, l.w - 62, lh), LEFT, F_MONO, 12, T.text, t);
			}
			y += 6;
		} else {
			static const char *const mm[] = {"MC", "MR", "M+", "M-", "MS"};
			int mw = m.w / 5;
			for (int i = 0; i < 5; i++) {
				Rect l = rect(m.x + i * mw, y, mw - gap, 26);
				bool on = i >= 2 || has_mem, h = on && ui_zone(l, Z_MEM, i);
				if (h) fill_round(l, 4, C_ALL, T.hover);
				text(l, CENTER, F_BOLD, 12, on ? T.text : T.line, mm[i]);
			}
			y += 30;
		}
	}
	int cw = (m.w - (cols - 1) * gap) / cols, ch = (m.y + m.h - y - (rows - 1) * gap) / rows;
	for (int i = 0; i < n; i++) {
		Rect c = rect(m.x + i % cols * (cw + gap), y + i / cols * (ch + gap), cw, ch);
		key_draw(c, k[i], i, enabled(k[i]));
	}
	if (side) { fill(rect(r.x + r.w - side - 4, r.y + 8, 1, r.h - 16), T.line); draw_history(rect(r.x + r.w - side, r.y, side, r.h), false); }
	else if (panel) draw_history(rect(r.x, r.y + 44, r.w, r.h - 44), true);
	menu_draw(&menu, r, Z_MENU);
}
static void action(Win *w, int id, int arg) {
	int n, cols;
	const char *const *k = keys(&n, &cols);
	if (id == Z_KEY && arg < n) press(k[arg]);
	else if (id == Z_MEM) memory(arg);
	else if (id == Z_BASE) { uint64_t v; if (expr[0] && peval(expr, &v)) { base = arg; pformat(expr, sizeof expr, v, base); fresh = true; } else { base = arg; expr[0] = 0; } }
	else if (id == Z_HIST && arg < nh) { if (mode == M_PROG) return; if (fresh) expr[0] = 0; fresh = failed = false; int i = operand(); expr[i] = 0; strncat(expr, res[arg], 47); panel = false; }
	else if (id == Z_CLEARH) nh = 0;
	else if (id == Z_SIDE) panel = !panel;
	else if (id == Z_NAV) {
		Rect r = wm_content(w);
		menu_open(&menu, r.x + 8, r.y + 42);
		for (int i = 0; i < M_CONV + NKIND; i++) { if (i == M_CONV) menu_add(&menu, NULL, 0, false); menu_add(&menu, mode_name(i), i + 1, true); }
	} else if (id == Z_UNIT) {
		Rect r = wm_content(w);
		menu_open(&menu, r.x + 16, r.y + 80);
		for (int i = 0; i < kinds[mode - M_CONV].n; i++) menu_add(&menu, kinds[mode - M_CONV].u[i].name, (arg ? 200 : 100) + i, true);
	} else if (id == Z_MENU) {
		int c = menu_pick(&menu, arg);
		if (c >= 200) unit_b = c - 200; else if (c >= 100) unit_a = c - 100; else if (c) set_mode(c - 1);
	}
}
static void paste(void) { // garde ce qui ressemble a un calcul
	for (const char *s = clip_get(); *s && *s != '\n';) {
		uint32_t c = utf8_next(&s);
		char b[5] = {0};
		if (mode == M_PROG && c < 128 && isxdigit((int)c)) { b[0] = toupper((int)c); if (enabled(b)) add(b); }
		else if (c == '*') add("×"); else if (c == '/') add("÷"); else if (c == '.' || c == ',') add(".");
		else if (c == 0xd7 || c == 0xf7 || (c < 128 && strchr("0123456789()+-%^", (int)c))) { utf8_put(b, c); add(b); }
	}
}
static bool key(Win *w, Key k) {
	char c[5] = {0};
	bool ctrl = k.mods & M_CTRL, alt = k.mods & M_ALT;
	uint32_t s = lower_sym(k.sym);
	if (menu.on) { int m = menu_key(&menu, k); if (m >= 200) unit_b = m - 200; else if (m >= 100) unit_a = m - 100; else if (m > 0) set_mode(m - 1); wm_damage(w->r); return true; }
	if (alt && k.code >= 2 && k.code <= 4) set_mode(k.code - 2); // Alt+1, 2, 3
	else if (ctrl && s == XKB_KEY_c) { char b[220]; shown(b, sizeof b, expr); clip_set(b, strlen(b)); }
	else if (ctrl && s == XKB_KEY_v) paste();
	else if (ctrl && s == XKB_KEY_h) panel = !panel;
	else if (ctrl && s == XKB_KEY_l) memory(0);
	else if (ctrl && s == XKB_KEY_r) memory(1);
	else if (ctrl && s == XKB_KEY_p) memory(2);
	else if (ctrl && s == XKB_KEY_q) memory(3);
	else if (ctrl && s == XKB_KEY_m) memory(4);
	else if (ctrl || alt) return false;
	else if (s == XKB_KEY_Return || s == XKB_KEY_KP_Enter || k.cp == '=') equal();
	else if (s == XKB_KEY_Escape) { if (panel) panel = false; else press("C"); }
	else if (s == XKB_KEY_Delete) clear_entry();
	else if (s == XKB_KEY_BackSpace) erase();
	else if (s == XKB_KEY_F9 && mode == M_SCI) negate();
	else if (k.cp >= '0' && k.cp <= '9') { c[0] = k.cp; if (enabled(c)) add(c); }
	else if (mode == M_PROG && k.cp < 128 && k.cp && strchr("abcdefABCDEF", (int)k.cp)) { c[0] = toupper((int)k.cp); if (enabled(c)) add(c); }
	else if (mode >= M_CONV) { if (k.cp == '.' || k.cp == ',') press(","); else if (k.cp == '-') negate(); else return false; }
	else if (k.cp == '*') add("×"); else if (k.cp == '/') add("÷");
	else if ((k.cp == '.' || k.cp == ',') && mode != M_PROG) press(",");
	else if (k.cp == '+' || k.cp == '-' || k.cp == '(' || k.cp == ')') { c[0] = k.cp; add(c); }
	else if (mode != M_PROG && (k.cp == '%' || k.cp == '^' || k.cp == '!')) { c[0] = k.cp; add(c); }
	else if (mode == M_PROG && k.cp == '%') add(" mod ");
	else if (mode == M_PROG && k.cp == '&') add(" AND "); else if (mode == M_PROG && k.cp == '|') add(" OR ");
	else return false;
	wm_damage(w->r);
	return true;
}
const App app_calculatrice = {.img = "calculatrice", .name = "Calculatrice", .words = "calcul nombres conversion unites programmeur scientifique", .icon = I_CALC, .tile = 0xffc2504a,
	.w = 360, .h = 560, .min_w = 300, .min_h = 460, .draw = draw, .action = action, .key = key};
