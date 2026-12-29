/*
 * touch_d.c — risveglio col tocco (incluso da power_d.c).
 * Prima del sonno, a coperchio aperto, il sensore resta in ascolto del dito (FDT) invece che a riposo,
 * e GXFP5130.kext 0.2.0 accende il suo interrupt durante l'halt. Se un passaggio non riesce il sensore
 * va a riposo come sempre: il sonno non viene mai impedito.
 * Attivo solo se esiste TOUCH_MARK; se contiene "alimentatore", solo con l'alimentatore collegato.
 */
#include <IOKit/ps/IOPowerSources.h>
#include <IOKit/ps/IOPSKeys.h>

#ifndef TOUCH_MARK
#define TOUCH_MARK	DB_DIR "/risveglio-tocco"
#endif
#define TOUCH_FRESH_MS	4000	/* a finger that woke the Mac is looked for within this time */
#define TOUCH_DIRECT	6	/* captures tried on it */
#define TOUCH_COMPARE	3	/* of them, compared before the touch counts as one wrong finger */
#define TOUCH_REST_S	20	/* woken without using the finger: back to rest after this */

enum { kSelTouchWake = 6, kSelTouchInfo = 7 };

static atomic_int g_arming;	/* the power thread is preparing the sensor: g_asleep must not cancel it */
static atomic_int g_listening;	/* sensor left listening during the sleep */
static atomic_long g_rest_at;	/* when to put it back to rest (0 = nothing to do) */
static struct gxfp_tool g_kept;	/* session prepared before the sleep, with its finger-free reference image.
				 * Power thread: only while g_asleep and not g_busy. Others: only with g_busy. */
static atomic_long g_woke_ms, g_touch_ms;	/* last wake, last wake by touch (monotonic, 0 = none) */
static int g_nudge[2] = { -1, -1 };	/* wakes the daemon loop when g_rest_at is set */

static long mono_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* Woken by a finger that is probably still on the reader. */
static int touch_fresh(void)
{
	long t = atomic_load(&g_touch_ms);

	return t && mono_ms() - t < TOUCH_FRESH_MS && !atomic_load(&g_asleep);
}

static void kept_drop(int rest)
{
	if (!g_kept.impl)
		return;
	if (rest)
		(void)gxfp_tool_rest(&g_kept);
	gxfp_tool_close(&g_kept);
	memset(&g_kept, 0, sizeof(g_kept));
}

/* With g_busy held. *direct = captures to try at once, without waiting for a new touch: reopening the
 * sensor would wait for the finger to be lifted before taking the reference image. */
static int sensor_open(struct gxfp_tool *tool, int *direct)
{
	*direct = 0;
	if (g_kept.impl && touch_fresh()) {
		*tool = g_kept;
		memset(&g_kept, 0, sizeof(g_kept));
		atomic_store(&g_touch_ms, 0);
		*direct = TOUCH_DIRECT;
		return 0;
	}
	kept_drop(0);
	return open_sensor(tool);
}

static int kext_touch(int on, uint64_t info[8])
{
	io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("GXFP5130"));
	io_connect_t c = 0;
	uint64_t in = (uint64_t)on, out = 0;
	uint32_t n = 1;
	kern_return_t kr = kIOReturnNoDevice;

	if (s) {
		kr = IOServiceOpen(s, mach_task_self(), 0, &c);
		IOObjectRelease(s);
	}
	if (kr != KERN_SUCCESS)
		return -ENODEV;
	kr = IOConnectCallScalarMethod(c, kSelTouchWake, &in, 1, &out, &n);
	if (info) {
		n = 8;
		memset(info, 0, 8 * sizeof(*info));
		(void)IOConnectCallScalarMethod(c, kSelTouchInfo, NULL, 0, info, &n);
	}
	IOServiceClose(c);
	return kr == KERN_SUCCESS ? 0 : kr == kIOReturnUnsupported ? -ENOTSUP : -EIO;
}

