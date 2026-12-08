/*
 * What the screen saver does about power, from the "screensaver" block of
 * taskbar.conf, looked at when it starts and every few seconds after, so that
 * plugging in or out while it runs counts at once:
 *
 *   fps <n>                 frames a second at most on mains power (and on a
 *                           computer without a battery); none: one for each
 *                           frame the screen shows
 *   fps_battery <n>         the same on battery; 30 by default
 *   cores performance|efficiency
 *   cores_battery ...       which cores of a processor with two kinds (Intel's
 *                           P- and E-cores) it runs on: the fast ones, or the
 *                           frugal ones; without it, wherever the kernel puts it.
 *                           A processor with one kind of core ignores it.
 *   dim_battery <percent>   on battery, the screen's backlight goes down to that
 *                           part of what it was while the saver runs, and back
 *                           up when it ends or the computer is plugged in
 *
 * The savers draw with the processor (cairo), so the processor is what there is
 * to choose; the graphics card only shows what they drew, as for every window.
 *
 * The backlight is set through logind (SetBrightness of the session), which
 * needs no rights; what it was is written to the state folder first, so that a
 * saver that was killed before it could bring it back up leaves it to the next
 * one. TILEWIN_SYS_BACKLIGHT (a copy of /sys/class/backlight for the tests) is
 * written to directly; TILEWIN_SYS_CPU names another /sys/devices for the kinds
 * of cores.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "config.h"
#include "saver_power.h"
#include "tw_battery.h"
#include "tw_paths.h"
#if HAVE_LIBSYSTEMD
#include <systemd/sd-bus.h>
#define HAVE_SDBUS 1
#elif HAVE_LIBELOGIND
#include <elogind/sd-bus.h>
#define HAVE_SDBUS 1
#elif HAVE_BASU
#include <basu/sd-bus.h>
#define HAVE_SDBUS 1
#endif

static struct {
	const struct saver_options *options;
	bool checked, on_battery;
	int fps;
	int cores; // the kind applied: 0 any, 1 performance, 2 efficiency
	// the backlight while dimmed: its name, what it was and what it was set to
	char light[64];
	long was, set;
	bool dimmed;
} sp;

/* ---------- the backlight ---------- */

static const char *backlight_root(void) {
	const char *test = getenv("TILEWIN_SYS_BACKLIGHT");
	return test && *test ? test : "/sys/class/backlight";
}

static long read_long(const char *dir, const char *name) {
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE *f = fopen(path, "r");
	long value = -1;
	if (f) {
		if (fscanf(f, "%ld", &value) != 1) {
			value = -1;
		}
		fclose(f);
	}
	return value;
}

/* The screen's backlight: the first one that tells its brightness; false for none
 * (a desktop's screens, which are dimmed by their own buttons). */
static bool backlight_find(char *name, size_t size, long *now, long *max) {
	DIR *d = opendir(backlight_root());
	if (!d) {
		return false;
	}
	struct dirent *de;
	bool found = false;
	while (!found && (de = readdir(d))) {
		if (de->d_name[0] == '.') {
			continue;
		}
		char dir[512];
		snprintf(dir, sizeof(dir), "%s/%s", backlight_root(), de->d_name);
		*now = read_long(dir, "brightness");
		*max = read_long(dir, "max_brightness");
		if (*now >= 0 && *max > 0) {
			snprintf(name, size, "%s", de->d_name);
			found = true;
		}
	}
	closedir(d);
	return found;
}

static bool backlight_set(const char *name, long value) {
	if (getenv("TILEWIN_SYS_BACKLIGHT") && *getenv("TILEWIN_SYS_BACKLIGHT")) {
		char path[512];
		snprintf(path, sizeof(path), "%s/%s/brightness", backlight_root(), name);
		FILE *f = fopen(path, "w");
		if (!f) {
			return false;
		}
		fprintf(f, "%ld\n", value);
		return fclose(f) == 0;
	}
#ifdef HAVE_SDBUS
	sd_bus *bus = NULL;
	if (sd_bus_open_system(&bus) < 0) {
		return false;
	}
	sd_bus_error error = SD_BUS_ERROR_NULL;
	int ret = sd_bus_call_method(bus, "org.freedesktop.login1",
		"/org/freedesktop/login1/session/auto", "org.freedesktop.login1.Session",
		"SetBrightness", &error, NULL, "ssu", "backlight", name, (uint32_t)value);
	if (ret < 0) {
		fprintf(stderr, "tilewin-screensaver: the brightness could not be set: %s\n",
			error.message ? error.message : strerror(-ret));
	}
	sd_bus_error_free(&error);
	sd_bus_unref(bus);
	return ret >= 0;
#else
	return false;
#endif
}

/* Where what the backlight was is kept while it is dimmed. */
static char *saved_path(void) {
	char *dir = tw_state_dir();
	if (!dir) {
		return NULL;
	}
	size_t size = strlen(dir) + 32;
	char *path = malloc(size);
	snprintf(path, size, "%s/saver-brightness", dir);
	free(dir);
	return path;
}

