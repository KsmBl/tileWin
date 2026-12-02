#define _GNU_SOURCE
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include "log.h"
#include "panel.h"
#include "tw_paths.h"
#include "twconf.h"
#include "stringop.h"
#include "tw_desktop.h"

/* ---------- desktop entry cache ---------- */

static list_t *entries = NULL;
static time_t scanned_at = 0;
static time_t newest_dir_mtime = 0;

static time_t dirs_mtime(void) {
	const char *home = getenv("HOME");
	char *paths[4] = { 0 };
	paths[0] = strdup("/usr/share/applications");
	paths[1] = strdup("/usr/local/share/applications");
	paths[2] = home ? format_str("%s/.local/share/applications", home) : NULL;
	paths[3] = strdup("/var/lib/flatpak/exports/share/applications");
	time_t newest = 0;
	for (int i = 0; i < 4; i++) {
		struct stat st;
		if (paths[i] && stat(paths[i], &st) == 0 && st.st_mtime > newest) {
			newest = st.st_mtime;
		}
		free(paths[i]);
	}
	return newest;
}

list_t *apps_get(void) {
	time_t now = time(NULL);
	if (entries && now - scanned_at < 10) {
		return entries;
	}
	time_t mtime = dirs_mtime();
	if (entries && mtime == newest_dir_mtime) {
		scanned_at = now;
		return entries;
	}
	tw_desktop_list_free(entries);
	entries = tw_desktop_scan();
	scanned_at = now;
	newest_dir_mtime = mtime;
	return entries;
}

struct tw_desktop_entry *apps_find(const char *id) {
	if (!id || !*id) {
		return NULL;
	}
	list_t *all = apps_get();
	size_t len = strlen(id);
	for (int i = 0; i < all->length; i++) {
		struct tw_desktop_entry *e = all->items[i];
		if (strcmp(e->id, id) == 0) {
			return e;
		}
	}
	for (int i = 0; i < all->length; i++) {
		struct tw_desktop_entry *e = all->items[i];
		size_t idlen = strlen(e->id);
		if (idlen == len + 8 && strncasecmp(e->id, id, len) == 0) {
			return e;
		}
		if (e->startup_wm_class && strcasecmp(e->startup_wm_class, id) == 0) {
			return e;
		}
	}
	for (int i = 0; i < all->length; i++) {
		struct tw_desktop_entry *e = all->items[i];
		size_t idlen = strlen(e->id) - 8;
		if (idlen > len && e->id[idlen - len - 1] == '.' &&
				strncasecmp(e->id + idlen - len, id, len) == 0) {
			return e;
		}
	}
	return NULL;
}

const char *apps_display_name(const char *app_id) {
	struct tw_desktop_entry *e = apps_find(app_id);
	return e ? e->name : app_id;
}

/*
 * The app popup that opens this app wherever it is started from (its block in
 * popups.conf says "everywhere yes"); NULL when it opens as a window. The file
 * is read again when it changed.
 */
const char *apps_popup_for(const struct tw_desktop_entry *entry) {
	static char *names[64], *apps[64];
	static int count;
	static struct timespec seen;
	static off_t seen_size = -1;
	if (!entry || !entry->id) {
		return NULL;
	}
	char *dir = tw_config_dir();
	char *path = dir ? format_str("%s/popups.conf", dir) : NULL;
	free(dir);
	struct stat st;
	bool there = path && stat(path, &st) == 0;
	if (!there) {
		st.st_size = -2;
		st.st_mtim = (struct timespec){ 0 };
	}
	if (st.st_size != seen_size || st.st_mtim.tv_sec != seen.tv_sec ||
			st.st_mtim.tv_nsec != seen.tv_nsec) {
		for (int i = 0; i < count; i++) {
			free(names[i]);
			free(apps[i]);
		}
		count = 0;
		seen = st.st_mtim;
		seen_size = st.st_size;
		struct twconf_node *root = there ? twconf_parse_file(path, NULL) : NULL;
		for (int i = 0; root && i < twconf_count(root) && count < 64; i++) {
			struct twconf_node *n = twconf_at(root, i);
			const char *app = twconf_value(n, "app");
			if (strcmp(n->name, "popup") == 0 && n->argc > 0 && app &&
					twconf_parse_bool(twconf_value(n, "everywhere"), false)) {
				names[count] = strdup(n->argv[0]);
				apps[count++] = strdup(app);
			}
		}
		twconf_free(root);
	}
	free(path);
	for (int i = 0; i < count; i++) {
		if (strcmp(apps[i], entry->id) == 0) {
			return names[i];
		}
	}
	return NULL;
}

void apps_launch(struct panel *panel, const struct tw_desktop_entry *entry) {
	const char *popup = apps_popup_for(entry);
	if (popup) {
		ipc_panel_commandf(panel, "popup toggle %s", popup);
		return;
	}
	char *cmd = tw_desktop_exec_command(entry);
	if (!cmd) {
		return;
	}
	if (entry->terminal && panel->config && panel->config->terminal) {
		char *wrapped = format_str("%s %s", panel->config->terminal, cmd);
		free(cmd);
		cmd = wrapped;
	}
	ipc_panel_commandf(panel, "exec %s", cmd);
	free(cmd);
}

/* ---------- icon cache ---------- */

