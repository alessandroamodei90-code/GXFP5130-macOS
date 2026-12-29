/*
 * GXFPAuth — impronta (GXFP5130) per le richieste di amministratore di macOS.
 * Struttura ricavata dal plugin di RidgeKey (MIT, (c) 2026 Konstantinos (labrouss)); vedi LICENZE.txt.
 *
 * E' un componente di autorizzazione caricato da macOS (authorizationhost, come root) per le regole
 * modificate da amministratore.sh:   k-of-n 1, rule = [ (is-root), local.gxfp.impronta, <regola originale> ]
 *   local.gxfp.impronta = [ GXFPAuth:impronta,privileged , builtin:authenticate,privileged ], tries 1
 *
 *   impronta   chiede a gxfpd (lo stesso canale di sudo) di riconoscere l'utente alla console, che deve
 *              essere amministratore. Se riconosciuto, passa nome e password salvata a macOS, che la
 *              verifica da se'. In ogni altro caso risponde "Deny": macOS prosegue con la regola
 *              originale, cioe' la normale finestra della password. Non puo' mai bloccare la password.
 *   prova      sempre "Allow": serve solo a controllare che macOS carichi il componente.
 *
 * Il blocco dopo 5 dita sbagliate vale anche qui, perche' lo gestisce gxfpd.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <Security/AuthorizationPlugin.h>
#include <Security/AuthorizationTags.h>
#include <Security/Security.h>
#include <bsm/libbsm.h>
#include <grp.h>
#include <libproc.h>
#include <mach/mach.h>
#include <os/log.h>
#include <poll.h>
#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifndef GXFPD_SOCK
#define GXFPD_SOCK	"/var/run/gxfpd.sock"
#endif
#ifndef WAIT_READY
#define WAIT_READY	8	/* s: servizio occupato o sensore assente -> password */
#endif
#ifndef WAIT_FINGER
#define WAIT_FINGER	20	/* s concessi da gxfpd per il dito */
#endif
#define KC_SERVICE	"gxfp-unlock"
#define KC_SYSTEM	"/Library/Keychains/System.keychain"
#define ICONA		"/Applications/Impronta.app/Contents/Resources/Impronta.icns"

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

static os_log_t L;

struct console { char name[64]; uid_t uid; int asid, locked; };

#ifndef SIMULAZIONE
/* L'utente davanti al Mac. 0 = nessuno. */
static int console_user(struct console *c)
{
	io_registry_entry_t root = IORegistryGetRootEntry(kIOMainPortDefault);
	CFArrayRef a = IORegistryEntryCreateCFProperty(root, CFSTR("IOConsoleUsers"), NULL, 0);
	int ok = 0;

	for (CFIndex i = 0; a && CFGetTypeID(a) == CFArrayGetTypeID() && i < CFArrayGetCount(a); i++) {
		CFDictionaryRef d = CFArrayGetValueAtIndex(a, i);
		CFBooleanRef oc = CFDictionaryGetValue(d, CFSTR("kCGSSessionOnConsoleKey"));
		CFBooleanRef l = CFDictionaryGetValue(d, CFSTR("CGSSessionScreenIsLocked"));
		CFNumberRef u = CFDictionaryGetValue(d, CFSTR("kCGSSessionUserIDKey"));
		CFNumberRef s = CFDictionaryGetValue(d, CFSTR("kCGSSessionAuditIDKey"));
		int uid = 0, asid = 0;
		struct passwd *p;

		if (!oc || !CFBooleanGetValue(oc) || !u || !s ||
		    !CFNumberGetValue(u, kCFNumberIntType, &uid) || !CFNumberGetValue(s, kCFNumberIntType, &asid))
			continue;
		p = uid >= 500 ? getpwuid((uid_t)uid) : NULL;
		if (!p)
			continue;
		strlcpy(c->name, p->pw_name, sizeof(c->name));
		c->uid = (uid_t)uid;
		c->asid = asid;
		c->locked = l && CFBooleanGetValue(l);
		ok = 1;
		break;
	}
	if (a) CFRelease(a);
	return ok;
}

static int is_admin(const char *user)
{
	struct passwd *p = getpwnam(user);
	struct group *g = getgrnam("admin");
	int gr[256], n = 256;

	if (!p || !g)
		return 0;
	if (getgrouplist(user, (int)p->pw_gid, gr, &n) < 0)
		n = 256;
	for (int i = 0; i < n; i++)
		if (gr[i] == (int)g->gr_gid)
			return 1;
	return 0;
}

