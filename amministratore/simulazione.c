/* Prova il vero codice di GXFPAuth.c con un servizio, una console e un macOS finti.
 * Password finta "segreta"; nessuna finestra, nessuna regola toccata. */
#define SIMULAZIONE
#define WAIT_READY 2
#define WAIT_FINGER 1
#include <stdio.h>
#include <pthread.h>
#include <signal.h>
static char SOCK[104];
#define GXFPD_SOCK SOCK
struct console;
static int console_user(struct console *); static int is_admin(const char *); static int session_of(int, unsigned *); static char *pw_load(const char *);
typedef int avviso_t; static avviso_t avviso_apri(const char *, const char *); static void avviso_cambia(avviso_t, const char *, const char *);
static int avviso_premuto(avviso_t); static void avviso_chiudi(avviso_t);
#include "GXFPAuth.c"
static struct console C; static int utente_c, admin_, asid_, premi, haavviso, haspw, blocca_dopo, aperti, chiusi, cambi; static unsigned uid_; static char testo[1300];
static int console_user(struct console *c) { *c = C; return utente_c; }
static int is_admin(const char *u) { (void)u; return admin_; }
static int session_of(int p, unsigned *u) { (void)p; *u = uid_; return asid_; }
static char *pw_load(const char *u) { (void)u; return haspw ? strdup("segreta") : NULL; }
static avviso_t avviso_apri(const char *c, const char *s) { (void)s; strlcpy(testo, c, sizeof(testo)); if (!haavviso) return 0; aperti++; return 1; }
static void avviso_cambia(avviso_t n, const char *c, const char *s) { (void)n;(void)c;(void)s; cambi++; }
static int avviso_premuto(avviso_t n) { (void)n; return premi; }
static void avviso_chiudi(avviso_t n) { (void)n; chiusi++; }
static const char *copione; static char richiesta[128]; static int ls, richieste;
static void *serv(void *x) { (void)x; for (;;) { int f = accept(ls, 0, 0); if (f < 0) return 0; richieste++; memset(richiesta, 0, 128); read(f, richiesta, 127);
	for (const char *p = copione; *p;) { const char *e = strchr(p, '\n'); if (*p == '~') usleep(3500000); else if (*p == '!') C.locked = 1; else write(f, p, (size_t)(e - p + 1)); p = e + 1; usleep(30000); }
	shutdown(f, SHUT_WR); usleep(20000); close(f); } }
static AuthorizationResult ris; static int nris, disatt; static char cu[64], cp[64]; static AuthorizationContextFlags fl; static const char *path;
static OSStatus sr(AuthorizationEngineRef e, AuthorizationResult r) { (void)e; ris = r; nris++; return 0; }
static OSStatus dd(AuthorizationEngineRef e) { (void)e; disatt++; return 0; }
static OSStatus sc(AuthorizationEngineRef e, AuthorizationString k, AuthorizationContextFlags f, const AuthorizationValue *v) { (void)e; fl = f; strlcpy(!strcmp(k, "username") ? cu : cp, v->data, 64); return 0; }
static OSStatus gh(AuthorizationEngineRef e, AuthorizationString k, const AuthorizationValue **o) { static AuthorizationValue v; static int pid = 4242; (void)e;
	if (!strcmp(k, "client-path")) { v.data = (void *)path; v.length = strlen(path); } else if (!strcmp(k, "creator-pid")) { v.data = &pid; v.length = 4; }
	else if (!strcmp(k, "authorize-right")) { v.data = "system.preferences"; v.length = 18; } else return -1; *o = &v; return 0; }
