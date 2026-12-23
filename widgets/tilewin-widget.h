/*
 * tileWin code widgets: widgets for the taskbar and the desktop written in C.
 *
 * A widget is one C file in ~/.config/tileWin/widgets, <name>.c. The taskbar
 * compiles it to a shared object when it starts and again whenever the file is
 * saved, loads it and shows it wherever "code:<name>" is placed: in a section
 * of the taskbar or on the desktop. README.md beside the examples says it all;
 * in short, the file defines one tw_widget_class:
 *
 *   #include <tilewin-widget.h>
 *
 *   static void draw(struct tw_widget *w, void *state, cairo_t *cr,
 *           double width, double height) {
 *       tw_widget_set_source(w, cr, TW_COLOR_TEXT);
 *       tw_widget_text(w, cr, "Hello", 0, 0, width, height, 0, TW_TEXT_CENTER);
 *   }
 *
 *   TW_WIDGET_CLASS = {
 *       .api = TW_WIDGET_API,
 *       .draw = draw,
 *   };
 *
 * Everything runs in the taskbar's process, on its one thread: a widget must
 * not block (no sleeping, no waiting for the network) and must not crash. One
 * that crashed the taskbar is not loaded again until its file is saved again.
 */
#ifndef TILEWIN_WIDGET_H
#define TILEWIN_WIDGET_H

#include <cairo.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * 2 added the widget's own entries in its right-click menu (menu, menu_chosen);
 * a widget written for 1 still loads.
 */
#define TW_WIDGET_API 2

/* One placed widget: on the taskbar of a screen, or a card on the desktop. */
struct tw_widget;
/* The widget's own part of its right-click menu, while menu() fills it. */
struct tw_menu;

struct tw_widget_class {
	int api; // TW_WIDGET_API, the version of this header it was written for
	// how many bytes of state each placed widget gets, zeroed; handed to every function
	size_t state_size;
	// update() is called every so many milliseconds (0: never), and the widget drawn after
	int interval_ms;

	void (*init)(struct tw_widget *w, void *state);
	void (*destroy)(struct tw_widget *w, void *state); // also before a new build takes over
	void (*update)(struct tw_widget *w, void *state);

	/*
	 * Its width on the taskbar, which is height pixels high; without this
	 * function, as wide as high. On the desktop the card's size is set in
	 * the settings (2 x 2 cells by default).
	 */
	int (*width)(struct tw_widget *w, void *state, int height);
	/* Draws it in 0, 0 to width, height; the background is drawn already. */
	void (*draw)(struct tw_widget *w, void *state, cairo_t *cr, double width, double height);

	/*
	 * A button pressed on it at x, y (from its top left corner): TW_BUTTON_*.
	 * True when it did something; false leaves the click to tileWin (the right
	 * button then opens the menu of the widget).
	 */
	bool (*click)(struct tw_widget *w, void *state, int button, double x, double y);
	/* The wheel: -1 up, 1 down. */
	void (*scroll)(struct tw_widget *w, void *state, int direction);
	/* The tooltip, allocated with malloc (tileWin frees it); NULL for none. */
	char *(*tooltip)(struct tw_widget *w, void *state);

	/* ---- api 2 ---- */
	/*
	 * Its own entries at the top of its right-click menu, above tileWin's
	 * (Widget settings, Remove widget, ...): tw_menu_add each one. Called each
	 * time the menu opens.
	 */
	void (*menu)(struct tw_widget *w, void *state, struct tw_menu *menu);
	/* The entry of that id was chosen; the widget is drawn again after. */
	void (*menu_chosen)(struct tw_widget *w, void *state, int id);
};

/* The one class of the file, which the taskbar looks for. */
#define TW_WIDGET_CLASS const struct tw_widget_class tw_widget_class

enum {
	TW_BUTTON_LEFT = 1,
	TW_BUTTON_MIDDLE = 2,
	TW_BUTTON_RIGHT = 3,
};

/* The colors of the theme where the widget is (the taskbar or the card on the desktop). */
enum tw_color {
	TW_COLOR_TEXT,
	TW_COLOR_DIM,      // text that matters less
	TW_COLOR_ACCENT,   // the accent of the theme: bars, what is on
	TW_COLOR_TRACK,    // the empty part of a bar
	TW_COLOR_WARNING,  // orange
	TW_COLOR_CRITICAL, // red
};

enum {
	TW_TEXT_LEFT = 0,
	TW_TEXT_CENTER = 1 << 0,
	TW_TEXT_RIGHT = 1 << 1,
	TW_TEXT_BOLD = 1 << 2,
	TW_TEXT_TOP = 1 << 3, // at the top of the box instead of in its middle
};

/* ---------- what tileWin does for a widget ---------- */

/* Drawn again soon, after its state changed outside update(). */
void tw_widget_redraw(struct tw_widget *w);
/* Its name: what follows "code:", e.g. "moon" or "moon:2" for a second one. */
const char *tw_widget_name(struct tw_widget *w);
/*
 * Whether it is drawn as a card on the desktop; false on the taskbar, and on
 * the desktop in the style "Like on the taskbar", which draws it as there.
 */
bool tw_widget_on_desktop(struct tw_widget *w);
/*
 * How big to draw: 1 on the taskbar; on the desktop the size of a cell of the
 * grid against one of 100 pixels, so text of 13 * scale fits the card as it grows.
 */
double tw_widget_scale(struct tw_widget *w);

/* A color of the theme, 0xRRGGBBAA. */
uint32_t tw_widget_color(struct tw_widget *w, enum tw_color color);
/* The color as the source of cr, for the next fill, stroke or text. */
void tw_widget_set_source(struct tw_widget *w, cairo_t *cr, enum tw_color color);

/*
 * Text in the font of the theme, in the color of cr's source, in the box at x,
 * y of width and height: in the middle of its height (TW_TEXT_TOP: at its top),
 * at its left, center or right, shortened with … when it is too long. size in
 * pixels, 0 for the size of the taskbar's text.
 */
void tw_widget_text(struct tw_widget *w, cairo_t *cr, const char *text, double x, double y,
	double width, double height, double size, int flags);
/* How wide the text would be, in pixels. */
double tw_widget_text_width(struct tw_widget *w, cairo_t *cr, const char *text, double size,
	int flags);

/*
 * An option of its block in taskbar.conf ("widget code:moon { hemisphere south }"),
 * or on the desktop of its entry in desktop_widgets, which wins; fallback if none.
 */
const char *tw_widget_option(struct tw_widget *w, const char *key, const char *fallback);

/*
 * A command of tileWin, as on_click takes them: "exec notify-send Done" runs a
 * program, "panel calendar" opens a part of the taskbar, any other one is a
 * command of the window manager ("workspace 2").
 */
void tw_widget_command(struct tw_widget *w, const char *command);

/*
 * An entry of the widget's own part of its right-click menu (api 2): label,
 * the id menu_chosen gets, and a check mark before it when checked.
 */
void tw_menu_add(struct tw_menu *menu, const char *label, int id, bool checked);
/* A line between its entries. */
void tw_menu_separator(struct tw_menu *menu);

#endif