/* Sessione e utente di un processo; -1 se non si puo' sapere. */
static int session_of(pid_t pid, uid_t *uid)
{
	mach_port_t t = MACH_PORT_NULL;
	audit_token_t tok;
	mach_msg_type_number_t n = TASK_AUDIT_TOKEN_COUNT;
	int s = -1;

	if (pid <= 0 || task_name_for_pid(mach_task_self(), pid, &t) != KERN_SUCCESS)
		return -1;
	if (task_info(t, TASK_AUDIT_TOKEN, (task_info_t)&tok, &n) == KERN_SUCCESS) {
		s = audit_token_to_asid(tok);
		*uid = audit_token_to_euid(tok);
	}
	mach_port_deallocate(mach_task_self(), t);
	return s;
}

/* Password salvata da gxfp_fp setpw: portachiavi di Sistema, leggibile solo da root. */
static char *pw_load(const char *user)
{
	SecKeychainRef kc = NULL;
	UInt32 len = 0;
	void *data = NULL;
	char *out = NULL;
	Boolean ui = 1;

	if (SecKeychainOpen(KC_SYSTEM, &kc) != errSecSuccess)
		return NULL;
	SecKeychainGetUserInteractionAllowed(&ui);
	SecKeychainSetUserInteractionAllowed(0);
	if (SecKeychainFindGenericPassword(kc, strlen(KC_SERVICE), KC_SERVICE, (UInt32)strlen(user), user,
					   &len, &data, NULL) == errSecSuccess && data) {
		if ((out = calloc(1, len + 1)))
			memcpy(out, data, len);
		memset_s(data, len, 0, len);
		SecKeychainItemFreeContent(NULL, data);
	}
	SecKeychainSetUserInteractionAllowed(ui);
	CFRelease(kc);
	return out;
}

/* ---- avviso a schermo ---- */
typedef CFUserNotificationRef avviso_t;

static CFDictionaryRef avviso_testo(const char *chi, const char *stato)
{
	CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
							     &kCFTypeDictionaryValueCallBacks);
	CFStringRef c = CFStringCreateWithCString(NULL, chi, kCFStringEncodingUTF8);
	CFStringRef s = CFStringCreateWithCString(NULL, stato, kCFStringEncodingUTF8);

	CFStringRef m = CFStringCreateWithFormat(NULL, NULL, CFSTR("%@ chiede il permesso di amministratore.\n\n%@"),
				     c ? c : CFSTR("Un programma"), s ? s : CFSTR(""));
	CFDictionarySetValue(d, kCFUserNotificationAlertHeaderKey, CFSTR("Usa l'impronta"));
	CFDictionarySetValue(d, kCFUserNotificationAlertMessageKey, m);
	CFDictionarySetValue(d, kCFUserNotificationDefaultButtonTitleKey, CFSTR("Usa la password"));
	if (access(ICONA, R_OK) == 0) {
		CFURLRef u = CFURLCreateWithFileSystemPath(NULL, CFSTR(ICONA), kCFURLPOSIXPathStyle, false);

		CFDictionarySetValue(d, kCFUserNotificationIconURLKey, u);
		CFRelease(u);
	}
	CFRelease(m);
	if (c) CFRelease(c);
	if (s) CFRelease(s);
	return d;
}

static avviso_t avviso_apri(const char *chi, const char *stato)
{
	SInt32 err = 0;
	CFDictionaryRef d = avviso_testo(chi, stato);
	avviso_t n = CFUserNotificationCreate(NULL, WAIT_FINGER + 10, kCFUserNotificationPlainAlertLevel, &err, d);

	CFRelease(d);
	if (n && err) {
		CFRelease(n);
		n = NULL;
	}
	return n;
}

static void avviso_cambia(avviso_t n, const char *chi, const char *stato)
{
	CFDictionaryRef d = avviso_testo(chi, stato);

	CFUserNotificationUpdate(n, WAIT_FINGER + 10, kCFUserNotificationPlainAlertLevel, d);
	CFRelease(d);
}

/* 1 = premuto "Usa la password" (o avviso chiuso) */
static int avviso_premuto(avviso_t n)
{
	CFOptionFlags f = 0;

	return CFUserNotificationReceiveResponse(n, 0.05, &f) == 0;
}