static const AuthorizationCallbacks CB = { .version = kAuthorizationCallbacksVersion, .SetResult = sr, .DidDeactivate = dd, .SetContextValue = sc, .GetHintValue = gh };
static AuthorizationPluginRef P; static const AuthorizationPluginInterface *I; static int err;
static void std(void) { C = (struct console){ "tizio", 501, 100, 0 }; utente_c = admin_ = haavviso = haspw = 1; asid_ = 100; uid_ = 501; premi = 0; path = "/Applications/Foo.app/Contents/MacOS/foo"; aperti = chiusi = cambi = nris = richieste = 0; cu[0] = cp[0] = 0; }
static void via(const char *id) { AuthorizationMechanismRef m; I->MechanismCreate(P, 0, id, &m); I->MechanismInvoke(m); I->MechanismDeactivate(m); I->MechanismDestroy(m); }
static void t(const char *n, int c) { int g = c && nris == 1 && aperti == chiusi && (ris == kAuthorizationResultAllow || (!cp[0] && !cu[0])); printf("%s  %s\n", g ? "OK    " : "ERRORE", n); err += !g; }
#define NO (ris == kAuthorizationResultDeny)
int main(int ac, char **av) {
	struct sockaddr_un a = { .sun_family = AF_UNIX }; pthread_t th; (void)ac; signal(SIGPIPE, SIG_IGN); setvbuf(stdout, NULL, _IOLBF, 0);
	strlcpy(SOCK, av[1], sizeof(SOCK)); strlcpy(a.sun_path, SOCK, sizeof(a.sun_path)); unlink(SOCK); ls = socket(AF_UNIX, SOCK_STREAM, 0); bind(ls, (void *)&a, sizeof(a)); listen(ls, 4); pthread_create(&th, 0, serv, 0);
	AuthorizationPluginCreate(&CB, &P, &I);
	std(); via("prova"); t("controllo di caricamento", ris == kAuthorizationResultAllow && !richieste);
	std(); via("altro"); t("meccanismo sconosciuto: password", NO);
	std(); copione = "READY\nMATCH\n"; via("impronta"); t("dito giusto: accettato", ris == kAuthorizationResultAllow && !strcmp(cu, "tizio") && !strcmp(cp, "segreta") && !strcmp(richiesta, "VERIFY tizio 1\n") && !strcmp(testo, "“Foo”"));
	std(); copione = "READY\nRETRY\nMATCH\n"; via("impronta"); t("secondo tentativo giusto: accettato", ris == kAuthorizationResultAllow && cambi == 1);
	std(); copione = "READY\nRETRY\nRETRY\nRETRY\nNOMATCH\n"; via("impronta"); t("3 dita sbagliate: password", NO);
	std(); copione = "READY\nTIMEOUT\n"; via("impronta"); t("nessun dito: password", NO);
	std(); copione = "LOCKOUT\n"; via("impronta"); t("impronta sospesa: password subito, senza avviso", NO && !aperti);
	std(); copione = "ERROR sensor\n"; via("impronta"); t("sensore assente: password, senza avviso", NO && !aperti);
	std(); copione = "MATCH\n"; via("impronta"); t("risposta fuori ordine: respinta", NO);
	std(); copione = "READY\n"; via("impronta"); t("servizio che si interrompe: password", NO);
	std(); copione = "READY\n~\nMATCH\n"; premi = 1; via("impronta"); t("pulsante Usa la password", NO && aperti == 1); sleep(4);
	std(); copione = "READY\n!\nMATCH\n"; via("impronta"); t("schermo bloccato nel frattempo: respinto", NO);
	std(); haavviso = 0; copione = "READY\nMATCH\n"; via("impronta"); t("avviso non disponibile: password", NO);
	std(); haspw = 0; via("impronta"); t("password non salvata: password", NO);
	std(); C.locked = 1; via("impronta"); t("schermo bloccato: il lettore non viene usato", NO && !richieste);
	std(); utente_c = 0; via("impronta"); t("nessuno al Mac: password", NO && !richieste);
	std(); admin_ = 0; via("impronta"); t("utente non amministratore: password", NO && !richieste);
	std(); asid_ = 7; via("impronta"); t("richiesta da SSH: password", NO && !richieste);
	std(); asid_ = -1; via("impronta"); t("richiedente sconosciuto: password", NO && !richieste);
	std(); path = "/System/Library/PrivateFrameworks/AppStoreDaemon.framework/Support/appstoreagent"; via("impronta"); t("App Store in secondo piano: nessun avviso", NO && !richieste);
	std(); path = "/Users/tizio/Downloads/Impostazioni.app/Contents/MacOS/x"; copione = "READY\nMATCH\n"; via("impronta"); t("programma fuori posto: percorso mostrato", strstr(testo, "/Users/tizio/Downloads/") != NULL);
	std(); copione = "~\nREADY\nMATCH\n"; { time_t z = time(0); via("impronta"); t("servizio occupato: non resta appeso", NO && time(0) - z <= 4); }
	sleep(4); close(ls); unlink(SOCK); std(); { time_t z = time(0); via("impronta"); t("servizio spento: password subito", NO && time(0) - z <= 1); }
	printf(err ? "\n%d PROVE FALLITE\n" : "\nTUTTE LE PROVE SUPERATE\n", err); return err != 0; }
