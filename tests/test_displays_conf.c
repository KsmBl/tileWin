/*
 * displays.conf, as the Screen page writes it: the lines of the screens
 * attached now, and the lines of screens not attached now kept from before, so
 * a screen turned off there stays off when it is plugged in again later. And
 * where a screen turned on again goes: to the right of the others.
 */
#include <stdio.h>
#include <string.h>
#include "displays_conf.h"

static int failures;

static void check(bool ok, const char *what) {
	if (!ok) {
		fprintf(stderr, "FAIL: %s\n", what);
		failures++;
	}
}

static GPtrArray *strings(const char *const *list) {
	GPtrArray *array = g_ptr_array_new_with_free_func(g_free);
	for (; *list; list++) {
		g_ptr_array_add(array, g_strdup(*list));
	}
	return array;
}

static bool has_line(const char *text, const char *line) {
	char **lines = g_strsplit(text, "\n", -1);
	bool found = false;
	for (char **l = lines; *l; l++) {
		found |= strcmp(*l, line) == 0;
	}
	g_strfreev(lines);
	return found;
}

int main(void) {
	const char *old =
		"# Written by tileWin Settings (Screen).\n"
		"output \"Dell U2720Q ABC123\" disable\n"
		"output \"LG 27UK 999\" enable mode 3840x2160@60.000Hz position 1920 0 scale 1.5 transform normal\n"
		"output \"DP-3\" disable\n";

	// the Dell is unplugged now; the LG and the built-in screen are attached
	GPtrArray *lines = strings((const char *[]){
		"output \"BOE 0x1390 Unknown\" enable mode 1920x1080@60.000Hz position 0 0 scale 1 transform normal",
		"output \"LG 27UK 999\" disable",
		NULL });
	GPtrArray *present = strings((const char *[]){ "BOE 0x1390 Unknown", "eDP-1",
		"LG 27UK 999", "DP-1", NULL });
	char *text = displays_conf_text(old, lines, present);

	check(g_str_has_prefix(text, "# "), "the file starts with the note who wrote it");
	check(has_line(text, "output \"LG 27UK 999\" disable"),
		"a screen attached now gets its new line");
	check(!has_line(text, "output \"LG 27UK 999\" enable mode 3840x2160@60.000Hz position 1920 0 scale 1.5 transform normal"),
		"the old line of a screen attached now goes");
	check(has_line(text, "output \"Dell U2720Q ABC123\" disable"),
		"a screen turned off and unplugged stays off");
	check(has_line(text, "output \"DP-3\" disable"),
		"the line of a connector with nothing on it stays");
	check(has_line(text, lines->pdata[0]), "the built-in screen gets its line");
	int headers = 0;
	char **split = g_strsplit(text, "\n", -1);
	for (char **l = split; *l; l++) {
		headers += g_str_has_prefix(*l, "# Written by");
	}
	g_strfreev(split);
	check(headers == 1, "the note who wrote it is there once");
	g_free(text);

	// nothing written before
	text = displays_conf_text(NULL, lines, present);
	check(has_line(text, "output \"LG 27UK 999\" disable"), "without an old file");
	g_free(text);

	// saving again keeps the kept line once, not twice
	text = displays_conf_text(old, lines, present);
	char *again = displays_conf_text(text, lines, present);
	check(strcmp(text, again) == 0, "saving twice gives the same file");
	g_free(again);
	g_free(text);

	// a screen turned on again goes to the right of the others, at the top of the rightmost
	struct displays_rect others[] = { { 0, 0, 1920, 1080 }, { 1920, -200, 2560, 1440 } };
	int x = 0, y = 0;
	displays_place_beside(others, 2, &x, &y);
	check(x == 4480 && y == -200, "a screen turned on again goes right of the others");
	displays_place_beside(NULL, 0, &x, &y);
	check(x == 0 && y == 0, "the only screen goes to 0,0");

	g_ptr_array_unref(lines);
	g_ptr_array_unref(present);
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("all checks passed\n");
	return 0;
}