static void avviso_chiudi(avviso_t n)
{
	CFUserNotificationCancel(n);
	CFRelease(n);
}
#endif /* !SIMULAZIONE */

/* ---- meccanismo ---- */
typedef struct { const AuthorizationCallbacks *cb; } Plugin;
typedef struct { Plugin *p; AuthorizationEngineRef e; int kind; } Mech;	/* kind: 1 impronta, 2 prova */

static int hint(Mech *m, const char *key, void *out, size_t cap)
{
	const AuthorizationValue *v = NULL;
	size_t n;

	memset(out, 0, cap);
	if (m->p->cb->GetHintValue(m->e, key, &v) != errAuthorizationSuccess || !v || !v->data || !v->length)
		return 0;
	n = v->length < cap ? v->length : cap;
	memcpy(out, v->data, n);
	return (int)n;
}

static int put(Mech *m, const char *key, const char *s)
{
	AuthorizationValue v = { strlen(s) + 1, (void *)s };

	return m->p->cb->SetContextValue(m->e, key, kAuthorizationContextFlagExtractable, &v) == errAuthorizationSuccess;
}

/* "/Applications/Foo.app/Contents/MacOS/foo" -> "Foo"; fuori dalle cartelle solite mostra il percorso */
static void nome_programma(const char *path, char *out, size_t cap)
{
	const char *app = strstr(path, ".app/"), *b, *end;
	int noto = !strncmp(path, "/Applications/", 14) || !strncmp(path, "/System/", 8) || !strncmp(path, "/usr/", 5);

	if (!*path) {
		strlcpy(out, "Un programma", cap);
		return;
	}
	end = app ? app : path + strlen(path);
	for (b = end; b > path && b[-1] != '/'; b--)
		;
	if (noto && strncmp(path, "/usr/local/", 11))
		snprintf(out, cap, "“%.*s”", (int)(end - b), b);
	else
		snprintf(out, cap, "“%.*s” (%s)", (int)(end - b), b, path);
}

static int same_console(const struct console *a)
{
	struct console b = { 0 };

	return console_user(&b) && !b.locked && b.uid == a->uid && b.asid == a->asid;
}

/* 1 = riconosciuto */
static int ask_finger(const char *user, const char *chi, const char **why)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	char req[128], line[64];
	size_t n = 0;
	int s = socket(AF_UNIX, SOCK_STREAM, 0), ok = 0, on = 1;
	time_t end = time(NULL) + WAIT_READY;
	avviso_t av = 0;

	strlcpy(a.sun_path, GXFPD_SOCK, sizeof(a.sun_path));
	if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof(a))) {
		*why = "servizio non raggiungibile";
		if (s >= 0) close(s);
		return 0;
	}
	setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
	snprintf(req, sizeof(req), "VERIFY %s %d\n", user, WAIT_FINGER);
	if (write(s, req, strlen(req)) != (ssize_t)strlen(req)) {
		*why = "servizio chiuso";
		close(s);
		return 0;
	}
	*why = "nessuna risposta in tempo";
	while (time(NULL) <= end) {
		struct pollfd p = { s, POLLIN, 0 };
		char c;

		if (av && avviso_premuto(av)) {
			*why = "scelta la password";
			break;
		}
		if (poll(&p, 1, 100) <= 0)
			continue;
		if (read(s, &c, 1) != 1) {
			*why = "servizio interrotto";
			break;
		}
		if (c != '\n') {
			if (n + 1 < sizeof(line))
				line[n++] = c;
			continue;
		}
		line[n] = 0;
		n = 0;
		if (!strcmp(line, "READY") && !av) {
			av = avviso_apri(chi, "Appoggia il dito sul tasto di accensione.");
			if (!av) {	/* senza avviso l'utente non saprebbe cosa fare */
				*why = "avviso non disponibile";
				break;
			}
			end = time(NULL) + WAIT_FINGER + 5;
		} else if (!strcmp(line, "RETRY") && av) {
			avviso_cambia(av, chi, "Impronta non riconosciuta. Riprova.");
		} else if (!strcmp(line, "MATCH") && av) {
			ok = 1;
			*why = "riconosciuta";
			break;
		} else {
			*why = !strcmp(line, "LOCKOUT") ? "impronta sospesa per troppi errori" :
			       !strcmp(line, "NOMATCH") ? "non riconosciuta" :
			       !strcmp(line, "TIMEOUT") ? "nessun dito" :
			       !strcmp(line, "NOTEMPLATE") ? "nessun dito registrato" : "errore del sensore";
			break;
		}
	}
	if (av)
		avviso_chiudi(av);
	close(s);	/* se il servizio attende ancora il dito, smette da solo */
	return ok;
}

