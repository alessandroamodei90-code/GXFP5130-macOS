/*
 * power_d.c — riposo del sensore (incluso da gxfp_fp.c).
 * Il sensore non deve restare in attesa del dito mentre il Mac dorme:
 *   - prima dello sleep il servizio lo mette a riposo (0xD2) e solo allora lascia dormire macOS;
 *   - a schermo spento, a coperchio chiuso e nei risvegli brevi (senza grafica) resta a riposo;
 *     si riattiva quando lo schermo si riaccende.
 * Eccezione, solo se richiesta: risveglio col tocco (touch_d.c).
 */
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/IOPMLib.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/resource.h>

#define CAP_GRAPHICS	0x02	/* kIOPMSystemCapabilityGraphics: absent in dark wake */

static atomic_int g_asleep, g_busy;
static io_connect_t g_power;

static int root_domain_flag(CFStringRef key, long *num)
{
	static io_service_t rd;
	CFTypeRef v;
	int ok = 0;

	if (!rd)
		rd = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOPMrootDomain"));
	v = rd ? IORegistryEntryCreateCFProperty(rd, key, NULL, 0) : NULL;
	if (v && CFGetTypeID(v) == CFBooleanGetTypeID()) {
		*num = CFBooleanGetValue(v);
		ok = 1;
	} else if (v && CFGetTypeID(v) == CFNumberGetTypeID()) {
		ok = CFNumberGetValue(v, kCFNumberLongType, num);
	}
	if (v) CFRelease(v);
	return ok;
}

/* IODisplayWrangler: 4 = on, 3 = dimmed, lower = display off. Unknown counts as on. */
static int display_on(void)
{
	static io_service_t dw;
	CFTypeRef pm;
	long st = 4;

	if (!dw)
		dw = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IODisplayWrangler"));
	pm = dw ? IORegistryEntryCreateCFProperty(dw, CFSTR("IOPowerManagement"), NULL, 0) : NULL;
	if (pm && CFGetTypeID(pm) == CFDictionaryGetTypeID()) {
		CFNumberRef n = CFDictionaryGetValue(pm, CFSTR("CurrentPowerState"));

		if (n && CFGetTypeID(n) == CFNumberGetTypeID())
			(void)CFNumberGetValue(n, kCFNumberLongType, &st);
	}
	if (pm) CFRelease(pm);
	return st >= 3;
}

/* 1 = awake with graphics, lid open and display on. Unknown properties count as "yes". */
static int may_arm(void)
{
	long v = 0;

	if (atomic_load(&g_asleep))
		return 0;
	if (root_domain_flag(CFSTR("System Capabilities"), &v) && !(v & CAP_GRAPHICS))
		return 0;
	if (root_domain_flag(CFSTR("AppleClamshellState"), &v) && v)
		return 0;
	return display_on();
}

#include "touch_d.c"

static int sensor_cancelled(void)
{
	return stop_req || (atomic_load(&g_asleep) && !atomic_load(&g_arming));
}

static int sensor_acquire(void)
{
	atomic_store(&g_busy, 1);
	if (atomic_load(&g_asleep)) {
		atomic_store(&g_busy, 0);
		return 0;
	}
	return 1;
}

/* tool may be NULL (open failed) */
static void sensor_release(struct gxfp_tool *tool)
{
	if (tool) {
		int r = gxfp_tool_rest(tool);

		if (r >= 0)
			atomic_store(&g_rest_at, 0);

		if (r < 0)
			logf_("riposo del sensore NON riuscito (%s%d)%.0d", "errore ", r, 0);
		else if (!may_arm())
			logf_("sensore a riposo (%s)%.0d%.0d", atomic_load(&g_asleep) ? "sleep" : "schermo spento o coperchio chiuso", 0, 0);
		gxfp_tool_close(tool);
	}
	atomic_store(&g_busy, 0);
}

static void power_cb(void *ref, io_service_t svc, natural_t type, void *arg)
{
	(void)ref; (void)svc;
	switch (type) {
	case kIOMessageCanSystemSleep:
		IOAllowPowerChange(g_power, (long)arg);
		break;
	case kIOMessageSystemWillSleep:
		atomic_store(&g_asleep, 1);
		for (int i = 0; i < 80 && atomic_load(&g_busy); i++)	/* at most 8 s, macOS allows 30 */
			usleep(100000);
		if (atomic_load(&g_busy))
			logf_("sleep: il sensore non si e' liberato in tempo%s%.0d%.0d", "", 0, 0);
		else
			touch_before_sleep();
		IOAllowPowerChange(g_power, (long)arg);
		break;
	case kIOMessageSystemWillNotSleep:
	case kIOMessageSystemHasPoweredOn:
		touch_after_wake();
		atomic_store(&g_asleep, 0);
		break;
	}
}

static void *power_thread(void *x)
{
	IONotificationPortRef port = NULL;
	io_object_t n = 0;

	(void)x;
	g_power = IORegisterForSystemPower(NULL, &port, power_cb, &n);
	if (!g_power) {
		logf_("avvisi di sleep non disponibili%s%.0d%.0d", "", 0, 0);
		return NULL;
	}
	CFRunLoopAddSource(CFRunLoopGetCurrent(), IONotificationPortGetRunLoopSource(port), kCFRunLoopDefaultMode);
	CFRunLoopRun();
	return NULL;
}

static void power_start(void)
{
	pthread_t t;

	gxfp_tool_cancel = sensor_cancelled;
	if (pipe(g_nudge) == 0)
		for (int i = 0; i < 2; i++)
			(void)fcntl(g_nudge[i], F_SETFL, O_NONBLOCK);
	if (pthread_create(&t, NULL, power_thread, NULL) == 0)
		pthread_detach(t);
}

