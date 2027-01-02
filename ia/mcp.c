// beretos-mcp [lecture] : acces natif d'une IA a BeretOS, par le protocole MCP (JSON-RPC, une ligne par message).
//
// Lance par SSH, donc aucun port ouvert, aucun mot de passe et rien en memoire quand personne ne s'en sert :
//   claude mcp add beretos -- ssh root@<adresse> beretos-mcp
// "lecture" retire les outils qui modifient la machine. Pour l'imposer a une cle, dans authorized_keys :
//   command="beretos-mcp lecture",restrict ssh-ed25519 AAAA... ia
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

// SQLite est deja dans le systeme pour Podman : ses fonctions JSON evitent un analyseur maison.
typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt sqlite3_stmt;
int sqlite3_open_v2(const char *, sqlite3 **, int, const char *);
int sqlite3_prepare_v2(sqlite3 *, const char *, int, sqlite3_stmt **, const char **);
int sqlite3_bind_text(sqlite3_stmt *, int, const char *, int, void (*)(void *));
int sqlite3_step(sqlite3_stmt *);
int sqlite3_finalize(sqlite3_stmt *);
const unsigned char *sqlite3_column_text(sqlite3_stmt *, int);
enum { ROW = 100, RW = 2, CREATE = 4 };

#define SORTIE_MAX 60000 // octets rendus a l'IA ; au-dela, le debut et la fin sont gardes
static sqlite3 *db;
static int lecture;

static const char OUTILS_LECTURE[] =
"{\"name\":\"etat\",\"description\":\"Etat de la machine : version, demarrage, reseau, stockage, temperatures, memoire, conteneurs.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}},\"annotations\":{\"readOnlyHint\":true}},"
"{\"name\":\"conteneurs\",\"description\":\"Liste les conteneurs, avec leur etat, leur sante, leurs ports et leur consommation.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}},\"annotations\":{\"readOnlyHint\":true}},"
"{\"name\":\"journal\",\"description\":\"Dernieres lignes du journal d'un conteneur, ou du systeme si aucun nom n'est donne.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"conteneur\":{\"type\":\"string\"},\"lignes\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":2000,\"default\":100}}},\"annotations\":{\"readOnlyHint\":true}}";
static const char OUTILS_COMPLET[] =
",{\"name\":\"conteneur\",\"description\":\"Agit sur un conteneur existant.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"start\",\"stop\",\"restart\",\"pause\",\"unpause\",\"rm\"]},\"nom\":{\"type\":\"string\"}},\"required\":[\"action\",\"nom\"]},\"annotations\":{\"destructiveHint\":true}},"
"{\"name\":\"executer\",\"description\":\"Execute une commande sh en root sur BeretOS et rend sa sortie. docker et podman sont disponibles ; /data est le seul dossier garde au redemarrage.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"commande\":{\"type\":\"string\"},\"delai\":{\"type\":\"integer\",\"description\":\"secondes, 60 par defaut\",\"minimum\":1,\"maximum\":3600}},\"required\":[\"commande\"]},\"annotations\":{\"destructiveHint\":true}}";

// Execute une requete a un resultat ; la chaine rendue est a liberer, NULL si vide.
static char *json(const char *sql, const char *a, const char *b, const char *c) {
	sqlite3_stmt *s = NULL;
	const char *v[] = {a, b, c};
	char *r = NULL;
	if (sqlite3_prepare_v2(db, sql, -1, &s, NULL)) return NULL;
	for (int i = 0; i < 3; i++)
		if (v[i]) sqlite3_bind_text(s, i + 1, v[i], -1, NULL);
	if (sqlite3_step(s) == ROW) {
		const char *t = (const char *)sqlite3_column_text(s, 0);
		if (t) r = strdup(t);
	}
	sqlite3_finalize(s);
	return r;
}
static void repondre(char *ligne) {
	if (ligne) { fputs(ligne, stdout); fputc('\n', stdout); fflush(stdout); }
	free(ligne);
}
static void erreur(const char *id, const char *code, const char *texte) {
	repondre(json("SELECT json_object('jsonrpc','2.0','id',json(?1),'error',json_object('code',CAST(?2 AS INT),'message',?3))", id, code, texte));
}