static AuthorizationResult impronta(Mech *m)
{
	struct console c = { 0 };
	char right[128 + 1], path[PROC_PIDPATHINFO_MAXSIZE + 1], chi[1200], *pw = NULL;
	const char *why = "";
	pid_t pid = 0;
	uid_t uid = 0;
	int asid;
	AuthorizationResult r = kAuthorizationResultDeny;

	hint(m, "authorize-right", right, sizeof(right));
	right[sizeof(right) - 1] = 0;
	hint(m, "client-path", path, sizeof(path));
	path[sizeof(path) - 1] = 0;
	if (hint(m, "creator-pid", &pid, sizeof(pid)) != sizeof(pid))
		pid = 0;
	asid = session_of(pid, &uid);

	if (!console_user(&c))
		why = "nessun utente davanti al Mac";
	else if (c.locked)
		why = "schermo bloccato";
	else if (strstr(path, "/appstoreagent") || strstr(path, "/installd") || strstr(path, "/softwareupdated"))
		why = "installazione in secondo piano, decide macOS";
	else if (asid < 0)
		why = "richiedente sconosciuto";
	else if (uid != 0 && asid != c.asid)
		why = "richiesta da un'altra sessione (per esempio SSH)";
	else if (!is_admin(c.name))
		why = "l'utente non e' amministratore";
	else {
		nome_programma(path, chi, sizeof(chi));
		if (ask_finger(c.name, chi, &why)) {
			if (!same_console(&c))
				why = "sessione cambiata nel frattempo";
			else if (!(pw = pw_load(c.name)))
				why = "password salvata non trovata";
			else if (put(m, kAuthorizationEnvironmentUsername, c.name) &&
				 put(m, kAuthorizationEnvironmentPassword, pw))
				r = kAuthorizationResultAllow;
			else
				why = "macOS non accetta le credenziali";
		}
	}
	if (pw) {
		memset_s(pw, strlen(pw), 0, strlen(pw));
		free(pw);
	}
	os_log(L, "%{public}s per %{public}s: %{public}s -> %{public}s", right, path, why,
	       r == kAuthorizationResultAllow ? "impronta" : "password");
	return r;
}

static OSStatus m_create(AuthorizationPluginRef p, AuthorizationEngineRef e, AuthorizationMechanismId id,
			 AuthorizationMechanismRef *out)
{
	Mech *m = calloc(1, sizeof(*m));

	if (!m)
		return errAuthorizationInternal;
	m->p = p;
	m->e = e;
	m->kind = !strcmp(id, "impronta") ? 1 : !strcmp(id, "prova") ? 2 : 0;
	*out = m;
	return errAuthorizationSuccess;
}

static OSStatus m_invoke(AuthorizationMechanismRef ref)
{
	Mech *m = ref;
	AuthorizationResult r = m->kind == 1 ? impronta(m) :
				m->kind == 2 ? kAuthorizationResultAllow : kAuthorizationResultDeny;

	return m->p->cb->SetResult(m->e, r);
}

static OSStatus m_deactivate(AuthorizationMechanismRef ref)
{
	Mech *m = ref;

	return m->p->cb->DidDeactivate(m->e);
}

static OSStatus m_destroy(AuthorizationMechanismRef ref) { free(ref); return errAuthorizationSuccess; }
static OSStatus p_destroy(AuthorizationPluginRef ref) { free(ref); return errAuthorizationSuccess; }

static const AuthorizationPluginInterface IFACE = {
	kAuthorizationPluginInterfaceVersion, p_destroy, m_create, m_invoke, m_deactivate, m_destroy,
};

__attribute__((visibility("default")))
OSStatus AuthorizationPluginCreate(const AuthorizationCallbacks *cb, AuthorizationPluginRef *out,
				   const AuthorizationPluginInterface **iface)
{
	Plugin *p = calloc(1, sizeof(*p));

	if (!p)
		return errAuthorizationInternal;
	L = os_log_create("local.gxfp", "amministratore");
	p->cb = cb;
	*out = p;
	*iface = &IFACE;
	return errAuthorizationSuccess;
}
#pragma clang diagnostic pop
