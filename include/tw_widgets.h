#ifndef _TW_WIDGETS_H
#define _TW_WIDGETS_H
#include <stdbool.h>
#include <stddef.h>

/*
 * The one list of widgets. Every widget the taskbar and the desktop can show is
 * described here once: what it is called, where it can go and which options it
 * takes. The taskbar draws a widget the same way in both places, and the
 * settings app builds its lists and dialogs from this, so a widget and its
 * options are never described in two places that could drift apart.
 */

struct tw_widget_option {
	const char *key, *title, *hint;
	const char *const *choices; // NULL for free text
};

enum tw_widget_flags {
	TW_WIDGET_TASKBAR = 1 << 0, // can sit in a section of the taskbar
	TW_WIDGET_DESKTOP = 1 << 1, // can sit on the desktop
	TW_WIDGET_STATUS = 1 << 2,  // belongs to the notification area of the taskbar
	TW_WIDGET_UNLISTED = 1 << 3, // made another way, not picked from the list (scripts)
};

/*
 * A way a widget can look on the desktop. It takes columns x rows cells of the
 * grid the desktop icons sit in; 0 columns makes it as wide as it needs.
 */
struct tw_widget_style {
	const char *name, *title;
	int columns, rows;
};

struct tw_widget_info {
	const char *type, *title, *description;
	unsigned flags;
	const struct tw_widget_option *options; // ends with an entry without a key
	/* Its looks on the desktop, the default first; ends with an entry without a name. */
	const struct tw_widget_style *styles;
};

/*
 * The icons the status icons widget (status) can show, in the order "show"
 * lists them (widget status { show network volume battery }), and the popup a
 * click opens: one (quick settings for all), each (the icon's own flyout) or
 * theme (as the theme has it, panel.quick_settings).
 */
struct tw_status_item {
	const char *id, *title;
};
extern const struct tw_status_item tw_status_items[];
extern const size_t tw_status_item_count;
#define TW_STATUS_SHOW "network bluetooth volume battery"

extern const struct tw_widget_info tw_widgets[];
extern const size_t tw_widget_count;

/* How the Claude and the Codex widget look on the taskbar and on the desktop, each its own. */
extern const struct tw_widget_option tw_claude_taskbar_look[];
extern const struct tw_widget_option tw_claude_desktop_look[];

/*
 * The look of a widget that has one of its own for each place (the Claude,
 * kernel and ports widgets): the options of the taskbar or of the desktop; NULL for none.
 */
const struct tw_widget_option *tw_widget_look(const char *type, bool desktop);

/*
 * What the settings call a choice of an option ("week": "Chart of the
 * week"), the choice itself when it has no name; of choice NULL, the default
 * when it has a name, else NULL.
 */
const char *tw_widget_choice_label(const char *key, const char *choice);

/* The mouse actions every widget takes. */
extern const struct tw_widget_option tw_widget_events[];
/* Where a widget on the desktop sits, in its block of "desktop_widgets". */
extern const struct tw_widget_option tw_widget_desktop_options[];

/* The desktop style of that name, or the default one when there is none. */
const struct tw_widget_style *tw_widget_style_find(const struct tw_widget_info *info,
	const char *name);

/*
 * The style a widget gets when it is put on the desktop, one it draws itself
 * (widget_impl.draw_gadget, e.g. the Claude widget's list); NULL keeps the default.
 */
const char *tw_widget_desktop_style(const char *type);

/* The widget of that type, or of the type in "type:name" (code:moon). */
const struct tw_widget_info *tw_widget_find(const char *type_or_name);

/*
 * A Claude Code or Codex widget of an older config (claude, codex:2): the AI
 * agent usage widget ("agents") replaces them, one for all accounts.
 */
bool tw_widget_replaced_by_agents(const char *name);

#endif
