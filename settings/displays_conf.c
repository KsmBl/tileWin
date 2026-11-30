#include <string.h>
#include "displays_conf.h"

/*
 * displays.conf of the Screen page: see displays_conf.h. A line is
 * output "<id>" <what>, the id being "make model serial" or a connector.
 */

#define DISPLAYS_CONF_NOTE "# Written by tileWin Settings (Screen). Changes made here are " \
	"replaced\n# when the display settings are changed there. Screens not attached " \
	"when that was\n# done keep their lines, so a screen turned off stays off.\n"

/* The id a line names, or NULL when it is no output line. */
static char *line_id(const char *line) {
	while (*line == ' ' || *line == '\t') {
		line++;
	}
	if (!g_str_has_prefix(line, "output ")) {
		return NULL;
	}
	line += strlen("output ");
	while (*line == ' ') {
		line++;
	}
	if (*line == '"') {
		const char *end = strchr(line + 1, '"');
		return end ? g_strndup(line + 1, end - line - 1) : NULL;
	}
	size_t len = strcspn(line, " \t");
	return len ? g_strndup(line, len) : NULL;
}

static bool is_present(GPtrArray *present, const char *id) {
	for (guint i = 0; present && i < present->len; i++) {
		if (strcmp(present->pdata[i], id) == 0) {
			return true;
		}
	}
	return false;
}

char *displays_conf_text(const char *old_text, GPtrArray *lines, GPtrArray *present) {
	GString *text = g_string_new(DISPLAYS_CONF_NOTE);
	for (guint i = 0; lines && i < lines->len; i++) {
		g_string_append_printf(text, "%s\n", (const char *)lines->pdata[i]);
	}
	char **old = g_strsplit(old_text ? old_text : "", "\n", -1);
	for (char **l = old; *l; l++) {
		char *id = line_id(*l);
		if (id && !is_present(present, id)) {
			g_string_append_printf(text, "%s\n", *l);
		}
		g_free(id);
	}
	g_strfreev(old);
	return g_string_free(text, FALSE);
}

void displays_place_beside(const struct displays_rect *others, guint count, int *x, int *y) {
	*x = 0;
	*y = 0;
	for (guint i = 0; i < count; i++) {
		int right = others[i].x + others[i].width;
		if (i == 0 || right > *x) {
			*x = right;
			*y = others[i].y;
		}
	}
}