// Remplace ce qui n'est pas de l'UTF-8 correct, et les octets nuls.
static void nettoyer(char *s, size_t n) {
	unsigned char *u = (unsigned char *)s;
	for (size_t i = 0; i < n;) {
		int k = u[i] < 0x80 ? 1 : u[i] >= 0xc2 && u[i] < 0xe0 ? 2 : (u[i] & 0xf0) == 0xe0 ? 3 : u[i] >= 0xf0 && u[i] < 0xf5 ? 4 : 0, bon = k && i + k <= n && u[i];
		for (int j = 1; bon && j < k; j++) bon = (u[i + j] & 0xc0) == 0x80;
		if (bon && k == 3 && ((u[i] == 0xe0 && u[i + 1] < 0xa0) || (u[i] == 0xed && u[i + 1] > 0x9f))) bon = 0;
		if (bon && k == 4 && ((u[i] == 0xf0 && u[i + 1] < 0x90) || (u[i] == 0xf4 && u[i + 1] > 0x8f))) bon = 0;
		if (bon) i += k;
		else u[i++] = '?';
	}
}

static double horloge(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

// Lance argv, rend le texte (a liberer) et le code dans *code (-1 : delai depasse).
static char *lancer(char *const argv[], int delai, int *code) {
	int t[2];
	char *debut = malloc(SORTIE_MAX + 200), *fin = malloc(SORTIE_MAX / 2);
	size_t n = 0, total = 0, moitie = SORTIE_MAX / 2, f = 0;
	if (!debut || !fin || pipe2(t, O_CLOEXEC)) exit(1);
	pid_t p = fork();
	if (!p) {
		setpgid(0, 0);
		int z = open("/dev/null", O_RDONLY);
		dup2(z, 0); dup2(t[1], 1); dup2(t[1], 2);
		execvp(argv[0], argv);
		_exit(127);
	}
	setpgid(p, p);
	close(t[1]);
	double limite = horloge() + delai;
	int depasse = 0, st = 0, mort = 0;
	for (char b[8192];;) {
		double reste = limite - horloge();
		if (reste <= 0) { depasse = !mort; break; }
		struct pollfd q = {t[0], POLLIN, 0};
		int e = poll(&q, 1, reste > 0.2 ? 200 : (int)(reste * 1000) + 1);
		if (e < 0 && errno != EINTR) break;
		if (e <= 0) { // une tache laissee en fond peut garder la sortie ouverte : on n'attend que la commande
			if (mort) break;
			if (waitpid(p, &st, WNOHANG) == p) mort = 1;
			continue;
		}
		ssize_t l = read(t[0], b, sizeof b);
		if (l <= 0) break;
		for (ssize_t i = 0; i < l; i++, total++)
			if (n < moitie) debut[n++] = b[i];
			else { fin[f % moitie] = b[i]; f++; }
	}
	if (depasse) kill(-p, SIGKILL);
	close(t[0]);
	if (!mort) waitpid(p, &st, 0);
	size_t garde = f < moitie ? f : moitie;
	if (f > moitie) n += sprintf(debut + n, "\n[... %zu octets omis ...]\n", f - moitie);
	for (size_t i = 0; i < garde; i++) debut[n++] = fin[(f - garde + i) % moitie];
	free(fin);
	nettoyer(debut, n);
	debut[n] = 0;
	*code = depasse ? -1 : WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
	return debut;
}

static int nom_valide(const char *s) {
	return s && *s && *s != '-' && *s != '.' && strlen(s) < 256 && strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == strlen(s);
}

static void outil(const char *id, const char *msg) {
	char *nom = json("SELECT json_extract(?1,'$.params.name')", msg, NULL, NULL), *texte = NULL;
	char *a = NULL, *b = NULL;
	int code = 0, connu = 1;
	if (!nom) nom = strdup("");
	if (!strcmp(nom, "etat")) {
		char *v[] = {"beretos-info", NULL};
		texte = lancer(v, 30, &code);
	} else if (!strcmp(nom, "conteneurs")) {
		char *v[] = {"sh", "-c", "podman ps -a --format '{{.Names}} | {{.Image}} | {{.Status}} | {{.Ports}}'; echo; podman stats --no-stream --format '{{.Name}} : CPU {{.CPUPerc}}, memoire {{.MemUsage}}'", NULL};
		texte = lancer(v, 30, &code);
	} else if (!strcmp(nom, "journal")) {
		a = json("SELECT json_extract(?1,'$.params.arguments.conteneur')", msg, NULL, NULL);
		b = json("SELECT CAST(min(2000,max(1,coalesce(json_extract(?1,'$.params.arguments.lignes'),100))) AS INT)", msg, NULL, NULL);
		char *c[] = {"podman", "logs", "--tail", b, a, NULL}, *s[] = {"tail", "-n", b, "/var/log/messages", NULL};
		if (a && !nom_valide(a)) { texte = strdup("Nom de conteneur invalide."); code = 2; }
		else if (!b) { texte = strdup("Nombre de lignes invalide."); code = 2; }
		else texte = lancer(a ? c : s, 30, &code);
	} else if (!lecture && !strcmp(nom, "conteneur")) {
		a = json("SELECT json_extract(?1,'$.params.arguments.action')", msg, NULL, NULL);
		b = json("SELECT json_extract(?1,'$.params.arguments.nom')", msg, NULL, NULL);
		static const char *permis[] = {"start", "stop", "restart", "pause", "unpause", "rm"};
		int bon = 0;
		for (int i = 0; a && i < 6; i++) bon |= !strcmp(a, permis[i]);
		char *v[] = {"podman", a, b, NULL};
		if (!bon || !nom_valide(b)) { texte = strdup("Action ou nom de conteneur invalide."); code = 2; }
		else texte = lancer(v, 60, &code);
	} else if (!lecture && !strcmp(nom, "executer")) {
		a = json("SELECT json_extract(?1,'$.params.arguments.commande')", msg, NULL, NULL);
		b = json("SELECT CAST(min(3600,max(1,coalesce(json_extract(?1,'$.params.arguments.delai'),60))) AS INT)", msg, NULL, NULL);
		char *v[] = {"sh", "-c", a, NULL};
		if (!a) { texte = strdup("Il manque la commande."); code = 2; }
		else texte = lancer(v, b ? atoi(b) : 60, &code);
	} else connu = 0;
	if (!connu) erreur(id, "-32602", "Outil inconnu, ou interdit en mode lecture");
	else {
		size_t l = strlen(texte);
		char *plein = malloc(l + 80);
		strcpy(plein, texte);
		if (code == -1) strcpy(plein + l, "\n[arrete : delai depasse]");
		else if (code) sprintf(plein + l, "\n[code %d]", code);
		else if (!l) strcpy(plein, "[aucune sortie]");
		repondre(json("SELECT json_object('jsonrpc','2.0','id',json(?1),'result',json_object('content',json_array(json_object('type','text','text',?2)),'isError',json(?3)))",
			id, plein, code ? "true" : "false"));
		free(plein);
	}
	free(nom); free(a); free(b); free(texte);
}

int main(int argc, char **argv) {
	lecture = argc > 1 && !strcmp(argv[1], "lecture");
	if (argc > 2 || (argc == 2 && !lecture)) { fputs("usage : beretos-mcp [lecture]\n", stderr); return 2; }
	const char *reglages = getenv("BERETOS_OPTIONS");
	FILE *f = fopen(reglages ? reglages : "/data/beretos/options", "r"); // beretos-options ia oui|lecture|non
	char ligne[256];
	while (f && fgets(ligne, sizeof ligne, f)) {
		ligne[strcspn(ligne, "\n")] = 0;
		if (!strcmp(ligne, "ia=non")) { fputs("AI access is off: beretos config ai-access full\n", stderr); return 1; }
		if (!strcmp(ligne, "ia=lecture")) lecture = 1;
	}
	if (f) fclose(f);
	if (sqlite3_open_v2(":memory:", &db, RW | CREATE, NULL)) return 1;
	signal(SIGPIPE, SIG_IGN);
	char *l = NULL;
	size_t cap = 0;
	for (ssize_t n; (n = getline(&l, &cap, stdin)) > 0;) {
		char *ok = json("SELECT json_valid(?1) AND json_type(?1)='object'", l, NULL, NULL);
		if (!ok || strcmp(ok, "1")) { free(ok); erreur("null", "-32700", "JSON invalide"); continue; }
		free(ok);
		char *id = json("SELECT ?1 -> '$.id'", l, NULL, NULL), *m = json("SELECT json_extract(?1,'$.method')", l, NULL, NULL);
		if (!id || !m) ; // notification : rien a repondre
		else if (!strcmp(m, "initialize"))
			repondre(json("SELECT json_object('jsonrpc','2.0','id',json(?1),'result',json_object('protocolVersion',coalesce(json_extract(?2,'$.params.protocolVersion'),'2025-06-18'),"
				"'capabilities',json('{\"tools\":{}}'),'serverInfo',json_object('name','beretos','version','1'),'instructions',?3))", id, l,
				"BeretOS : systeme charge en memoire. Seul /data survit a un redemarrage ; /usr est en lecture seule. docker et podman sont la meme commande."));
		else if (!strcmp(m, "ping")) repondre(json("SELECT json_object('jsonrpc','2.0','id',json(?1),'result',json('{}'))", id, NULL, NULL));
		else if (!strcmp(m, "tools/list")) {
			char *o = NULL;
			if (asprintf(&o, "{\"tools\":[%s%s]}", OUTILS_LECTURE, lecture ? "" : OUTILS_COMPLET) < 0) return 1;
			repondre(json("SELECT json_object('jsonrpc','2.0','id',json(?1),'result',json(?2))", id, o, NULL));
			free(o);
		} else if (!strcmp(m, "tools/call")) outil(id, l);
		else erreur(id, "-32601", "Methode inconnue");
		free(id); free(m);
	}
	return 0;
}