/*
 * Icons by name (or app) and size, found by a hash and dropped the least
 * recently used first. It holds what a start menu of hundreds of apps shows at
 * several sizes: one of 300 that dropped the oldest half when full had the
 * icons of a long app list (loaded, many of them from SVG) dropped and loaded
 * again while they were on the screen. Surfaces are used during a frame only,
 * never kept elsewhere, and a frame uses far fewer than the cache holds.
 */
#define ICON_BUCKETS 1024
#define ICON_MAX 2048

struct icon_entry {
	struct icon_entry *next;              // in its bucket
	struct icon_entry *newer, *older;     // by last use
	uint32_t hash;
	int size;
	cairo_surface_t *surface;
	char key[];
};

static struct {
	struct icon_entry *buckets[ICON_BUCKETS];
	struct icon_entry *newest, *oldest;
	int count;
} icons;

static uint32_t icon_hash(const char *key, int size) {
	uint32_t h = 2166136261u ^ (uint32_t)size;
	for (; *key; key++) {
		h = (h ^ (uint8_t)*key) * 16777619u;
	}
	return h;
}

static void icon_unlink_use(struct icon_entry *e) {
	if (e->newer) {
		e->newer->older = e->older;
	} else {
		icons.newest = e->older;
	}
	if (e->older) {
		e->older->newer = e->newer;
	} else {
		icons.oldest = e->newer;
	}
	e->newer = e->older = NULL;
}

static void icon_mark_used(struct icon_entry *e) {
	e->older = icons.newest;
	e->newer = NULL;
	if (icons.newest) {
		icons.newest->newer = e;
	}
	icons.newest = e;
	if (!icons.oldest) {
		icons.oldest = e;
	}
}

static void icon_drop(struct icon_entry *e) {
	struct icon_entry **at = &icons.buckets[e->hash % ICON_BUCKETS];
	while (*at && *at != e) {
		at = &(*at)->next;
	}
	if (*at) {
		*at = e->next;
	}
	icon_unlink_use(e);
	if (e->surface) {
		cairo_surface_destroy(e->surface);
	}
	free(e);
	icons.count--;
}

void apps_icon_cache_clear(void) {
	while (icons.oldest) {
		icon_drop(icons.oldest);
	}
}

static cairo_surface_t *cache_lookup(const char *key, int size, bool *found) {
	uint32_t hash = icon_hash(key, size);
	for (struct icon_entry *e = icons.buckets[hash % ICON_BUCKETS]; e; e = e->next) {
		if (e->hash == hash && e->size == size && strcmp(e->key, key) == 0) {
			if (e != icons.newest) {
				icon_unlink_use(e);
				icon_mark_used(e);
			}
			*found = true;
			return e->surface;
		}
	}
	*found = false;
	return NULL;
}

static void cache_store(const char *key, int size, cairo_surface_t *surface) {
	while (icons.count >= ICON_MAX && icons.oldest) {
		icon_drop(icons.oldest);
	}
	size_t len = strlen(key) + 1;
	struct icon_entry *e = calloc(1, sizeof(*e) + len);
	if (!e) {
		return; // the caller still draws it: not cached, then
	}
	memcpy(e->key, key, len);
	e->size = size;
	e->surface = surface;
	e->hash = icon_hash(key, size);
	e->next = icons.buckets[e->hash % ICON_BUCKETS];
	icons.buckets[e->hash % ICON_BUCKETS] = e;
	icon_mark_used(e);
	icons.count++;
}

static const char *icon_theme(struct panel *panel) {
	return tw_theme_str(panel->theme, "icons.theme", "hicolor");
}

cairo_surface_t *apps_icon(struct panel *panel, const char *name, int size) {
	if (!name || !*name) {
		return NULL;
	}
	char key[512];
	snprintf(key, sizeof(key), "n:%s", name);
	bool found;
	cairo_surface_t *s = cache_lookup(key, size, &found);
	if (found) {
		return s;
	}
	s = tw_icon_load(name, size, icon_theme(panel));
	cache_store(key, size, s);
	return s;
}

cairo_surface_t *apps_icon_for_window(struct panel *panel, struct pwindow *win, int size) {
	if (!win->app_id || !*win->app_id) {
		return NULL;
	}
	char key[512];
	snprintf(key, sizeof(key), "a:%s", win->app_id);
	bool found;
	cairo_surface_t *s = cache_lookup(key, size, &found);
	if (found) {
		return s;
	}
	struct tw_desktop_entry *entry = apps_find(win->app_id);
	if (entry && entry->icon) {
		s = tw_icon_load(entry->icon, size, icon_theme(panel));
	}
	if (!s) {
		s = tw_icon_load_for_app(win->app_id, size, icon_theme(panel));
	}
	cache_store(key, size, s);
	return s;
}

int apps_match_score(const struct tw_desktop_entry *e, const char *q) {
	if (!q || !*q) {
		return 1;
	}
	if (strncasecmp(e->name, q, strlen(q)) == 0) {
		return 5;
	}
	if (strcasestr(e->name, q)) {
		return 4;
	}
	if (e->generic_name && strcasestr(e->generic_name, q)) {
		return 3;
	}
	if (e->keywords && strcasestr(e->keywords, q)) {
		return 2;
	}
	if (e->exec && strcasestr(e->exec, q)) {
		return 1;
	}
	return 0;
}
