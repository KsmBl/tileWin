#ifndef _TW_DISPLAYS_CONF_H
#define _TW_DISPLAYS_CONF_H
#include <stdbool.h>
#include <glib.h>

/*
 * The text of displays.conf: a note who wrote it, the lines of the screens
 * attached now (lines, "output \"<id>\" ..."), and the lines of old_text whose
 * screen is not attached now, so a screen turned off stays off when it is
 * plugged in again. present holds every name a screen attached now goes by
 * (its make, model and serial, and its connector); a line naming one of them
 * is replaced. old_text may be NULL.
 */
char *displays_conf_text(const char *old_text, GPtrArray *lines, GPtrArray *present);

struct displays_rect {
	int x, y, width, height;
};

/* Where a screen turned on again goes: right of the others, at the top of the
 * rightmost one; 0,0 when there are none. */
void displays_place_beside(const struct displays_rect *others, guint count, int *x, int *y);

#endif
