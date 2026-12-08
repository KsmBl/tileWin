/*
 * The automatic checks for system updates, which the System updates page of
 * the settings sets in taskbar.conf:
 *
 *   updates_check yes|no       # look for updates by itself (yes)
 *   updates_check_every 6      # hours between checks (30m: minutes), 15m to 168
 *   updates_notify yes|no      # a notification of updates not seen before
 *
 * The taskbar runs them whether a System updates widget is placed or not: the
 * widget only shows what tilewin-updates found. It starts "tilewin-updates
 * check" when the last check is older than that, the first time a minute and a
 * half after it started, so that logging in is not slowed down, and a check
 * that failed (the network away, a mirror down) again after a quarter of an
 * hour. Installing them by themselves is a switch of the system
 * (/etc/tilewin/updates-auto), which tilewin-updates check looks at itself.
 *
 * Before these keys the widget had them as its own options (widget updates {
 * interval 6; notify no }): those still count while the keys are not set.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "panel.h"
#include "stringop.h"
#include "tw_paths.h"

#define TICK_MS 30000
#define FIRST_CHECK_S 90
#define ERROR_RETRY_S (15 * 60)

static struct {
	struct panel *panel;
	struct loop_timer *timer;
	time_t started;
	pid_t pid; // the check started, until it ends
} ua;

static char *state_file(const char *name) {
	char *dir = tw_state_dir();
	char *path = dir ? format_str("%s/updates/%s", dir, name) : NULL;
	free(dir);
	return path;
}

/* The key of taskbar.conf, or the old option of the widget's block. */
static const char *setting(const char *key, const char *old_key) {
	struct twconf_node *root = ua.panel->config ? ua.panel->config->root : NULL;
	if (!root) {
		return NULL;
	}
	const char *value = twconf_value(root, key);
	if (value || !old_key) {
		return value;
	}
	for (int i = 0; i < twconf_count(root); i++) {
		struct twconf_node *n = twconf_at(root, i);
		if (strcmp(n->name, "widget") == 0 && n->argc > 0 && strcmp(n->argv[0], "updates") == 0) {
			struct twconf_node *old = twconf_child(n, old_key);
			if (old && old->argc > 0) {
				return old->argv[0];
			}
		}
	}
	return NULL;
}

/*
 * The time between checks: hours ("6"), or minutes with an m ("30m"); 15
 * minutes to a week, 6 hours for anything else.
 */
static long check_every_s(const char *every) {
	char *end = NULL;
	long n = every ? strtol(every, &end, 10) : 0;
	if (!every || end == every || n <= 0) {
		return 6 * 3600;
	}
	long s = *end == 'm' || *end == 'M' ? n * 60 : n * 3600;
	return s < 15 * 60 ? 15 * 60 : s > 168 * 3600 ? 168 * 3600 : s;
}

static bool setting_yes(const char *key, const char *old_key) {
	const char *v = setting(key, old_key);
	return !v || strcmp(v, "no") != 0;
}

/* Something of tilewin-updates holds its lock: it is at work. */
static bool working(void) {
	char *path = state_file("lock");
	int fd = path ? open(path, O_RDONLY | O_CLOEXEC) : -1;
	free(path);
	if (fd < 0) {
		return false;
	}
	bool held = flock(fd, LOCK_EX | LOCK_NB) != 0;
	if (!held) {
		flock(fd, LOCK_UN);
	}
	close(fd);
	return held;
}

/* When it checked last (0: never) and whether that failed. */
static void last_check(long long *checked, bool *failed) {
	*checked = 0;
	*failed = false;
	char *path = state_file("status");
	FILE *f = path ? fopen(path, "r") : NULL;
	free(path);
	if (!f) {
		return;
	}
	char line[512];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\n")] = '\0';
		if (strncmp(line, "checked=", 8) == 0) {
			*checked = strtoll(line + 8, NULL, 10);
		} else if (strcmp(line, "state=error") == 0) {
			*failed = true;
		}
	}
	fclose(f);
}

static void start_check(void) {
	bool quiet = !setting_yes("updates_notify", "notify");
	pid_t pid = vfork(); // the taskbar is not copied for an exec (see proc_run)
	if (pid == 0) {
		setsid();
		int null = open("/dev/null", O_RDWR);
		if (null >= 0) {
			dup2(null, STDIN_FILENO);
			dup2(null, STDOUT_FILENO);
			dup2(null, STDERR_FILENO);
			close(null);
		}
		proc_child_signals(); // pacman fails with SIGCHLD ignored
		execlp("tilewin-updates", "tilewin-updates", "check", quiet ? "--quiet" : NULL,
			(char *)NULL);
		_exit(127);
	}
	if (pid > 0) {
		ua.pid = pid;
	}
}

static void tick(void *data) {
	ua.timer = NULL;
	if (ua.pid > 0 && waitpid(ua.pid, NULL, WNOHANG) != 0) {
		ua.pid = 0;
	}
	// tests start the taskbar with a state of their own: no check of this computer,
	// unless one asks for the first check that many seconds after the start
	const char *first = getenv("TILEWIN_UPDATES_FIRST_CHECK_S");
	bool tests = getenv("TILEWIN_NO_APP_TWEAKS") != NULL && !first;
	long first_s = first ? atol(first) : FIRST_CHECK_S;
	time_t now = time(NULL);
	if (!tests && ua.pid == 0 && setting_yes("updates_check", NULL) &&
			now - ua.started >= first_s && !working()) {
		long wait = check_every_s(setting("updates_check_every", "interval"));
		long long checked;
		bool failed;
		last_check(&checked, &failed);
		if (failed && wait > ERROR_RETRY_S) {
			wait = ERROR_RETRY_S;
		}
		if (checked == 0 || now - checked >= wait || checked > now) {
			start_check();
		}
	}
	// twice a minute; every second for the tests that ask for a check
	long next = first ? 1000 : TICK_MS;
	ua.timer = loop_add_timer_lazy(ua.panel->loop, next, tick, NULL);
}

void updates_auto_init(struct panel *panel) {
	ua.panel = panel;
	ua.started = time(NULL);
	ua.timer = loop_add_timer_lazy(panel->loop, 1000, tick, NULL);
}
