/*
 * lockout_d.c — sospensione dell'impronta dopo troppe dita sbagliate (incluso da gxfp_fp.c).
 * Un solo conteggio per utente, comune a sudo e schermata di blocco: MAX_WRONG dita non
 * riconosciute di fila -> niente impronta finché l'utente non sblocca lo schermo con la password
 * o entra nel Mac con la password. Un dito riconosciuto azzera il conteggio.
 * Il conteggio sta su disco: riavviare il servizio o il Mac non lo azzera.
 */
#ifndef WRONG_DIR
#define WRONG_DIR	DB_DIR	/* root only, survives a restart: the login screen takes the finger too */
#endif
#define MAX_WRONG	5
#define WRONG_USERS	8

static struct { char user[64]; int n; } g_wrong[WRONG_USERS];

static void wrong_path(const char *user, char *out, size_t len)
{
	snprintf(out, len, WRONG_DIR "/errori-%s", user);
}

/* slot of the user, loaded from the file on first use; NULL = table full */
static int *wrong_slot(const char *user)
{
	for (int i = 0; i < WRONG_USERS; i++) {
		char path[160], b[16] = { 0 };
		int fd;

		if (!strcmp(g_wrong[i].user, user))
			return &g_wrong[i].n;
		if (g_wrong[i].user[0])
			continue;
		strlcpy(g_wrong[i].user, user, sizeof(g_wrong[i].user));
		wrong_path(user, path, sizeof(path));
		fd = open(path, O_RDONLY | O_NOFOLLOW);
		if (fd >= 0) {
			if (read(fd, b, sizeof(b) - 1) > 0)
				g_wrong[i].n = atoi(b);
			close(fd);
		}
		return &g_wrong[i].n;
	}
	return NULL;
}

static int wrong_count(const char *user)
{
	int *n = wrong_slot(user);

	return n ? *n : MAX_WRONG;	/* no room to count: password only */
}

static int locked_out(const char *user) { return wrong_count(user) >= MAX_WRONG; }

static void wrong_set(const char *user, int v)
{
	int *n = wrong_slot(user), fd;
	char path[160], b[16];

	if (!n || *n == v)
		return;
	*n = v;
	wrong_path(user, path, sizeof(path));
	if (v == 0) {
		unlink(path);
		return;
	}
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
	if (fd >= 0) {
		snprintf(b, sizeof(b), "%d\n", v);
		(void)!write(fd, b, strlen(b));
		close(fd);
	}
}

static void wrong_reset(const char *user) { wrong_set(user, 0); }
static void wrong_add(const char *user)
{
	if (!locked_out(user))
		wrong_set(user, wrong_count(user) + 1);
}
