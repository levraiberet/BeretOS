// Types de fichiers : nom, icone, avec quoi les ouvrir ; fichiers recents.
#include "app_fichiers.h"

static const FType types[] = {
	{"png", "Image", I_CAMERA, "f-image", O_VIEW},
	{"jpg", "Image", I_CAMERA, "f-image", O_VIEW},
	{"jpeg", "Image", I_CAMERA, "f-image", O_VIEW},
	{"gif", "Image", I_CAMERA, "f-image", O_WEB},
	{"webp", "Image", I_CAMERA, "f-image", O_WEB},
	{"svg", "Image", I_CAMERA, "f-image", O_WEB},
	{"bmp", "Image", I_CAMERA, "f-image", O_WEB},
	{"ico", "Image", I_CAMERA, "f-image", O_WEB},
	{"avif", "Image", I_CAMERA, "f-image", O_WEB},
	{"apng", "Image", I_CAMERA, "f-image", O_WEB},
	{"jfif", "Image", I_CAMERA, "f-image", O_WEB},
	{"tif", "Image", I_CAMERA, "f-image", O_GIMP},
	{"tiff", "Image", I_CAMERA, "f-image", O_GIMP},
	{"psd", "Image", I_CAMERA, "f-image", O_GIMP},
	{"xcf", "Image", I_CAMERA, "f-image", O_GIMP},
	{"tga", "Image", I_CAMERA, "f-image", O_GIMP},
	{"heic", "Image", I_CAMERA, "f-image", O_GIMP},
	{"heif", "Image", I_CAMERA, "f-image", O_GIMP},
	{"pdf", "Document PDF", I_LOG, "f-pdf", O_WEB},
	{"html", "Page web", I_GLOBE, "f-web", O_WEB},
	{"htm", "Page web", I_GLOBE, "f-web", O_WEB},
	{"mht", "Page web", I_GLOBE, "f-web", O_WEB},
	{"xhtml", "Page web", I_GLOBE, "f-web", O_WEB},
	{"url", "Raccourci Internet", I_GLOBE, "f-web", O_URL},
	{"doc", "Document Word", I_FILE, "f-word", O_OFFICE},
	{"docx", "Document Word", I_FILE, "f-word", O_OFFICE},
	{"docm", "Document Word", I_FILE, "f-word", O_OFFICE},
	{"dot", "Document Word", I_FILE, "f-word", O_OFFICE},
	{"dotx", "Document Word", I_FILE, "f-word", O_OFFICE},
	{"rtf", "Document Word", I_FILE, "f-word", O_OFFICE},
	{"odt", "Document Word", I_FILE, "f-word", O_OFFICE},
	{"wps", "Document Word", I_FILE, "f-word", O_OFFICE},
	{"xls", "Classeur Excel", I_FILE, "f-excel", O_OFFICE},
	{"xlsx", "Classeur Excel", I_FILE, "f-excel", O_OFFICE},
	{"xlsm", "Classeur Excel", I_FILE, "f-excel", O_OFFICE},
	{"xlsb", "Classeur Excel", I_FILE, "f-excel", O_OFFICE},
	{"ods", "Classeur Excel", I_FILE, "f-excel", O_OFFICE},
	{"ppt", "Présentation PowerPoint", I_FILE, "f-ppt", O_OFFICE},
	{"pptx", "Présentation PowerPoint", I_FILE, "f-ppt", O_OFFICE},
	{"pps", "Présentation PowerPoint", I_FILE, "f-ppt", O_OFFICE},
	{"ppsx", "Présentation PowerPoint", I_FILE, "f-ppt", O_OFFICE},
	{"odp", "Présentation PowerPoint", I_FILE, "f-ppt", O_OFFICE},
	{"mp4", "Vidéo", I_APP, "f-video", O_WEB},
	{"webm", "Vidéo", I_APP, "f-video", O_WEB},
	{"m4v", "Vidéo", I_APP, "f-video", O_WEB},
	{"mkv", "Vidéo", I_APP, "f-video", O_VLC},
	{"avi", "Vidéo", I_APP, "f-video", O_VLC},
	{"wmv", "Vidéo", I_APP, "f-video", O_VLC},
	{"mov", "Vidéo", I_APP, "f-video", O_VLC},
	{"flv", "Vidéo", I_APP, "f-video", O_VLC},
	{"mpg", "Vidéo", I_APP, "f-video", O_VLC},
	{"mpeg", "Vidéo", I_APP, "f-video", O_VLC},
	{"3gp", "Vidéo", I_APP, "f-video", O_VLC},
	{"ts", "TypeScript", I_CODE, "f-code", O_TEXT},
	{"vob", "Vidéo", I_APP, "f-video", O_VLC},
	{"m2ts", "Vidéo", I_APP, "f-video", O_VLC},
	{"mp3", "Son", I_SOUND, "f-son", O_WEB},
	{"ogg", "Son", I_SOUND, "f-son", O_WEB},
	{"opus", "Son", I_SOUND, "f-son", O_WEB},
	{"flac", "Son", I_SOUND, "f-son", O_WEB},
	{"wav", "Son", I_SOUND, "f-son", O_WEB},
	{"m4a", "Son", I_SOUND, "f-son", O_WEB},
	{"oga", "Son", I_SOUND, "f-son", O_WEB},
	{"aac", "Son", I_SOUND, "f-son", O_WEB},
	{"wma", "Son", I_SOUND, "f-son", O_VLC},
	{"aiff", "Son", I_SOUND, "f-son", O_VLC},
	{"mid", "Son", I_SOUND, "f-son", O_VLC},
	{"ape", "Son", I_SOUND, "f-son", O_VLC},
	{"amr", "Son", I_SOUND, "f-son", O_VLC},
	{"m3u", "Son", I_SOUND, "f-son", O_VLC},
	{"m3u8", "Son", I_SOUND, "f-son", O_VLC},
	{"pls", "Son", I_SOUND, "f-son", O_VLC},
	{"zip", "Archive", I_BOX, "f-archive", O_ARCH},
	{"tar", "Archive", I_BOX, "f-archive", O_ARCH},
	{"gz", "Archive", I_BOX, "f-archive", O_ARCH},
	{"xz", "Archive", I_BOX, "f-archive", O_ARCH},
	{"zst", "Archive", I_BOX, "f-archive", O_ARCH},
	{"bz2", "Archive", I_BOX, "f-archive", O_ARCH},
	{"tgz", "Archive", I_BOX, "f-archive", O_ARCH},
	{"tbz2", "Archive", I_BOX, "f-archive", O_ARCH},
	{"txz", "Archive", I_BOX, "f-archive", O_ARCH},
	{"7z", "Archive", I_BOX, "f-archive", O_ARCH},
	{"rar", "Archive", I_BOX, "f-archive", O_ARCH},
	{"cab", "Archive", I_BOX, "f-archive", O_ARCH},
	{"iso", "Archive", I_BOX, "f-archive", O_ARCH},
	{"jar", "Archive", I_BOX, "f-archive", O_ARCH},
	{"arj", "Archive", I_BOX, "f-archive", O_ARCH},
	{"lzh", "Archive", I_BOX, "f-archive", O_ARCH},
	{"wim", "Archive", I_BOX, "f-archive", O_ARCH},
	{"exe", "Programme Windows", I_APP, "appli", O_EXE},
	{"msi", "Installeur Windows", I_APP, "magasin", O_EXE},
	{"lnk", "Raccourci", I_APP, "appli", O_LNK},
	{"dll", "Composant Windows", I_TUNE, "f-inconnu", O_AUTO},
	{"sys", "Composant Windows", I_TUNE, "f-inconnu", O_AUTO},
	{"ocx", "Composant Windows", I_TUNE, "f-inconnu", O_AUTO},
	{"c", "Source C", I_CODE, "f-code", O_TEXT},
	{"h", "En-tête C", I_CODE, "f-code", O_TEXT},
	{"cpp", "Source C++", I_CODE, "f-code", O_TEXT},
	{"cs", "Source C#", I_CODE, "f-code", O_TEXT},
	{"py", "Script Python", I_CODE, "f-code", O_TEXT},
	{"js", "Script JavaScript", I_CODE, "f-code", O_TEXT},
	{"rs", "Source Rust", I_CODE, "f-code", O_TEXT},
	{"go", "Source Go", I_CODE, "f-code", O_TEXT},
	{"java", "Source Java", I_CODE, "f-code", O_TEXT},
	{"css", "Feuille de style", I_CODE, "f-code", O_TEXT},
	{"php", "Script PHP", I_CODE, "f-code", O_TEXT},
	{"sql", "Requêtes SQL", I_CODE, "f-code", O_TEXT},
	{"json", "JSON", I_CODE, "f-code", O_TEXT},
	{"xml", "XML", I_CODE, "f-code", O_TEXT},
	{"sh", "Script shell", I_TERM, "f-code", O_TEXT},
	{"bat", "Script Windows", I_TERM, "f-code", O_TEXT},
	{"cmd", "Script Windows", I_TERM, "f-code", O_TEXT},
	{"ps1", "Script Windows", I_TERM, "f-code", O_TEXT},
	{"vbs", "Script Windows", I_TERM, "f-code", O_TEXT},
	{"reg", "Registre Windows", I_TUNE, "f-code", O_TEXT},
	{"ini", "Réglages", I_TUNE, "f-code", O_TEXT},
	{"inf", "Réglages", I_TUNE, "f-code", O_TEXT},
	{"conf", "Réglages", I_TUNE, "f-code", O_TEXT},
	{"cfg", "Réglages", I_TUNE, "f-code", O_TEXT},
	{"yml", "Réglages", I_TUNE, "f-code", O_TEXT},
	{"yaml", "Réglages", I_TUNE, "f-code", O_TEXT},
	{"toml", "Réglages", I_TUNE, "f-code", O_TEXT},
	{"txt", "Texte", I_FILE, "f-texte", O_TEXT},
	{"nfo", "Texte", I_FILE, "f-texte", O_TEXT},
	{"srt", "Texte", I_FILE, "f-texte", O_TEXT},
	{"csv", "Tableau CSV", I_FILE, "f-excel", O_TEXT},
	{"md", "Markdown", I_FILE, "f-texte", O_TEXT},
	{"log", "Journal", I_LOG, "f-texte", O_TEXT},
};
int ftype(const char *name) {
	const char *d = strrchr(name, '.');
	if (!d || d == name) return -1;
	for (size_t i = 0; i < sizeof types / sizeof *types; i++) if (!strcasecmp(d + 1, types[i].ext)) return i;
	return -1;
}
const FType *ftype_at(int i) { return i >= 0 ? &types[i] : NULL; }
const char *fichiers_pic(const char *name, bool dir) { int t = dir ? -1 : ftype(name); return dir ? "f-dossier" : t >= 0 ? types[t].pic : "f-inconnu"; }
const char *folder_pic(const char *p) {
	static const char *const d[][2] = {{"/data/Bureau", "f-bureau"}, {"/data/Téléchargements", "f-telech"}, {"/data/Documents", "f-docs"}, {"/data/Images", "f-images"}, {"/data/Musique", "f-musique"}, {"/data/Vidéos", "f-videos"}, {"/data/captures", "f-image"}};
	for (size_t i = 0; i < sizeof d / sizeof *d; i++) if (!strcmp(p, d[i][0])) return d[i][1];
	return "f-dossier";
}
const char *open_name(int how) {
	static const char *const n[] = {"Application par défaut", "Bloc-notes", "Photos", "Firefox", "LibreOffice", "VLC", "GIMP", "Extraire", "Firefox", "Programme Windows", "Programme Windows", "VS Code"};
	return n[how];
}