static int on_ac(void)
{
	CFTypeRef b = IOPSCopyPowerSourcesInfo();
	CFStringRef t = b ? IOPSGetProvidingPowerSourceType(b) : NULL;
	int ac = t && CFStringCompare(t, CFSTR(kIOPMACPowerKey), 0) == kCFCompareEqualTo;

	if (b) CFRelease(b);
	return ac;
}

static int touch_wanted(void)
{
	char b[32] = { 0 };
	int fd = open(TOUCH_MARK, O_RDONLY | O_NOFOLLOW);
	long lid = 0;

	if (fd < 0)
		return 0;
	(void)!read(fd, b, sizeof(b) - 1);
	close(fd);
	if (root_domain_flag(CFSTR("AppleClamshellState"), &lid) && lid)
		return 0;
	return strncmp(b, "alimentatore", 12) || on_ac();
}

/* Power thread, sensor free and g_asleep set: requests are refused until the next wake. */
static void touch_before_sleep(void)
{
	struct gxfp_tool tool = { 0 };
	uint64_t info[8] = { 0 };
	int r;

	atomic_store(&g_listening, 0);
	atomic_store(&g_touch_ms, 0);
	kept_drop(0);
	r = atomic_exchange(&g_rest_at, 0) != 0;
	if (!touch_wanted()) {
		if (r) {	/* still listening from the last sleep, and now the lid is closed */
			atomic_store(&g_arming, 1);
			if (open_sensor_once(&tool) >= 0) {
				(void)gxfp_tool_rest(&tool);
				gxfp_tool_close(&tool);
			}
			atomic_store(&g_arming, 0);
		}
		return;
	}
	r = kext_touch(1, info);
	if (r < 0) {	/* old kext, or pin not usable: nothing changes */
		logf_("risveglio col tocco non disponibile (%s%d, controllo %d)", "errore ", r, (int)info[1]);
		return;
	}
	atomic_store(&g_arming, 1);
	r = open_sensor_once(&tool);
	if (r >= 0) {
		for (int i = 0; i < 3; i++) {	/* -ETIMEDOUT = listening, no finger on it */
			r = gxfp_tool_wait_finger(&tool, 1, 300);
			if (r != 0)
				break;
			(void)gxfp_tool_wait_finger(&tool, 0, 700);
		}
		if (r == -ETIMEDOUT) {
			atomic_store(&g_listening, 1);
			g_kept = tool;
		} else {
			(void)gxfp_tool_rest(&tool);
			gxfp_tool_close(&tool);
		}
	} else {
		recover_sensor();
	}
	atomic_store(&g_arming, 0);
	if (!atomic_load(&g_listening)) {
		(void)kext_touch(0, NULL);
		logf_("sleep: lettore non lasciato in ascolto (%s%d)%.0d", "esito ", r, 0);
	} else {
		logf_("sleep: lettore in ascolto%s%.0d%.0d", "", 0, 0);
	}
}

static void touch_after_wake(void)
{
	static uint64_t seen;
	uint64_t info[8] = { 0 };

	atomic_store(&g_woke_ms, mono_ms());
	if (!atomic_exchange(&g_listening, 0))
		return;
	(void)kext_touch(0, info);
	if (info[4] != seen)
		atomic_store(&g_touch_ms, mono_ms());
	seen = info[4];
	logf_("risveglio: %s (armati %d, col tocco %d)", info[2] == 1 ? "lettore armato" : info[2] == 2 ?
	      "dito gia' appoggiato" : "lettore NON armato", (int)info[3], (int)info[4]);
	atomic_store(&g_rest_at, (long)time(NULL) + TOUCH_REST_S);
	if (g_nudge[1] >= 0)
		(void)!write(g_nudge[1], "", 1);
}

/* ms until the sensor left listening must be put to rest, -1 = nothing pending */
static int touch_rest_wait(void)
{
	long at = atomic_load(&g_rest_at), left;

	if (!at)
		return -1;
	left = at - (long)time(NULL);
	return left <= 0 ? 0 : (int)(left > 60 ? 60 : left) * 1000;
}
