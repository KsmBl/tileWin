/*
 * The quick settings (quicksettings.c) and their looks for the themes of other
 * eras (qs_looks.c): the state they show and the boxes they are clicked in.
 * Every look fills in the same boxes, so the clicks, dragging and keyboard
 * walking are the same for all.
 */
#ifndef TW_PANEL_QS_H
#define TW_PANEL_QS_H

#include <cairo.h>
#include "flyout.h"
#include "popup.h"

#define QS_WIDTH 360
#define PAD 16
#define TILE_H 48
#define LABEL_H 24
#define TILE_GAP 8
#define MORE_W 30
#define SLIDER_ROW 44
#define FOOTER_H 48

enum qs_tile {
	QT_WIFI,
	QT_BLUETOOTH,
	QT_AIRPLANE,
	QT_DND,
	QT_NIGHT,
	QT_TILE,
	QT_COUNT,
};

enum qs_drag {
	QD_NONE,
	QD_VOLUME,
	QD_BRIGHTNESS,
};

struct qs {
	struct panel *panel;
	struct popup *popup;
	struct popup_anchor anchor;
	double px, py;
	bool inside;

	bool have_nmcli, wifi_on;
	char ssid[128];
	bool audio, muted;
	int volume;
	bool backlight;
	int brightness; // 0-100 of the backlight, then the boost up to brightness_max
	int brightness_max; // 100, or TW_BOOST_MAX while the night light can boost
	int backlight_set; // percentage of the backlight last read or set
	bool battery, charging;
	int capacity;

	struct pbox tiles[QT_COUNT], more[QT_COUNT];
	struct pbox volume_icon, volume_slider, volume_more, brightness_slider;
	struct pbox battery_box, settings_box;
	struct pbox close_box; // the Close button of the dialog looks
	struct pbox close_title; // and the close box of their title bar, not walked to
	bool measuring; // drawn only to know the height: no hotspots

	enum qs_drag drag;
	int drag_value;
	bool drag_dirty;
	struct loop_timer *drag_timer, *requery_timer;
	struct proc *proc;
};

enum qs_look {
	QL_FLUENT,   // Windows 11: buttons over sliders (quicksettings.c)
	QL_TILES,    // Windows 10: the quick actions of the Action Center
	QL_CHARMS,   // Windows 8: the Settings charm
	QL_MOBILITY, // Windows Vista and 7: the Mobility Center
	QL_TASKPANE, // Windows XP: the task pane of the folders
	QL_DIALOG,   // Windows 95 and before: a dialog with group boxes
	QL_GEM,      // Atari ST: a GEM dialog
	QL_CONSOLE,  // Starship Console: blocks of colour
};

struct tile_state {
	bool on, enabled, has_more;
	const char *name;  // Wi-Fi
	const char *label; // the network or device when there is one, else the name
};

enum qs_look qs_look_for(struct panel *panel);
/* The width, and the height of the content of a look other than QL_FLUENT. */
int qs_look_width(enum qs_look look);
int qs_look_height(struct qs *q, enum qs_look look);
void qs_look_render(struct qs *q, struct popup *p, cairo_t *cr, enum qs_look look);

void qs_tile_state(struct qs *q, enum qs_tile t, struct tile_state *ts);
/* Off, On, the network, Unavailable... */
const char *qs_tile_status(struct qs *q, enum qs_tile t, const struct tile_state *ts);
bool qs_hovered(struct qs *q, struct pbox b);
/* A place for the keyboard to walk to, in the order of the clicks. */
void qs_stop(struct qs *q, struct popup *p, struct pbox b, int kind, int id);
void qs_draw_tile_icon(struct qs *q, cairo_t *cr, enum qs_tile t, double x, double y,
	double s, uint32_t color);
void qs_draw_chevron(cairo_t *cr, double cx, double cy, double s, uint32_t color);
void qs_draw_gear(cairo_t *cr, double cx, double cy, double r, uint32_t color);
uint32_t qs_boost_color(struct panel *panel, const struct fly_style *st);
int qs_volume_shown(struct qs *q);
int qs_brightness_shown(struct qs *q);

enum {
	QH_TILE = 1,
	QH_MORE,
	QH_MUTE,
	QH_VOLUME,
	QH_VOLUME_MORE,
	QH_BRIGHTNESS,
	QH_BATTERY,
	QH_SETTINGS,
	QH_CLOSE,
};

#endif
