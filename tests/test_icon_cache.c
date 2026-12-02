/*
 * The taskbar's icon cache (panel/apps.c): an icon shown again is not loaded
 * again, a long list of apps at several sizes fits, the least recently used
 * goes first when it is full, and clearing it lets go of every surface.
 * Loading is counted by a stand-in for the icon loader, put in place of the
 * real one by the linker (--wrap).
 */
#include <cairo.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include "panel.h"
#include "tw_desktop.h"

static int loads;
static cairo_surface_t *last_loaded;

cairo_surface_t *__wrap_tw_icon_load(const char *name, int size, const char *theme) {
	loads++;
	last_loaded = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
	return last_loaded;
}

cairo_surface_t *__wrap_tw_icon_load_for_app(const char *app_id, int size,
		const char *theme) {
	return __wrap_tw_icon_load(app_id, size, theme);
}

bool ipc_panel_commandf(struct panel *panel, const char *fmt, ...) {
	return true;
}

static int failures;

static void check(bool ok, const char *what) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) {
		failures++;
	}
}

static cairo_surface_t *icon(struct panel *panel, int i, int size) {
	char name[32];
	snprintf(name, sizeof(name), "app-%d", i);
	return apps_icon(panel, name, size);
}

int main(void) {
	struct panel panel = { 0 };
	static const int sizes[] = { 16, 24, 32 };

	cairo_surface_t *a = icon(&panel, 1, 16);
	cairo_surface_t *b = icon(&panel, 1, 16);
	check(a && a == b && loads == 1, "the same icon again comes from the cache");
	icon(&panel, 1, 32);
	check(loads == 2, "another size of it is an icon of its own");
	apps_icon_cache_clear();

	// a start menu of 600 apps at three sizes, shown twice
	loads = 0;
	for (int round = 0; round < 2; round++) {
		for (int i = 0; i < 600; i++) {
			for (int s = 0; s < 3; s++) {
				icon(&panel, i, sizes[s]);
			}
		}
	}
	char what[128];
	snprintf(what, sizeof(what), "600 apps at 3 sizes are loaded once, shown twice (%d loads)",
		loads);
	check(loads == 1800, what);

	// full: the one used just now stays, the one used longest ago goes
	apps_icon_cache_clear();
	loads = 0;
	for (int i = 0; i < 2048; i++) { // as many as it holds
		icon(&panel, i, 48);
	}
	icon(&panel, 0, 48); // used again: now the newest
	int before = loads;
	icon(&panel, 5000, 48); // one more: the oldest goes, that is app-1
	icon(&panel, 0, 48);
	check(loads == before + 1, "the icon used again stays when the cache is full");
	icon(&panel, 1, 48);
	check(loads == before + 2, "the icon used longest ago was the one dropped");

	// clearing lets go of the surfaces it holds
	apps_icon_cache_clear();
	cairo_surface_t *held = icon(&panel, 7, 16);
	cairo_surface_reference(held);
	check(cairo_surface_get_reference_count(held) == 2, "the cache holds its surface");
	apps_icon_cache_clear();
	check(cairo_surface_get_reference_count(held) == 1, "clearing the cache lets go of it");
	cairo_surface_destroy(held);

	if (failures) {
		printf("%d failed\n", failures);
		return 1;
	}
	printf("all passed\n");
	return 0;
}