/* A brightness a saver that was killed left dimmed: up again. */
static void restore_left(void) {
	char *path = saved_path();
	FILE *f = path ? fopen(path, "r") : NULL;
	if (f) {
		char name[64];
		long was, set;
		if (fscanf(f, "%63s %ld %ld", name, &was, &set) == 3) {
			// only when nobody changed it since: else it is what someone wants now
			char dir[512];
			snprintf(dir, sizeof(dir), "%s/%s", backlight_root(), name);
			if (read_long(dir, "brightness") == set) {
				backlight_set(name, was);
			}
		}
		fclose(f);
		unlink(path);
	}
	free(path);
}

static void dim(int percent) {
	long now, max;
	if (sp.dimmed || !backlight_find(sp.light, sizeof(sp.light), &now, &max)) {
		return;
	}
	long target = now * percent / 100;
	if (target < 1) {
		target = 1; // dark, but not off
	}
	if (target >= now) {
		return;
	}
	char *path = saved_path();
	FILE *f = path ? fopen(path, "w") : NULL;
	if (f) {
		fprintf(f, "%s %ld %ld\n", sp.light, now, target);
		fclose(f);
	}
	free(path);
	if (backlight_set(sp.light, target)) {
		sp.was = now;
		sp.set = target;
		sp.dimmed = true;
	}
}

static void undim(void) {
	if (!sp.dimmed) {
		return;
	}
	sp.dimmed = false;
	backlight_set(sp.light, sp.was);
	char *path = saved_path();
	if (path) {
		unlink(path);
	}
	free(path);
}

/* ---------- the kinds of cores ---------- */

static bool cpu_list(const char *kind, cpu_set_t *set) {
	const char *root = getenv("TILEWIN_SYS_CPU");
	char path[512];
	snprintf(path, sizeof(path), "%s/%s/cpus", root && *root ? root : "/sys/devices", kind);
	FILE *f = fopen(path, "r");
	if (!f) {
		return false;
	}
	char line[512];
	bool ok = fgets(line, sizeof(line), f) != NULL;
	fclose(f);
	CPU_ZERO(set);
	int count = 0;
	for (char *part = ok ? strtok(line, ",\n") : NULL; part; part = strtok(NULL, ",\n")) {
		int a, b;
		int n = sscanf(part, "%d-%d", &a, &b);
		if (n < 1) {
			continue;
		}
		if (n == 1) {
			b = a;
		}
		for (int c = a; c <= b && c < CPU_SETSIZE; c++) {
			CPU_SET(c, set);
			count++;
		}
	}
	return count > 0;
}

bool saver_power_hybrid_cpu(void) {
	cpu_set_t a, b;
	return cpu_list("cpu_core", &a) && cpu_list("cpu_atom", &b);
}

/* Every thread of the saver (Blizzard works out its frost on one of its own). */
static void set_affinity(const cpu_set_t *set) {
	DIR *d = opendir("/proc/self/task");
	if (!d) {
		sched_setaffinity(0, sizeof(*set), set);
		return;
	}
	struct dirent *de;
	while ((de = readdir(d))) {
		if (de->d_name[0] != '.') {
			sched_setaffinity(atoi(de->d_name), sizeof(*set), set);
		}
	}
	closedir(d);
}

static void apply_cores(int kind) {
	if (kind == sp.cores) {
		return;
	}
	cpu_set_t p, e, all;
	if (!cpu_list("cpu_core", &p) || !cpu_list("cpu_atom", &e)) {
		sp.cores = kind; // one kind of core: nothing to choose
		return;
	}
	if (kind == 1) {
		set_affinity(&p);
	} else if (kind == 2) {
		set_affinity(&e);
	} else {
		CPU_OR(&all, &p, &e);
		set_affinity(&all);
	}
	sp.cores = kind;
}

/* ---------- looking ---------- */

void saver_power_init(const struct saver_options *options) {
	sp.options = options;
	restore_left();
	saver_power_check();
}

bool saver_power_check(void) {
	bool has_battery, on_battery;
	tw_power_source(tw_power_supply_dir(), &has_battery, &on_battery);
	if (sp.checked && on_battery == sp.on_battery) {
		return false;
	}
	sp.checked = true;
	sp.on_battery = on_battery;
	const struct saver_options *o = sp.options;
	sp.fps = on_battery ? o->max_fps_battery : o->max_fps;
	apply_cores(on_battery ? o->cores_battery : o->cores);
	if (on_battery && o->dim_battery > 0 && o->dim_battery < 100) {
		dim(o->dim_battery);
	} else {
		undim();
	}
	return true;
}

int saver_power_fps(void) {
	return sp.fps;
}

void saver_power_finish(void) {
	undim();
}
