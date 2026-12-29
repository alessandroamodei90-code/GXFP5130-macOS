/*
 * gxfp-login — impronta alla schermata di accesso (dopo l'avvio o dopo "Esci").
 * Parte solo li' (LaunchAgent, sessione LoginWindow, root). Quando gxfpd riconosce il dito, scrive la
 * password nel campo e preme Invio, come farebbe la tastiera: le regole di accesso di macOS restano
 * quelle originali e la password si puo' sempre scrivere a mano. Un solo tentativo per schermata.
 * Serve il permesso Accessibilita'. Registro: /var/log/gxfp-login.log
 */
#include <ApplicationServices/ApplicationServices.h>
#include <IOKit/IOKitLib.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifndef GXFPD_AGENT_SOCK
#define GXFPD_AGENT_SOCK "/var/run/gxfpd-agent.sock"
#endif

static void logw(const char *m)
{
	time_t t = time(NULL);
	char ts[32];

	strftime(ts, sizeof(ts), "%Y%m%d-%H%M%S", localtime(&t));
	fprintf(stderr, "%s %s\n", ts, m);
}

#ifndef SIMULAZIONE
/* Someone is logged in (or logging in). */
static int logged_in(void)
{
	CFArrayRef a = IORegistryEntryCreateCFProperty(IORegistryGetRootEntry(kIOMainPortDefault),
						       CFSTR("IOConsoleUsers"), NULL, 0);
	int in = 0;

	for (CFIndex i = 0; a && CFGetTypeID(a) == CFArrayGetTypeID() && i < CFArrayGetCount(a); i++) {
		CFNumberRef u = CFDictionaryGetValue(CFArrayGetValueAtIndex(a, i), CFSTR("kCGSSessionUserIDKey"));
		int v = 0;

		if (u && CFNumberGetValue(u, kCFNumberIntType, &v) && v >= 500)
			in = 1;
	}
	if (a) CFRelease(a);
	return in;
}

static void key(CGEventSourceRef src, CGKeyCode code, CGEventFlags flags, const UniChar *ch)
{
	for (int down = 1; down >= 0; down--) {
		CGEventRef e = CGEventCreateKeyboardEvent(src, code, down);

		if (!e)
			return;
		CGEventSetFlags(e, flags);
		if (ch)
			CGEventKeyboardSetUnicodeString(e, 1, ch);
		CGEventPost(kCGHIDEventTap, e);
		CFRelease(e);
		usleep(8000);
	}
}

static void type_password(const char *pw)
{
	CGEventSourceRef src = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
	CFStringRef s = CFStringCreateWithCString(NULL, pw, kCFStringEncodingUTF8);
	CFIndex n = s ? CFStringGetLength(s) : 0;

	key(src, 56, 0, NULL);				/* Shift: shows the password field */
	usleep(400000);
	key(src, 0, kCGEventFlagMaskCommand, NULL);	/* Cmd+A, Delete: whatever was typed before */
	key(src, 51, 0, NULL);
	for (CFIndex i = 0; i < n; i++) {
		UniChar c = CFStringGetCharacterAtIndex(s, i);

		key(src, 0, 0, &c);
	}
	key(src, 36, 0, NULL);				/* Return */
	if (s) CFRelease(s);
	if (src) CFRelease(src);
}
#endif

/* 1 = finished with this login screen, 0 = try again later */
static int session(void)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	char line[512];
	size_t n = 0;
	int s = socket(AF_UNIX, SOCK_STREAM, 0), done = 0;

	strlcpy(a.sun_path, GXFPD_AGENT_SOCK, sizeof(a.sun_path));
	if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof(a)) || write(s, "LOGIN\n", 6) != 6) {
		if (s >= 0)
			close(s);
		return 0;
	}
	while (!logged_in()) {
		struct pollfd p = { s, POLLIN, 0 };
		char c;

		if (poll(&p, 1, 1000) == 0)
			continue;
		if (read(s, &c, 1) != 1)
			break;
		if (c != '\n') {
			if (n + 1 < sizeof(line))
				line[n++] = c;
			continue;
		}
		line[n] = 0;
		n = 0;
		if (!strncmp(line, "PW ", 3)) {
			if (!logged_in()) {
				type_password(line + 3);
				logw("password scritta, aspetto l'accesso");
			}
			memset_s(line, sizeof(line), 0, sizeof(line));
			for (int i = 0; i < 20 && !logged_in(); i++)
				usleep(500000);
			logw(logged_in() ? "entrato con l'impronta" :
			     "password scritta ma accesso non avvenuto: da qui in poi solo a mano");
			done = 1;
			break;
		}
		if (!strcmp(line, "NOPW") || !strcmp(line, "NOTEMPLATE") || !strncmp(line, "ERROR", 5)) {
			logw(line);
			done = strcmp(line, "ERROR sensor") != 0;	/* the sensor may come back */
			break;
		}
		if (!strcmp(line, "LOCKOUT"))
			logw("impronta sospesa: serve la password");
	}
	memset_s(line, sizeof(line), 0, sizeof(line));
	close(s);
	return done;
}

int main(void)
{
	signal(SIGPIPE, SIG_IGN);
	setvbuf(stderr, NULL, _IOLBF, 0);
#ifndef SIMULAZIONE
	if (geteuid() != 0)
		return 2;
	logw(AXIsProcessTrusted() ? "schermata di accesso, permesso Accessibilita' presente" :
	     "schermata di accesso, MANCA il permesso Accessibilita' per /usr/local/bin/gxfp-login");
#endif
#ifndef SIMULAZIONE
	CFDictionaryRef w = CGSessionCopyCurrentDictionary();

	logw(w ? "collegato allo schermo di accesso" : "schermo di accesso NON raggiungibile: la password non arriverebbe");
	if (w)
		CFRelease(w);
#endif
	sleep(2);
	while (!logged_in() && !session())
		sleep(5);
	for (;;)		/* launchd would start it again: one attempt per login screen */
		pause();
}