/* Daemon loop: woken by a key, nobody used the reader. */
static void touch_rest_now(void)
{
	struct gxfp_tool tool = { 0 };

	if (!sensor_acquire()) {
		usleep(500000);	/* asleep again: touch_before_sleep takes over */
		return;
	}
	atomic_store(&g_rest_at, 0);
	if (g_kept.impl && gxfp_tool_rest(&g_kept) >= 0) {
		kept_drop(0);
		sensor_release(NULL);
		logf_("lettore di nuovo a riposo%s%.0d%.0d", "", 0, 0);
		return;
	}
	kept_drop(0);
	if (open_sensor(&tool) < 0) {
		sensor_release(NULL);
		return;
	}
	sensor_release(&tool);
	logf_("lettore di nuovo a riposo%s%.0d%.0d", "", 0, 0);
}

/* `gxfp_fp prova-tocco` (root, servizio fermo, Mac sveglio): lascia il sensore in ascolto come prima
 * del sonno, poi lo riapre come dopo il risveglio. Funziona anche col kext di adesso. */
static int cmd_touch_test(void)
{
	int bad = 0;

	if (geteuid() != 0)
		return 2;
	printf("driver: risveglio col tocco %s\n", kext_touch(0, NULL) == 0 ? "presente" : "assente (normale prima della prova)");
	for (int i = 1; i <= 2 && !bad; i++) {
		struct gxfp_tool tool = { 0 };
		struct timespec a, b, c;
		int r;

		printf("giro %d: %s\n", i, i == 1 ? "NON toccare il lettore" : "quando lo dico, APPOGGIA il dito");
		clock_gettime(CLOCK_MONOTONIC, &a);
		r = open_sensor_once(&tool);
		if (r >= 0) {
			r = gxfp_tool_wait_finger(&tool, 1, 300);
			gxfp_tool_close(&tool);
		}
		clock_gettime(CLOCK_MONOTONIC, &b);
		if (r != -ETIMEDOUT) {
			printf("giro %d: ascolto NON riuscito (%d)\n", i, r);
			bad = 1;
			break;
		}
		if (i == 2)
			printf("APPOGGIA il dito adesso e toglilo (6 secondi)\n");
		sleep(6);
		clock_gettime(CLOCK_MONOTONIC, &c);
		r = open_sensor(&tool);
		if (r < 0) {
			printf("giro %d: riapertura NON riuscita (%d)\n", i, r);
			bad = 1;
			break;
		}
		r = gxfp_tool_rest(&tool);
		gxfp_tool_close(&tool);
		clock_gettime(CLOCK_MONOTONIC, &a);
		printf("giro %d: in ascolto, poi riaperto in %.1f s, riposo %s\n", i,
		       (double)(a.tv_sec - c.tv_sec) + (double)(a.tv_nsec - c.tv_nsec) / 1e9, r < 0 ? "NON riuscito" : "ok");
		bad = r < 0;
	}
	if (bad)
		recover_sensor();
	printf(bad ? "PROVA NON RIUSCITA\n" : "PROVA OK\n");
	return bad;
}

/* `gxfp_fp prova-riposo` (root, servizio fermo): apre, attende, mette a riposo e riapre.
 * Non riscrive mai la chiave del sensore. Esce 0 solo se ogni passaggio riesce. */
static int cmd_rest_test(void)
{
	if (geteuid() != 0)
		return 2;
	for (int i = 1; i <= 3; i++) {
		struct gxfp_tool tool = { 0 };
		struct rusage a, b;
		struct timespec t0, t1;
		double cpu;
		int r, recovered = 0;

		clock_gettime(CLOCK_MONOTONIC, &t0);
		r = open_sensor_once(&tool);
		if (r < 0) {
			recover_sensor();
			recovered = 1;
			r = open_sensor_once(&tool);
		}
		clock_gettime(CLOCK_MONOTONIC, &t1);
		if (r < 0) {
			printf("giro %d: apertura FALLITA (%d)\n", i, r);
			recover_sensor();
			return 1;
		}
		printf("giro %d: aperto in %.1f s%s\n", i, (double)(t1.tv_sec - t0.tv_sec) +
		       (double)(t1.tv_nsec - t0.tv_nsec) / 1e9, recovered ? " (con ripristino)" : "");
		getrusage(RUSAGE_SELF, &a);
		r = gxfp_tool_wait_finger(&tool, 1, 4000);
		getrusage(RUSAGE_SELF, &b);
		cpu = (double)(b.ru_utime.tv_sec - a.ru_utime.tv_sec + b.ru_stime.tv_sec - a.ru_stime.tv_sec) +
		      (double)(b.ru_utime.tv_usec - a.ru_utime.tv_usec + b.ru_stime.tv_usec - a.ru_stime.tv_usec) / 1e6;
		if (r != 0 && r != -ETIMEDOUT) {
			printf("giro %d: attesa FALLITA (%d)\n", i, r);
			gxfp_tool_close(&tool);
			recover_sensor();
			return 1;
		}
		if (r == -ETIMEDOUT)
			printf("giro %d: processore in attesa %.1f%%\n", i, cpu / 4.0 * 100.0);
		r = gxfp_tool_rest(&tool);
		gxfp_tool_close(&tool);
		if (r < 0) {
			printf("giro %d: riposo FALLITO (%d)\n", i, r);
			recover_sensor();
			return 1;
		}
		printf("giro %d: a riposo\n", i);
		sleep(2);
	}
	printf("PROVA OK\n");
	return 0;
}