static void browse(const char *p) {
	const char *const a[] = {"atelier", "firefox", p, NULL};
	job_run(a, NULL, 0);
	toast(I_GLOBE, "Ouverture dans Firefox", path_base(p));
}
// Derniers fichiers ouverts, un chemin par ligne, le plus recent d'abord (menu Demarrer et Accueil).
#define RECENT_FILE "/data/beretos/recents"
#define KEEP 24
// La liste relue et nettoyee : « //data » n'a qu'une barre, un fichier n'y figure qu'une fois. Lignes separees par '\n'.
void recents_read(char *b, size_t size) {
	read_file(RECENT_FILE, b, size);
	char *o = b;
	for (char *l = b, *next; *l; l = next) {
		char *end = l + strcspn(l, "\n");
		next = end + (*end == '\n');
		char *w = o;
		for (char *i = l; i < end; i++) if (*i != '/' || i + 1 == end || i[1] != '/') *w++ = *i;
		size_t n = w - o;
		bool seen = false;
		for (char *q = b; q < o && !seen; q = strchr(q, '\n') + 1) seen = !strncmp(q, o, n) && q[n] == '\n';
		if (n && !seen) { o = w; *o++ = '\n'; }
	}
	*o = 0;
}
static void recent_add(const char *path) {
	static char old[KEEP * 1025];
	char p[PATH_MAX], *o = p;
	for (const char *i = path; *i && o < p + sizeof p - 1; i++) if (*i != '/' || i[1] != '/') *o++ = *i;
	*o = 0;
	if (strchr(p, '\n') || !strncmp(p, "/tmp/", 5) || strlen(p) > 1000) return;
	recents_read(old, sizeof old);
	FILE *f = fopen(RECENT_FILE, "we");
	if (!f) return;
	fchmod(fileno(f), 0600);
	fprintf(f, "%s\n", p);
	int k = 1;
	for (char *l = strtok(old, "\n"); l && k < KEEP; l = strtok(NULL, "\n")) if (strcmp(l, p) && l[0] == '/') { fprintf(f, "%s\n", l); k++; }
	fclose(f);
}
int fichiers_recents(char out[RECENTS][1024]) {
	static char b[KEEP * 1025];
	int k = 0;
	recents_read(b, sizeof b);
	for (char *l = strtok(b, "\n"); l && k < RECENTS; l = strtok(NULL, "\n")) if (l[0] == '/' && !access(l, F_OK)) snprintf(out[k++], 1024, "%s", l);
	return k;
}
static void lnk_done(char *out, int status, int arg) {
	(void)arg;
	const char *w = strstr(out, "passerelle : ");
	if (status) toast(I_APP, "Raccourci non ouvert", w ? w + 13 : "Ce raccourci ne vise pas un programme de ce BeretOS.");
}
const char *open_path(const char *p, int how) {
	char b[4096];
	int t = ftype(path_base(p));
	bool media = how == O_AUTO; // aucune application demandee
	if (how == O_AUTO && t >= 0) how = types[t].open;
	struct stat s;
	if (stat(p, &s)) return strerror(errno);
	if (!S_ISREG(s.st_mode)) return "Ce n'est pas un fichier ordinaire."; // un tube bloquerait tout
	if (media && lecteur_type(path_base(p))) { recent_add(p); lecteur_open(p); return NULL; } // sons et videos : le Lecteur multimedia
	FILE *f = fopen(p, "re");
	if (!f) return strerror(errno);
	size_t k = fread(b, 1, sizeof b - 1, f);
	fclose(f);
	b[k] = 0;
	bool wide16 = k > 1 && (!memcmp(b, "\xff\xfe", 2) || !memcmp(b, "\xfe\xff", 2)), bin = memchr(b, 0, k) && !wide16;
	if (how == O_AUTO) { // sans extension connue : les premiers octets decident
		if (!memcmp(b, "MZ", 2) && strcasecmp(path_base(p) + imax(0, (int)strlen(path_base(p)) - 4), ".dll")) how = t < 0 ? O_EXE : O_AUTO;
		else if (!memcmp(b, "%PDF", 4)) how = O_WEB;
		else if (!memcmp(b, "\x89PNG", 4) || !memcmp(b, "\xff\xd8\xff", 3) || !memcmp(b, "GIF8", 4)) how = O_WEB;
		else if (!memcmp(b, "PK\3\4", 4) || !memcmp(b, "Rar!", 4) || !memcmp(b, "7z\xbc\xaf", 4) || !memcmp(b, "\x1f\x8b", 2)) how = O_ARCH;
		else if (!bin) how = O_TEXT;
	}
	if (how == O_TEXT && bin) return "Aucune application pour ce type de fichier.";
	if (how == O_AUTO) return "Ce composant sert à des programmes : il ne s'ouvre pas.";
	if (how != O_EXE) recent_add(p);
	switch (how) {
	case O_TEXT: editor_open(p); break;
	case O_VIEW: viewer_open(p); break;
	case O_WEB: browse(p); break;
	case O_OFFICE: magasin_document("libreoffice", p); break;
	case O_VLC: magasin_document("vlc", p); break;
	case O_GIMP: magasin_document("gimp", p); break;
	case O_CODE: { const char *const a[] = {"atelier", "magasin", "lancer", "vscode", p, NULL}; job_run(a, NULL, 0); break; }
	case O_ARCH: {
		char dir[PATH_MAX], *one = (char *)p;
		if (zip_name(p)) { fichiers_dir(p); break; } // comme Windows : il s'ouvre comme un dossier
		snprintf(dir, sizeof dir, "%s", p);
		char *d = strrchr(dir, '.');
		if (d) *d = 0;
		if ((d = strrchr(dir, '.')) && !strcasecmp(d, ".tar")) *d = 0;
		if (!ops_start(OP_EXTRACT, &one, 1, dir)) return "Une opération est en cours. Réessayez ensuite.";
		toast(I_ARCHIVE, "Extraction en cours", path_base(p));
		break;
	}
	case O_EXE: magasin_windows(p); break;
	case O_LNK: { const char *const a[] = {"/usr/bin/passerelle", p, NULL}; job_run(a, lnk_done, 0); break; }
	case O_URL: { // seulement une vraie adresse web
		char *u = strcasestr(b, "\nURL=");
		if (!u) return "Ce raccourci n'a pas d'adresse.";
		u += 5; u[strcspn(u, "\r\n")] = 0;
		if (strncasecmp(u, "http://", 7) && strncasecmp(u, "https://", 8)) return "Ce raccourci ne mène pas à une page web.";
		browse(u);
		break;
	}
	}
	return NULL;
}
void fichiers_open(const char *p) {
	struct stat st;
	if (!strcmp(p, TRASH_F)) { fichiers_dir(p); return; }
	if (stat(p, &st) && !zip_split(p, NULL, NULL)) { toast(I_FOLDER, "Fichier introuvable", path_base(p)); return; }
	if (zip_split(p, NULL, NULL) || S_ISDIR(st.st_mode)) { fichiers_dir(p); return; }
	const char *why = open_path(p, O_AUTO);
	if (why) toast(I_FILE, path_base(p), why);
}
