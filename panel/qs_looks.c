/*
 * The quick settings (Win+A) in the look of the theme's era, not only in its
 * colours: Windows 11's buttons over sliders are drawn by quicksettings.c, the
 * others here.
 *
 *   Windows 10       the quick actions of the Action Center: flat tiles, four
 *                    a row, the accent colour when on; sliders with a bar thumb
 *   Windows 8        the Settings charm: "Settings" in light type, the sliders,
 *                    six cells of icons, Change PC settings
 *   Windows Vista, 7 the Mobility Center: a tile each, its icon (which opens
 *                    more), its state, a button or slider and its name below
 *   Windows XP       the task pane of the folders: blue, with sections of links
 *                    (Network Tasks, Desktop Tasks, ...) under rounded headers
 *   Windows 95 to 1  a dialog: title bar, group boxes of check boxes, track
 *                    bars, Settings... and Close buttons
 *   Atari ST         the same as a GEM dialog: buttons selected in black
 *   Starship Console blocks of colour with round ends, the sliders in segments
 *
 * The theme can choose another with flyout.quick_settings_look (fluent, tiles,
 * charms, mobility, taskpane, dialog, gem or console).
 *
 * A look is one function that draws and puts down the boxes the clicks go by,
 * and returns its height; the height is found by drawing it once off screen.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include "draw.h"
#include "panel.h"
#include "qs.h"
#include "tw_volume.h"

struct ctx {
	struct qs *q;
	struct popup *p; // NULL while measuring
	struct panel *panel;
	cairo_t *cr;
	const struct fly_style *st;
	int x, y, w, h; // the content, inside the shadow; h is 0 while measuring
};

static const char *theme_style(struct panel *panel) {
	return panel->theme && panel->theme->style ? panel->theme->style : "";
}

static uint32_t bg_color(struct panel *panel) {
	const struct tw_theme *t = panel->theme;
	return tw_theme_color(t, "flyout.bg", tw_theme_color(t, "menu.bg", 0xf2f2f2ff));
}

static uint32_t with_alpha(uint32_t color, uint32_t alpha) {
	return (color & 0xffffff00) | alpha;
}

/* The family of a font in another size and weight: "Segoe UI Light 20". */
static const char *font_as(const char *font, const char *weight, int size) {
	static char buf[4][160];
	static int at;
	char *out = buf[at++ % 4];
	const char *space = strrchr(font, ' ');
	int n = space && atoi(space + 1) > 0 ? (int)(space - font) : (int)strlen(font);
	snprintf(out, sizeof(buf[0]), "%.*s%s%s %d", n, font, weight ? " " : "",
		weight ? weight : "", size);
	return out;
}

enum qs_look qs_look_for(struct panel *panel) {
	static const char *names[] = { "fluent", "tiles", "charms", "mobility", "taskpane",
		"dialog", "gem", "console" };
	const char *chosen = tw_theme_str(panel->theme, "flyout.quick_settings_look", NULL);
	for (size_t i = 0; chosen && i < sizeof(names) / sizeof(names[0]); i++) {
		if (strcmp(chosen, names[i]) == 0) {
			return (enum qs_look)i;
		}
	}
	if (panel_atari(panel)) {
		return QL_GEM;
	}
	if (panel_console(panel)) {
		return QL_CONSOLE;
	}
	const char *style = theme_style(panel);
	if (strcmp(style, "win10") == 0) {
		return QL_TILES;
	}
	if (strcmp(style, "win8") == 0) {
		return QL_CHARMS;
	}
	switch (panel_style(panel)) {
	case PS_CLASSIC:
		return QL_DIALOG;
	case PS_LUNA:
		return QL_TASKPANE;
	case PS_AERO:
		return QL_MOBILITY;
	case PS_FLAT:
		return QL_TILES;
	case PS_FLUENT:
		break;
	}
	return QL_FLUENT;
}

int qs_look_width(enum qs_look look) {
	switch (look) {
	case QL_TILES:
		return 364;
	case QL_CHARMS:
		return 346;
	case QL_MOBILITY:
		return 520;
	case QL_TASKPANE:
		return 300;
	case QL_DIALOG:
		return 350;
	case QL_GEM:
		return 380;
	case QL_CONSOLE:
		return 390;
	case QL_FLUENT:
		break;
	}
	return 360;
}

/* ---------- pieces ---------- */

static bool hovered(struct ctx *c, struct pbox b) {
	return c->p && qs_hovered(c->q, b);
}

static bool pressed(struct ctx *c, struct pbox b) {
	return c->p && popup_press_at(b.x, b.y, b.width, b.height);
}

static void text(struct ctx *c, const char *font, const char *s, double x, double y, double w,
		double h, uint32_t color, enum pd_align align) {
	pd_text(c->cr, font, s, x, y, w, h, color, align);
}

static int text_width(struct ctx *c, const char *font, const char *s) {
	int w = 0;
	pd_text_size(c->cr, font, s, &w, NULL);
	return w;
}

static void underline(struct ctx *c, const char *font, const char *s, double x, double y,
		double h, uint32_t color) {
	int w = 0, th = 0;
	pd_text_size(c->cr, font, s, &w, &th);
	pd_rect(c->cr, x, floor(y + (h - th) / 2.0) + th - 2, w, 1, color);
}

/* The icon of a button: the theme's tray icons for Wi-Fi and Bluetooth. */
static void tile_icon(struct ctx *c, enum qs_tile t, const struct tile_state *ts, double x,
		double y, double s, uint32_t color) {
	if (t == QT_WIFI) {
		ti_network(c->panel, c->cr, x, y, s, ts->on ? 4 : 0, true, ts->on && c->q->ssid[0],
			color);
	} else if (t == QT_BLUETOOTH) {
		ti_bluetooth(c->panel, c->cr, x, y, s, ts->on, ts->label != ts->name, color);
	} else {
		qs_draw_tile_icon(c->q, c->cr, t, x, y, s, color);
	}
}

/* The volume or brightness slider of each look; box as slider_value_max reads it
 * (the value runs from 10 px in to 10 px before the end). */
enum slider_kind { SK_THEME, SK_BAR, SK_GEM, SK_SEGMENTS };

static void slider(struct ctx *c, enum slider_kind kind, struct pbox b, int value, int max,
		uint32_t on) {
	cairo_t *cr = c->cr;
	const struct fly_style *st = c->st;
	uint32_t over = qs_boost_color(c->panel, st);
	if (kind == SK_THEME) {
		draw_slider_max(cr, st, b, value, max, over);
		return;
	}
	max = max < 100 ? 100 : max;
	value = value < 0 ? 0 : value > max ? max : value;
	double x = b.x + 10, w = b.width - 20, cy = b.y + b.height / 2.0;
	double kx = x + w * value / max, mx = x + w * 100 / max;
	bool beyond = max > 100;
	if (kind == SK_SEGMENTS) {
		// a row of bars, those up to the value lit, past 100 in the boost colour
		int n = (int)(w / 8);
		for (int i = 0; i < n; i++) {
			double sx = x + i * w / n;
			bool lit = sx + 3 < kx || (value > 0 && i == 0);
			bool past = beyond && sx >= mx;
			uint32_t color = lit ? (past ? over : on) : past ? 0x3a2228ff : 0x23263fff;
			pd_rect(cr, round(sx), cy - 9, 5, 18, color);
		}
		return;
	}
	if (kind == SK_GEM) {
		// GEM's slider: a box filled with grey dots, a white box to drag
		uint32_t ink = st->fg, paper = bg_color(c->panel);
		cairo_save(cr);
		cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
		pd_atari_outline(cr, x - 2, cy - 7, w + 4, 14, ink, paper, false);
		for (int yy = (int)cy - 6; yy < cy + 6; yy++) {
			for (int xx = (int)x - 1 + (yy & 1); xx < x + w + 1; xx += 2) {
				pd_rect(cr, xx, yy, 1, 1, ink);
			}
		}
		if (beyond) {
			pd_rect(cr, round(mx), cy - 10, 1, 20, ink);
		}
		pd_atari_outline(cr, round(kx) - 7, cy - 9, 15, 18, ink, paper, false);
		cairo_restore(cr);
		return;
	}
	// SK_BAR, Windows 8 and 10: a thin line, the part up to the value in the
	// accent colour, a bar standing up to drag
	uint32_t track = with_alpha(st->fg, 0x66);
	pd_rect(cr, x, cy - 1, w, 2, track);
	if (beyond) {
		pd_rect(cr, mx, cy - 1, x + w - mx, 2, with_alpha(over, 0x80));
	}
	pd_rect(cr, x, cy - 1, (beyond && kx > mx ? mx : kx) - x, 2, st->accent);
	if (beyond && kx > mx) {
		pd_rect(cr, mx, cy - 1, kx - mx, 2, over);
	}
	if (beyond) {
		pd_rect(cr, round(mx), cy - 6, 1, 12, with_alpha(st->fg, 0x90));
	}
	cairo_new_path(cr);
	pd_rounded(cr, kx - 4, cy - 11, 8, 22, 4);
	pd_color(cr, hovered(c, b) ? st->fg : beyond && value > 100 ? over : st->accent);
	cairo_fill(cr);
}

/* ---------- Windows 10: the Action Center ---------- */

static int lay_tiles(struct ctx *c) {
	struct qs *q = c->q;
	const struct fly_style *st = c->st;
	cairo_t *cr = c->cr;
	int pad = 12, gap = 4, th = 66;
	int x0 = c->x + pad, cw = c->w - 2 * pad, y = c->y + pad;
	int tw = (cw - 3 * gap) / 4;
	uint32_t off = st->dark ? 0xffffff24 : 0x0000001c;
	// six buttons, the battery and All settings
	int count = 0;
	for (int i = 0; i < QT_COUNT + 2; i++) {
		if (i == QT_COUNT && !q->battery) {
			continue;
		}
		struct pbox b = { x0 + (count % 4) * (tw + gap), y + (count / 4) * (th + gap), tw, th };
		count++;
		struct tile_state ts = { .enabled = true };
		const char *label;
		if (i < QT_COUNT) {
			qs_tile_state(q, i, &ts);
			label = ts.label;
		} else if (i == QT_COUNT) {
			static char pct[16];
			snprintf(pct, sizeof(pct), "%d%%", q->capacity);
			label = pct;
			q->battery_box = b;
		} else {
			label = "All settings";
			q->settings_box = b;
		}
		bool hover = ts.enabled && hovered(c, b);
		pd_rect(cr, b.x, b.y, b.width, b.height, ts.on ? st->accent : off);
		if (hover) {
			cairo_new_path(cr);
			cairo_rectangle(cr, b.x + 1, b.y + 1, b.width - 2, b.height - 2);
			pd_color(cr, st->dark ? 0xffffff70 : 0x00000050);
			cairo_set_line_width(cr, 2);
			cairo_stroke(cr);
		}
		if (pressed(c, b)) {
			pd_rect(cr, b.x, b.y, b.width, b.height, st->dark ? 0x00000040 : 0x00000020);
		}
		uint32_t fg = !ts.enabled ? st->dim : ts.on ? 0xffffffff : st->fg;
		if (i < QT_COUNT) {
			tile_icon(c, i, &ts, b.x + 10, b.y + 10, 18, fg);
			struct pbox main = b;
			if (ts.has_more) {
				// a strip down the right edge, so the button comes first in reading order
				q->more[i] = (struct pbox){ b.x + b.width - 22, b.y, 22, b.height };
				main.width -= 22;
				qs_draw_chevron(cr, b.x + b.width - 11, b.y + 14, 9,
					hovered(c, q->more[i]) ? fg : with_alpha(fg, 0x99));
			}
			if (ts.enabled) {
				q->tiles[i] = main;
			}
		} else if (i == QT_COUNT) {
			ti_battery(c->panel, cr, b.x + 10, b.y + 10, 18, q->capacity, q->charging, fg);
		} else {
			qs_draw_gear(cr, b.x + 19, b.y + 19, 8, fg);
		}
		// on two lines when it is long, as Airplane mode was, and up from the foot
		int lh = pd_text_wrapped(cr, st->font, label, 0, 0, b.width - 16, 2, fg, false);
		pd_text_wrapped(cr, st->font, label, b.x + 10, b.y + b.height - 6 - lh, b.width - 16, 2,
			fg, true);
	}
	y += ((count + 3) / 4) * (th + gap) - gap + 12;

	// the sliders: the icon, the slider, the number
	for (int row = 0; row < 2; row++) {
		bool volume = row == 0;
		if (!volume && !q->backlight) {
			break;
		}
		int rh = 40;
		struct pbox icon = { x0 - 6, y + (rh - 32) / 2, 32, 32 };
		struct pbox sb = { x0 + 28, y, cw - 28 - 40 - 26, rh };
		char num[16];
		if (volume) {
			if (!q->audio) {
				ti_speaker(c->panel, cr, x0, y + (rh - 20) / 2.0, 20, 0, true, st->dim);
				text(c, st->font, "No sound device", x0 + 36, y, cw - 36, rh, st->dim, PD_LEFT);
				y += rh;
				continue;
			}
			q->volume_icon = icon;
			q->volume_slider = sb;
			q->volume_more = (struct pbox){ x0 + cw - 26, y + (rh - 32) / 2, 26, 32 };
			if (hovered(c, icon)) {
				fill_hover(cr, st, icon);
			}
			ti_speaker(c->panel, cr, x0, y + (rh - 20) / 2.0, 20, qs_volume_shown(q), q->muted,
				st->fg);
			slider(c, SK_BAR, sb, qs_volume_shown(q), TW_VOLUME_MAX, 0);
			snprintf(num, sizeof(num), "%d", qs_volume_shown(q));
			if (hovered(c, q->volume_more)) {
				fill_hover(cr, st, q->volume_more);
			}
			qs_draw_chevron(cr, q->volume_more.x + 13, y + rh / 2.0, 12, st->fg);
		} else {
			q->brightness_slider = sb;
			ti_brightness(c->panel, cr, x0, y + (rh - 20) / 2.0, 20, st->fg);
			slider(c, SK_BAR, sb, qs_brightness_shown(q), q->brightness_max, 0);
			snprintf(num, sizeof(num), "%d", qs_brightness_shown(q));
		}
		text(c, st->font, num, sb.x + sb.width, y, 36, rh, st->fg, PD_CENTER);
		y += rh;
	}
	return y + 8 - c->y;
}

/* ---------- Windows 8: the Settings charm ---------- */

static int lay_charms(struct ctx *c) {
	struct qs *q = c->q;
	const struct fly_style *st = c->st;
	cairo_t *cr = c->cr;
	int pad = 24;
	int x0 = c->x + pad, cw = c->w - 2 * pad, y = c->y + 18;
	uint32_t hover_bg = st->dark ? 0xffffff1f : 0x0000001a;
	text(c, font_as(st->font, "Light", 20), "Settings", x0, y, cw, 36, st->fg, PD_LEFT);
	y += 36;
	text(c, st->font, "Desktop", x0, y, cw, 20, st->dim, PD_LEFT);
	y += 32;

	// the links of the place: the power options
	if (q->battery) {
		struct pbox b = { c->x + pad - 8, y, c->w - 2 * pad + 16, 32 };
		q->battery_box = b;
		if (hovered(c, b)) {
			pd_rect(cr, b.x, b.y, b.width, b.height, hover_bg);
		}
		text(c, st->font, "Power options", x0, y, cw, 32, st->fg, PD_LEFT);
		char pct[32];
		snprintf(pct, sizeof(pct), q->charging ? "%d%%, charging" : "%d%%", q->capacity);
		text(c, st->font, pct, x0, y, cw, 32, st->dim, PD_RIGHT);
		y += 40;
	}

	// the sliders
	for (int row = 0; row < 2; row++) {
		bool volume = row == 0;
		if (!volume && !q->backlight) {
			break;
		}
		int rh = 40;
		struct pbox icon = { x0 - 6, y + (rh - 32) / 2, 32, 32 };
		struct pbox sb = { x0 + 28, y, cw - 28 - 36, rh };
		char num[16];
		if (volume) {
			if (!q->audio) {
				ti_speaker(c->panel, cr, x0, y + (rh - 20) / 2.0, 20, 0, true, st->dim);
				text(c, st->font, "No sound device", x0 + 36, y, cw - 36, rh, st->dim, PD_LEFT);
				y += rh;
				continue;
			}
			q->volume_icon = icon;
			q->volume_slider = sb;
			if (hovered(c, icon)) {
				pd_rect(cr, icon.x, icon.y, icon.width, icon.height, hover_bg);
			}
			ti_speaker(c->panel, cr, x0, y + (rh - 20) / 2.0, 20, qs_volume_shown(q), q->muted,
				st->fg);
			slider(c, SK_BAR, sb, qs_volume_shown(q), TW_VOLUME_MAX, 0);
			snprintf(num, sizeof(num), "%d", qs_volume_shown(q));
		} else {
			q->brightness_slider = sb;
			ti_brightness(c->panel, cr, x0, y + (rh - 20) / 2.0, 20, st->fg);
			slider(c, SK_BAR, sb, qs_brightness_shown(q), q->brightness_max, 0);
			snprintf(num, sizeof(num), "%d", qs_brightness_shown(q));
		}
		text(c, st->font, num, sb.x + sb.width, y, 36, rh, st->fg, PD_RIGHT);
		y += rh;
	}
	y += 16;

	// six cells: the icon, its name and what it is at; the network and Bluetooth
	// open their lists, as the network icon of the charm did
	int cell_w = (c->w - 2 * (pad - 8)) / 3, cell_h = 86;
	for (int t = 0; t < QT_COUNT; t++) {
		struct tile_state ts;
		qs_tile_state(q, t, &ts);
		struct pbox b = { c->x + pad - 8 + (t % 3) * cell_w, y + (t / 3) * cell_h, cell_w,
			cell_h };
		if (ts.enabled) {
			if (ts.has_more) {
				q->more[t] = b;
			} else {
				q->tiles[t] = b;
			}
		}
		if (ts.enabled && hovered(c, b)) {
			pd_rect(cr, b.x, b.y, b.width, b.height, hover_bg);
		}
		uint32_t fg = !ts.enabled ? st->dim : ts.on ? st->accent : st->fg;
		tile_icon(c, t, &ts, b.x + (b.width - 26) / 2.0, b.y + 10, 26, fg);
		text(c, st->font, ts.name, b.x + 2, b.y + 44, b.width - 4, 18,
			ts.enabled ? st->fg : st->dim, PD_CENTER);
		text(c, st->font, qs_tile_status(q, t, &ts), b.x + 2, b.y + 62, b.width - 4, 18, st->dim,
			PD_CENTER);
	}
	y += 2 * cell_h + 12;

	struct pbox link = { c->x + pad - 8, y, c->w - 2 * pad + 16, 36 };
	q->settings_box = link;
	if (hovered(c, link)) {
		pd_rect(cr, link.x, link.y, link.width, link.height, hover_bg);
	}
	text(c, st->font, "Change PC settings", x0, y, cw, 36, st->fg, PD_LEFT);
	return y + 36 + 14 - c->y;
}

/* ---------- Windows Vista and 7: the Mobility Center ---------- */

static void aero_button(struct ctx *c, struct pbox b, const char *label, bool enabled) {
	cairo_t *cr = c->cr;
	bool hover = enabled && hovered(c, b), down = enabled && pressed(c, b);
	const char *top = !enabled ? "0:#f4f4f4 1:#f4f4f4" : down ? "0:#e5f4fc 1:#c4e5f6" :
		hover ? "0:#eaf6fd 1:#d9f0fc" : "0:#f2f2f2 1:#ebebeb";
	const char *bottom = !enabled ? "0:#f4f4f4 1:#f4f4f4" : down ? "0:#98d1ef 1:#68b3db" :
		hover ? "0:#bee6fd 1:#a7d9f5" : "0:#dddddd 1:#cfcfcf";
	uint32_t border = !enabled ? 0xadb2b5ff : down ? 0x2c628bff : hover ? 0x3c7fb1ff :
		0x707070ff;
	double h2 = floor(b.height / 2.0);
	cairo_save(cr);
	cairo_new_path(cr);
	pd_rounded(cr, b.x + 0.5, b.y + 0.5, b.width - 1, b.height - 1, 3);
	cairo_clip(cr);
	cairo_pattern_t *g = pd_gradient(top, 0, b.y, 0, b.y + h2);
	cairo_set_source(cr, g);
	cairo_rectangle(cr, b.x, b.y, b.width, h2);
	cairo_fill(cr);
	cairo_pattern_destroy(g);
	g = pd_gradient(bottom, 0, b.y + h2, 0, b.y + b.height);
	cairo_set_source(cr, g);
	cairo_rectangle(cr, b.x, b.y + h2, b.width, b.height - h2);
	cairo_fill(cr);
	cairo_pattern_destroy(g);
	cairo_restore(cr);
	cairo_new_path(cr);
	pd_rounded(cr, b.x + 1.5, b.y + 1.5, b.width - 3, b.height - 3, 2);
	pd_color(cr, 0xffffffb0);
	cairo_set_line_width(cr, 1);
	cairo_stroke(cr);
	cairo_new_path(cr);
	pd_rounded(cr, b.x + 0.5, b.y + 0.5, b.width - 1, b.height - 1, 3);
	pd_color(cr, border);
	cairo_stroke(cr);
	text(c, c->st->font, label, b.x, b.y, b.width, b.height, enabled ? 0x000000ff : 0x838383ff,
		PD_CENTER);
}

static void aero_check(struct ctx *c, double x, double y, bool on, bool hover) {
	cairo_t *cr = c->cr;
	cairo_pattern_t *g = pd_gradient(hover ? "0:#deedf8 1:#f6fbfe" : "0:#dcdcdc 1:#ffffff",
		0, y, 0, y + 13);
	cairo_rectangle(cr, x, y, 13, 13);
	cairo_set_source(cr, g);
	cairo_fill(cr);
	cairo_pattern_destroy(g);
	cairo_new_path(cr);
	cairo_rectangle(cr, x + 0.5, y + 0.5, 12, 12);
	pd_color(cr, hover ? 0x3c7fb1ff : 0x8e8f8fff);
	cairo_set_line_width(cr, 1);
	cairo_stroke(cr);
	if (on) {
		cairo_new_path(cr);
		cairo_move_to(cr, x + 3, y + 6.5);
		cairo_line_to(cr, x + 5.5, y + 9.5);
		cairo_line_to(cr, x + 10, y + 3.5);
		pd_color(cr, 0x21418fff);
		cairo_set_line_width(cr, 2);
		cairo_stroke(cr);
	}
}

/* The icon of a tile, which opens more when it can, lit when the pointer is on it. */
static void aero_icon_box(struct ctx *c, struct pbox b, bool clickable) {
	if (!clickable || !hovered(c, b)) {
		return;
	}
	cairo_new_path(c->cr);
	pd_rounded(c->cr, b.x + 0.5, b.y + 0.5, b.width - 1, b.height - 1, 3);
	pd_color(c->cr, pressed(c, b) ? 0xc4e5f6ff : 0xe5f3fbff);
	cairo_fill_preserve(c->cr);
	pd_color(c->cr, 0x7eb4eaff);
	cairo_set_line_width(c->cr, 1);
	cairo_stroke(c->cr);
}

enum { MT_BRIGHTNESS = -3, MT_VOLUME = -2, MT_BATTERY = -1 };

static int lay_mobility(struct ctx *c) {
	struct qs *q = c->q;
	const struct fly_style *st = c->st;
	cairo_t *cr = c->cr;
	int f = st->frame, pad = f + 12, gap = 8, th = 104;
	int x0 = c->x + pad, cw = c->w - 2 * pad, y = c->y + pad;
	int tw = (cw - 2 * gap) / 3;
	bool dk = st->dark;
	int kinds[QT_COUNT + 3], n = 0;
	if (q->backlight) {
		kinds[n++] = MT_BRIGHTNESS;
	}
	kinds[n++] = MT_VOLUME;
	if (q->battery) {
		kinds[n++] = MT_BATTERY;
	}
	for (int t = 0; t < QT_COUNT; t++) {
		kinds[n++] = t;
	}
	for (int i = 0; i < n; i++) {
		int k = kinds[i];
		struct pbox b = { x0 + (i % 3) * (tw + gap), y + (i / 3) * (th + gap), tw, th };
		// the tile, its name in a band at the foot
		cairo_new_path(cr);
		pd_rounded(cr, b.x + 0.5, b.y + 0.5, b.width - 1, b.height - 1, 4);
		cairo_pattern_t *g = pd_gradient(dk ? "0:#3b4352 1:#2b313c" : "0:#fdfeff 1:#edf3fb",
			0, b.y, 0, b.y + b.height);
		cairo_set_source(cr, g);
		cairo_fill_preserve(cr);
		cairo_pattern_destroy(g);
		pd_color(cr, dk ? 0x556075ff : 0xb8c9e2ff);
		cairo_set_line_width(cr, 1);
		cairo_stroke(cr);
		int band = 22;
		pd_rect(cr, b.x + 1, b.y + b.height - band, b.width - 2, band - 1,
			dk ? 0x262b35ff : 0xdfe8f5ff);
		pd_rect(cr, b.x + 1, b.y + b.height - band, b.width - 2, 1, dk ? 0x4b5568ff : 0xc5d4e9ff);

		struct pbox icon = { b.x + 8, b.y + 10, 40, 40 };
		int rx = b.x + 56, rw = b.width - 64;
		struct pbox control = { rx, b.y + 32, rw, 24 };
		const char *name = "", *status = "";
		char buf[48];
		uint32_t fg = st->fg;
		if (k == MT_BRIGHTNESS) {
			name = "Display brightness";
			snprintf(buf, sizeof(buf), "%d%%", qs_brightness_shown(q));
			status = buf;
			ti_brightness(c->panel, cr, icon.x + 4, icon.y + 4, 32, fg);
			q->brightness_slider = (struct pbox){ rx - 10, b.y + 28, rw + 14, 30 };
			slider(c, SK_THEME, q->brightness_slider, qs_brightness_shown(q), q->brightness_max, 0);
		} else if (k == MT_VOLUME) {
			name = "Volume";
			if (q->audio) {
				q->volume_more = icon;
				aero_icon_box(c, icon, true);
				snprintf(buf, sizeof(buf), q->muted ? "Muted" : "%d%%", qs_volume_shown(q));
				status = buf;
				q->volume_slider = (struct pbox){ rx - 10, b.y + 24, rw + 14, 28 };
				slider(c, SK_THEME, q->volume_slider, qs_volume_shown(q), TW_VOLUME_MAX, 0);
				q->volume_icon = (struct pbox){ rx - 2, b.y + 54, 70, 20 };
				bool hover = hovered(c, q->volume_icon);
				aero_check(c, rx, b.y + 57, q->muted, hover);
				text(c, st->font, "Mute", rx + 19, b.y + 54, rw - 19, 20, fg, PD_LEFT);
			} else {
				status = "No sound device";
			}
			ti_speaker(c->panel, cr, icon.x + 4, icon.y + 4, 32, q->audio ? qs_volume_shown(q) : 0,
				!q->audio || q->muted, q->audio ? fg : st->dim);
		} else if (k == MT_BATTERY) {
			name = "Battery status";
			snprintf(buf, sizeof(buf), q->charging ? "%d%%, charging" : "%d%% available",
				q->capacity);
			status = buf;
			ti_battery(c->panel, cr, icon.x + 4, icon.y + 4, 32, q->capacity, q->charging, fg);
			q->battery_box = control;
			aero_button(c, control, "Power options", true);
		} else {
			struct tile_state ts;
			qs_tile_state(q, k, &ts);
			static const char *names[] = { "Wireless network", "Bluetooth", "Airplane mode",
				"Do not disturb", "Night light", "Tile mode" };
			name = names[k];
			status = qs_tile_status(q, k, &ts);
			if (ts.has_more) {
				q->more[k] = icon;
				aero_icon_box(c, icon, true);
			}
			tile_icon(c, k, &ts, icon.x + 4, icon.y + 4, 32, ts.enabled ? fg : st->dim);
			const char *label = k == QT_WIFI ? (ts.on ? "Turn wireless off" :
				"Turn wireless on") : ts.on ? "Turn off" : "Turn on";
			if (ts.enabled) {
				q->tiles[k] = control;
			}
			aero_button(c, control, label, ts.enabled);
		}
		text(c, st->font, status, rx, b.y + 8, rw, 18, fg, PD_LEFT);
		text(c, st->font, name, b.x + 4, b.y + b.height - band, b.width - 8, band, fg, PD_CENTER);
	}
	y += ((n + 2) / 3) * (th + gap) - gap + 12;

	// the link at the foot, in a band of its own as the flyouts of Windows 7
	int band_h = 38;
	pd_rect(cr, c->x + f, y, c->w - 2 * f, band_h, dk ? 0x00000030 : 0xf1f5fbff);
	pd_rect(cr, c->x + f, y, c->w - 2 * f, 1, dk ? 0xffffff20 : 0xccd9eaff);
	const char *link = "Open tileWin Settings";
	int lw = text_width(c, st->font, link);
	q->settings_box = (struct pbox){ x0 - 2, y + 8, lw + 4, band_h - 16 };
	bool hover = hovered(c, q->settings_box);
	text(c, st->font, link, x0, y, lw + 4, band_h, st->link, PD_LEFT);
	if (hover) {
		underline(c, st->font, link, x0, y, band_h, st->link);
	}
	return y + band_h + f - c->y;
}

/* ---------- Windows XP: the task pane ---------- */

struct pane_colors {
	const char *pane, *head;
	uint32_t head_fg, body, body_line, link, link_hover, text, knob, knob_line;
};

static struct pane_colors pane_colors(bool dark) {
	if (dark) {
		return (struct pane_colors){ "0:#3d4b66 1:#28324a", "0:#5b6c8c 1:#3f4e6c",
			0xffffffff, 0x2e3850ff, 0x4a5a7aff, 0xa9c6ffff, 0xd6e4ffff, 0xe8ecf5ff,
			0x6a7ca0ff, 0x8a9cc0ff };
	}
	return (struct pane_colors){ "0:#7ba2e7 1:#6375d6", "0:#ffffff 1:#c6d3f7",
		0x215dc6ff, 0xd6dff7ff, 0xffffffff, 0x215dc6ff, 0x428effff, 0x000000ff,
		0xffffffff, 0xb7c6ecff };
}

/* A section's header: a rounded bar, its title bold, the round button that folds
 * it (here only for the look). */
static void pane_head(struct ctx *c, const struct pane_colors *pc, int x, int y, int w,
		const char *title) {
	cairo_t *cr = c->cr;
	cairo_new_path(cr);
	pd_rounded4(cr, x, y, w, 25, 4, 4, 0, 0);
	cairo_pattern_t *g = pd_gradient(pc->head, x, 0, x + w, 0);
	cairo_set_source(cr, g);
	cairo_fill(cr);
	cairo_pattern_destroy(g);
	text(c, c->st->bold, title, x + 12, y, w - 40, 25, pc->head_fg, PD_LEFT);
	double kx = x + w - 15, ky = y + 12.5;
	cairo_new_path(cr);
	cairo_arc(cr, kx, ky, 8.5, 0, 2 * M_PI);
	pd_color(cr, pc->knob);
	cairo_fill_preserve(cr);
	pd_color(cr, pc->knob_line);
	cairo_set_line_width(cr, 1);
	cairo_stroke(cr);
	for (int i = 0; i < 2; i++) {
		cairo_new_path(cr);
		cairo_move_to(cr, kx - 3, ky + 1 - 4 * i + 2);
		cairo_line_to(cr, kx, ky - 2 - 4 * i + 2);
		cairo_line_to(cr, kx + 3, ky + 1 - 4 * i + 2);
		pd_color(cr, pc->head_fg);
		cairo_set_line_width(cr, 1.3);
		cairo_stroke(cr);
	}
}

static void pane_body(struct ctx *c, const struct pane_colors *pc, int x, int y, int w, int h) {
	pd_rect(c->cr, x, y, w, h, pc->body);
	cairo_new_path(c->cr);
	cairo_move_to(c->cr, x + 0.5, y);
	cairo_line_to(c->cr, x + 0.5, y + h - 0.5);
	cairo_line_to(c->cr, x + w - 0.5, y + h - 0.5);
	cairo_line_to(c->cr, x + w - 0.5, y);
	pd_color(c->cr, pc->body_line);
	cairo_set_line_width(c->cr, 1);
	cairo_stroke(c->cr);
}

/* A task: its icon and the link; box gets where it is clicked, none when it
 * cannot be done. */
static void pane_task(struct ctx *c, const struct pane_colors *pc, int x, int y, int w,
		const char *label, bool enabled, struct pbox *box) {
	struct pbox b = { x - 2, y, w + 4, 20 };
	bool hover = enabled && hovered(c, b);
	uint32_t color = !enabled ? c->st->dim : hover ? pc->link_hover : pc->link;
	text(c, c->st->font, label, x + 22, y, w - 22, 20, color, PD_LEFT);
	if (hover) {
		underline(c, c->st->font, label, x + 22, y, 20, color);
	}
	if (box) {
		*box = enabled ? b : (struct pbox){ 0 };
	}
}

static int lay_taskpane(struct ctx *c) {
	struct qs *q = c->q;
	const struct fly_style *st = c->st;
	cairo_t *cr = c->cr;
	struct pane_colors pc = pane_colors(st->dark);
	int f = st->frame;
	if (c->h > 0) {
		double r = popup_radius(c->panel, fly_frame_prefix(c->panel));
		cairo_new_path(cr);
		pd_rounded(cr, c->x + f, c->y + f, c->w - 2 * f, c->h - 2 * f, r > f ? r - f : 0);
		cairo_pattern_t *g = pd_gradient(pc.pane, 0, c->y, 0, c->y + c->h);
		cairo_set_source(cr, g);
		cairo_fill(cr);
		cairo_pattern_destroy(g);
	}
	int sx = c->x + f + 12, sw = c->w - 2 * f - 24, y = c->y + f + 12;
	int ix = sx + 12, iw = sw - 24;
	struct tile_state ts[QT_COUNT];
	for (int t = 0; t < QT_COUNT; t++) {
		qs_tile_state(q, t, &ts[t]);
	}

	// Network Tasks
	pane_head(c, &pc, sx, y, sw, "Network Tasks");
	int rows = 3 + ts[QT_WIFI].has_more + ts[QT_BLUETOOTH].has_more;
	pane_body(c, &pc, sx, y + 25, sw, 16 + rows * 20);
	int ry = y + 25 + 8;
	tile_icon(c, QT_WIFI, &ts[QT_WIFI], ix, ry + 2, 16, pc.link);
	pane_task(c, &pc, ix, ry, iw, !ts[QT_WIFI].enabled ? "No wireless networking" :
		ts[QT_WIFI].on ? "Turn off wireless networking" : "Turn on wireless networking",
		ts[QT_WIFI].enabled, &q->tiles[QT_WIFI]);
	ry += 20;
	if (ts[QT_WIFI].has_more) {
		pd_glyph_arrow(cr, ix + 2, ry + 4, 12, 0, pc.link);
		pane_task(c, &pc, ix, ry, iw, "View available wireless networks", true,
			&q->more[QT_WIFI]);
		ry += 20;
	}
	tile_icon(c, QT_BLUETOOTH, &ts[QT_BLUETOOTH], ix, ry + 2, 16, pc.link);
	pane_task(c, &pc, ix, ry, iw, !ts[QT_BLUETOOTH].enabled ? "No Bluetooth adapter" :
		ts[QT_BLUETOOTH].on ? "Turn off Bluetooth" : "Turn on Bluetooth",
		ts[QT_BLUETOOTH].enabled, &q->tiles[QT_BLUETOOTH]);
	ry += 20;
	if (ts[QT_BLUETOOTH].has_more) {
		pd_glyph_arrow(cr, ix + 2, ry + 4, 12, 0, pc.link);
		pane_task(c, &pc, ix, ry, iw, "View Bluetooth devices", true, &q->more[QT_BLUETOOTH]);
		ry += 20;
	}
	tile_icon(c, QT_AIRPLANE, &ts[QT_AIRPLANE], ix, ry + 2, 16, pc.link);
	pane_task(c, &pc, ix, ry, iw, !ts[QT_AIRPLANE].enabled ? "No airplane mode" :
		ts[QT_AIRPLANE].on ? "Turn off airplane mode" : "Turn on airplane mode",
		ts[QT_AIRPLANE].enabled, &q->tiles[QT_AIRPLANE]);
	y = ry + 20 + 8 + 12;

	// Desktop Tasks
	pane_head(c, &pc, sx, y, sw, "Desktop Tasks");
	pane_body(c, &pc, sx, y + 25, sw, 16 + 3 * 20);
	ry = y + 25 + 8;
	static const char *on_text[] = { [QT_DND] = "Turn off Do not disturb",
		[QT_NIGHT] = "Turn off the night light", [QT_TILE] = "Switch to overlapping windows" };
	static const char *off_text[] = { [QT_DND] = "Turn on Do not disturb",
		[QT_NIGHT] = "Turn on the night light", [QT_TILE] = "Switch to tile mode" };
	for (int t = QT_DND; t <= QT_TILE; t++) {
		tile_icon(c, t, &ts[t], ix, ry + 2, 16, pc.link);
		pane_task(c, &pc, ix, ry, iw, ts[t].on ? on_text[t] : off_text[t], true, &q->tiles[t]);
		ry += 20;
	}
	y = ry + 8 + 12;

	// Sound and Display: the sliders and their tasks
	pane_head(c, &pc, sx, y, sw, q->backlight ? "Sound and Display" : "Sound");
	int body = 16 + (q->audio ? 28 + 2 * 20 : 20) + (q->backlight ? 28 : 0);
	pane_body(c, &pc, sx, y + 25, sw, body);
	ry = y + 25 + 8;
	if (q->audio) {
		ti_speaker(c->panel, cr, ix, ry + 6, 16, qs_volume_shown(q), q->muted, pc.text);
		q->volume_slider = (struct pbox){ ix + 14, ry, iw - 14, 28 };
		slider(c, SK_THEME, q->volume_slider, qs_volume_shown(q), TW_VOLUME_MAX, 0);
		ry += 28;
	}
	if (q->backlight) {
		ti_brightness(c->panel, cr, ix, ry + 6, 16, pc.text);
		q->brightness_slider = (struct pbox){ ix + 14, ry, iw - 14, 28 };
		slider(c, SK_THEME, q->brightness_slider, qs_brightness_shown(q), q->brightness_max, 0);
		ry += 28;
	}
	if (q->audio) {
		ti_speaker(c->panel, cr, ix, ry + 2, 16, q->muted ? 50 : 0, !q->muted, pc.link);
		pane_task(c, &pc, ix, ry, iw, q->muted ? "Turn the sound back on" : "Mute the sound",
			true, &q->volume_icon);
		ry += 20;
		pd_glyph_arrow(cr, ix + 2, ry + 4, 12, 0, pc.link);
		pane_task(c, &pc, ix, ry, iw, "Open the volume mixer", true, &q->volume_more);
		ry += 20;
	} else {
		text(c, st->font, "No sound device", ix + 22, ry, iw - 22, 20, st->dim, PD_LEFT);
		ry += 20;
	}
	y = ry + 8 + 12;

	// Other Places
	pane_head(c, &pc, sx, y, sw, "Other Places");
	pane_body(c, &pc, sx, y + 25, sw, 16 + (q->battery ? 40 : 20));
	ry = y + 25 + 8;
	if (q->battery) {
		ti_battery(c->panel, cr, ix, ry + 2, 16, q->capacity, q->charging, pc.link);
		char label[48];
		snprintf(label, sizeof(label), q->charging ? "Power Options (%d%%, charging)" :
			"Power Options (%d%%)", q->capacity);
		pane_task(c, &pc, ix, ry, iw, label, true, &q->battery_box);
		ry += 20;
	}
	qs_draw_gear(cr, ix + 8, ry + 10, 7, pc.link);
	pane_task(c, &pc, ix, ry, iw, "tileWin Settings", true, &q->settings_box);
	ry += 20;
	return ry + 8 + 12 + f - c->y;
}

/* ---------- Windows 95 to 1.0, and GEM: a dialog ---------- */

struct dlg {
	bool gem;  // Atari ST: GEM's black lines on white
	bool flat; // Windows 3 and 1: black lines, no 3D edges
	uint32_t face, ink;
};

static void dlg_button(struct ctx *c, const struct dlg *d, struct pbox b, const char *label,
		bool is_default) {
	cairo_t *cr = c->cr;
	bool down = pressed(c, b);
	if (d->gem) {
		pd_atari_button(cr, b.x, b.y, b.width, b.height, c->st->font, label, is_default, down,
			d->ink, d->face);
		return;
	}
	if (d->flat) {
		// Windows 3: a black frame with round corners, the edges inside
		cairo_new_path(cr);
		pd_rounded(cr, b.x + 0.5, b.y + 0.5, b.width - 1, b.height - 1, 3);
		pd_color(cr, 0xc0c0c0ff);
		cairo_fill_preserve(cr);
		pd_color(cr, 0x000000ff);
		cairo_set_line_width(cr, is_default ? 2 : 1);
		cairo_stroke(cr);
		if (!down) {
			pd_rect(cr, b.x + 2, b.y + 2, b.width - 4, 1, 0xffffffff);
			pd_rect(cr, b.x + 2, b.y + 2, 1, b.height - 4, 0xffffffff);
			pd_rect(cr, b.x + 2, b.y + b.height - 3, b.width - 4, 1, 0x808080ff);
			pd_rect(cr, b.x + b.width - 3, b.y + 2, 1, b.height - 4, 0x808080ff);
		}
	} else {
		pd_rect(cr, b.x, b.y, b.width, b.height, 0xc0c0c0ff);
		if (is_default) {
			cairo_new_path(cr);
			cairo_rectangle(cr, b.x + 0.5, b.y + 0.5, b.width - 1, b.height - 1);
			pd_color(cr, 0x000000ff);
			cairo_set_line_width(cr, 1);
			cairo_stroke(cr);
			pd_bevel(cr, b.x + 1, b.y + 1, b.width - 2, b.height - 2, down);
		} else {
			pd_bevel(cr, b.x, b.y, b.width, b.height, down);
		}
	}
	text(c, c->st->font, label, b.x + (down ? 1 : 0), b.y + (down ? 1 : 0), b.width, b.height,
		0x000000ff, PD_CENTER);
}

static void dlg_group(struct ctx *c, const struct dlg *d, int x, int y, int w, int h,
		const char *title) {
	cairo_t *cr = c->cr;
	if (d->gem) {
		pd_atari_outline(cr, x, y + 7, w, h - 7, d->ink, d->face, false);
	} else if (d->flat) {
		cairo_new_path(cr);
		cairo_rectangle(cr, x + 0.5, y + 7.5, w - 1, h - 8);
		pd_color(cr, d->ink);
		cairo_set_line_width(cr, 1);
		cairo_stroke(cr);
	} else {
		// the etched line of Windows 95: grey, white below and right of it
		cairo_set_line_width(cr, 1);
		cairo_new_path(cr);
		cairo_rectangle(cr, x + 1.5, y + 8.5, w - 2, h - 9);
		pd_color(cr, 0xffffffff);
		cairo_stroke(cr);
		cairo_new_path(cr);
		cairo_rectangle(cr, x + 0.5, y + 7.5, w - 2, h - 9);
		pd_color(cr, 0x808080ff);
		cairo_stroke(cr);
	}
	int tw = text_width(c, c->st->font, title);
	pd_rect(cr, x + 6, y, tw + 6, 15, d->face);
	text(c, c->st->font, title, x + 9, y, tw + 2, 15, d->ink, PD_LEFT);
}

/* A check box and its words, or in GEM a button selected in black. */
static void dlg_toggle(struct ctx *c, const struct dlg *d, struct pbox b, const char *label,
		bool on, bool enabled) {
	cairo_t *cr = c->cr;
	if (d->gem) {
		pd_atari_button(cr, b.x, b.y + 1, b.width, b.height - 2, c->st->font, label, false,
			on, enabled ? d->ink : 0x808080ff, d->face);
		return;
	}
	double bx = b.x + 2, by = b.y + (b.height - 13) / 2.0;
	if (d->flat) {
		pd_rect(cr, bx, by, 13, 13, d->ink);
		pd_rect(cr, bx + 1, by + 1, 11, 11, 0xffffffff);
		if (on) {
			cairo_new_path(cr);
			cairo_move_to(cr, bx + 2, by + 2);
			cairo_line_to(cr, bx + 11, by + 11);
			cairo_move_to(cr, bx + 11, by + 2);
			cairo_line_to(cr, bx + 2, by + 11);
			pd_color(cr, d->ink);
			cairo_set_line_width(cr, 1);
			cairo_stroke(cr);
		}
	} else {
		pd_rect(cr, bx, by, 13, 13, enabled ? 0xffffffff : 0xc0c0c0ff);
		pd_bevel(cr, bx, by, 13, 13, true);
		if (on) {
			cairo_new_path(cr);
			cairo_move_to(cr, bx + 3, by + 6);
			cairo_line_to(cr, bx + 5.5, by + 8.5);
			cairo_line_to(cr, bx + 10, by + 4);
			pd_color(cr, enabled ? 0x000000ff : 0x808080ff);
			cairo_set_line_width(cr, 2);
			cairo_stroke(cr);
		}
	}
	double lx = b.x + 21, lw = b.width - 21;
	if (!enabled && !d->flat) {
		// greyed words stand out of the face, as Windows 95 drew them
		text(c, c->st->font, label, lx + 1, b.y + 1, lw, b.height, 0xffffffff, PD_LEFT);
	}
	text(c, c->st->font, label, lx, b.y, lw, b.height, enabled ? d->ink : 0x808080ff, PD_LEFT);
}

static int lay_dialog(struct ctx *c, bool gem) {
	struct qs *q = c->q;
	const struct fly_style *st = c->st;
	cairo_t *cr = c->cr;
	const struct tw_theme *t = c->panel->theme;
	const char *style = theme_style(c->panel);
	struct dlg d = { .gem = gem, .flat = strcmp(style, "win3") == 0 || strcmp(style, "win1") == 0,
		.face = bg_color(c->panel), .ink = gem ? st->fg : 0x000000ff };
	int in = gem ? 2 : 3;
	int x0 = c->x + in, iw = c->w - 2 * in, y = c->y + in;

	// the title bar, and its close box
	int th = gem ? 19 : 18;
	if (gem) {
		pd_atari_title_bar(cr, x0, y, iw, th, st->font, "Quick Settings", d.ink, d.face, true,
			true);
		q->close_title = (struct pbox){ x0, y, th, th };
	} else {
		const char *stops = tw_theme_str(t, "decoration.active.title_gradient", NULL);
		cairo_rectangle(cr, x0, y, iw, th);
		if (stops) {
			cairo_pattern_t *g = pd_gradient(stops, x0, 0, x0 + iw, 0);
			cairo_set_source(cr, g);
			cairo_fill(cr);
			cairo_pattern_destroy(g);
		} else {
			pd_color(cr, tw_theme_color(t, "decoration.active.title_bg", 0x000080ff));
			cairo_fill(cr);
		}
		uint32_t title_fg = tw_theme_color(t, "decoration.active.title_fg", 0xffffffff);
		const char *title_font = tw_theme_str(t, "decoration.title_font", st->bold);
		if (d.flat) {
			// Windows 3: the title in the middle, the control box at the left
			struct pbox box = { x0, y, th, th };
			q->close_title = box;
			pd_rect(cr, box.x, box.y, box.width, box.height, 0xc0c0c0ff);
			pd_rect(cr, box.x + box.width, box.y, 1, box.height, 0x000000ff);
			pd_rect(cr, box.x + 4, box.y + th / 2 - 1, th - 7, 3, 0xffffffff);
			cairo_new_path(cr);
			cairo_rectangle(cr, box.x + 3.5, box.y + th / 2 - 1.5, th - 6, 4);
			pd_color(cr, 0x000000ff);
			cairo_set_line_width(cr, 1);
			cairo_stroke(cr);
			text(c, title_font, "Quick Settings", x0 + th, y, iw - th, th, title_fg, PD_CENTER);
			pd_rect(cr, x0, y + th, iw, 1, 0x000000ff);
		} else {
			text(c, title_font, "Quick Settings", x0 + 4, y, iw - 30, th, title_fg, PD_LEFT);
			struct pbox box = { x0 + iw - 18, y + 2, 16, 14 };
			q->close_title = box;
			bool down = pressed(c, box);
			pd_rect(cr, box.x, box.y, box.width, box.height, 0xc0c0c0ff);
			pd_bevel(cr, box.x, box.y, box.width, box.height, down);
			cairo_new_path(cr);
			double o = down ? 1 : 0;
			cairo_move_to(cr, box.x + 4.5 + o, box.y + 3.5 + o);
			cairo_line_to(cr, box.x + 10.5 + o, box.y + 9.5 + o);
			cairo_move_to(cr, box.x + 10.5 + o, box.y + 3.5 + o);
			cairo_line_to(cr, box.x + 4.5 + o, box.y + 9.5 + o);
			pd_color(cr, 0x000000ff);
			cairo_set_line_width(cr, 1.6);
			cairo_stroke(cr);
		}
	}
	y += th + 8;

	int gx = x0 + 8, cw = iw - 16, row = gem ? 24 : 20, head = 17;
	// Network and Desktop, side by side
	int gw = (cw - 8) / 2, gh = head + 3 * row + 6;
	dlg_group(c, &d, gx, y, gw, gh, "Network");
	dlg_group(c, &d, gx + gw + 8, y, gw, gh, "Desktop");
	for (int tt = 0; tt < QT_COUNT; tt++) {
		struct tile_state ts;
		qs_tile_state(q, tt, &ts);
		int col = tt / 3, r = tt % 3;
		int bx = gx + col * (gw + 8) + 7, by = y + head + r * row, bw = gw - 14;
		if (ts.has_more) {
			struct pbox more = { bx + bw - 22, by + (row - 18) / 2, 22, 18 };
			q->more[tt] = more;
			dlg_button(c, &d, more, "...", false);
			bw -= 26;
		}
		struct pbox b = { bx, by, bw, row };
		if (ts.enabled) {
			q->tiles[tt] = b;
		}
		dlg_toggle(c, &d, b, ts.label, ts.on, ts.enabled);
	}
	y += gh + 8;

	// Volume: the track bar, the mixer, Mute
	int vh = head + 30 + row + 6;
	dlg_group(c, &d, gx, y, cw, vh, "Volume");
	int sy = y + head;
	if (q->audio) {
		ti_speaker(c->panel, cr, gx + 10, sy + 7, 16, qs_volume_shown(q), q->muted, d.ink);
		q->volume_slider = (struct pbox){ gx + 30, sy, cw - 30 - 40, 30 };
		slider(c, gem ? SK_GEM : SK_THEME, q->volume_slider, qs_volume_shown(q), TW_VOLUME_MAX, 0);
		q->volume_more = (struct pbox){ gx + cw - 8 - 26, sy + 6, 26, 18 };
		dlg_button(c, &d, q->volume_more, "...", false);
		q->volume_icon = (struct pbox){ gx + 7, sy + 30, gem ? 90 : 70, row };
		dlg_toggle(c, &d, q->volume_icon, "Mute", q->muted, true);
	} else {
		text(c, st->font, "No sound device", gx + 12, sy, cw - 24, 30, 0x808080ff, PD_LEFT);
	}
	y += vh + 8;

	if (q->backlight) {
		int bh = head + 30 + 6;
		dlg_group(c, &d, gx, y, cw, bh, "Brightness");
		sy = y + head;
		ti_brightness(c->panel, cr, gx + 10, sy + 7, 16, d.ink);
		q->brightness_slider = (struct pbox){ gx + 30, sy, cw - 30 - 46, 30 };
		slider(c, gem ? SK_GEM : SK_THEME, q->brightness_slider, qs_brightness_shown(q),
			q->brightness_max, 0);
		char pct[16];
		snprintf(pct, sizeof(pct), "%d%%", qs_brightness_shown(q));
		text(c, st->font, pct, gx + cw - 46, sy, 38, 30, d.ink, PD_RIGHT);
		y += bh + 8;
	}

	// the battery, Settings... and Close
	int bw = gem ? 96 : 75, bh = gem ? 22 : 23;
	struct pbox close = { x0 + iw - 8 - bw, y, bw, bh };
	struct pbox settings = { close.x - 6 - bw, y, bw, bh };
	dlg_button(c, &d, close, "Close", true);
	dlg_button(c, &d, settings, "Settings...", false);
	q->close_box = close;
	q->settings_box = settings;
	if (q->battery) {
		char label[32];
		snprintf(label, sizeof(label), q->charging ? "%d%% charging" : "%d%%", q->capacity);
		int lw = text_width(c, st->font, label);
		q->battery_box = (struct pbox){ gx, y, 22 + lw + 4, bh };
		ti_battery(c->panel, cr, gx, y + (bh - 16) / 2.0, 16, q->capacity, q->charging, d.ink);
		text(c, st->font, label, gx + 22, y, lw + 4, bh, d.ink, PD_LEFT);
		if (hovered(c, q->battery_box)) {
			underline(c, st->font, label, gx + 22, y, bh, d.ink);
		}
	}
	return y + bh + 10 + in - c->y;
}

/* ---------- Starship Console: blocks of colour ---------- */

static int lay_console(struct ctx *c) {
	struct qs *q = c->q;
	const struct fly_style *st = c->st;
	cairo_t *cr = c->cr;
	struct panel *panel = c->panel;
	const char *font = st->bold;
	int pad = 16, x0 = c->x + pad, cw = c->w - 2 * pad, y = c->y + pad;
	uint32_t dark = 0x23263fff, off_fg = st->fg;

	// the bar along the top, the name in capitals at its end
	const char *title = "QUICK SETTINGS";
	int tw = text_width(c, font, title);
	pd_console_block(cr, x0, y, cw - tw - 12, 20, true, false, panel_console_color(panel, 0));
	text(c, font, title, x0 + cw - tw - 2, y, tw + 2, 20, panel_console_color(panel, 0),
		PD_RIGHT);
	y += 32;

	// the buttons: two columns of three, lit when on; the lists in a block of their own
	int colw = (cw - 8) / 2, bh = 26, row = 30;
	for (int t = 0; t < QT_COUNT; t++) {
		struct tile_state ts;
		qs_tile_state(q, t, &ts);
		int bx = x0 + (t / 3) * (colw + 8), by = y + (t % 3) * row, bw = colw;
		if (ts.has_more) {
			struct pbox more = { bx + colw - 32, by, 32, bh };
			q->more[t] = more;
			bool h = hovered(c, more);
			pd_console_block(cr, more.x, more.y, more.width, bh, false, true,
				h ? panel_console_color(panel, 1) : panel_console_color(panel, 5));
			qs_draw_chevron(cr, more.x + 14, by + bh / 2.0, 12, 0x000000ff);
			bw -= 36;
		}
		struct pbox b = { bx, by, bw, bh };
		if (ts.enabled) {
			q->tiles[t] = b;
		}
		bool h = ts.enabled && hovered(c, b);
		uint32_t color = !ts.enabled ? 0x5a4a3aff : h ? panel_console_color(panel, 1) :
			ts.on ? panel_console_color(panel, 2 + t % 5) : dark;
		pd_console_block(cr, b.x, b.y, b.width, bh, true, false, color);
		char *upper = g_utf8_strup(ts.label, -1);
		text(c, font, upper, b.x + bh, b.y, b.width - bh - 10, bh,
			ts.on || h || !ts.enabled ? 0x000000ff : off_fg, PD_RIGHT);
		g_free(upper);
	}
	y += 3 * row + 10;

	// the sliders: a block with the name (VOLUME mutes), the segments, the number
	for (int r = 0; r < 2; r++) {
		bool volume = r == 0;
		if (!volume && !q->backlight) {
			break;
		}
		struct pbox name = { x0, y, 84, bh };
		struct pbox bar = { x0 + 84, y, cw - 84 - 44 - 36, bh };
		char num[16];
		int value;
		if (volume) {
			if (!q->audio) {
				pd_console_block(cr, x0, y, 84, bh, true, false, 0x5a4a3aff);
				text(c, font, "VOLUME", x0, y, 74, bh, 0x000000ff, PD_RIGHT);
				text(c, font, "NO SOUND DEVICE", bar.x + 10, y, cw - 100, bh, 0x5a4a3aff, PD_LEFT);
				y += bh + 6;
				continue;
			}
			q->volume_icon = name;
			q->volume_slider = bar;
			value = qs_volume_shown(q);
			bool h = hovered(c, name);
			pd_console_block(cr, x0, y, 84, bh, true, false, h ? panel_console_color(panel, 1) :
				q->muted ? panel_console_color(panel, 6) : panel_console_color(panel, 3));
			text(c, font, q->muted ? "MUTED" : "VOLUME", x0, y, 74, bh, 0x000000ff, PD_RIGHT);
			slider(c, SK_SEGMENTS, bar, value, TW_VOLUME_MAX, panel_console_color(panel, 4));
			q->volume_more = (struct pbox){ x0 + cw - 32, y, 32, bh };
			pd_console_block(cr, x0 + cw - 32, y, 32, bh, false, true,
				hovered(c, q->volume_more) ? panel_console_color(panel, 1) :
				panel_console_color(panel, 5));
			qs_draw_chevron(cr, x0 + cw - 18, y + bh / 2.0, 12, 0x000000ff);
		} else {
			q->brightness_slider = bar;
			value = qs_brightness_shown(q);
			pd_console_block(cr, x0, y, 84, bh, true, false, panel_console_color(panel, 2));
			text(c, font, "BRIGHT", x0, y, 74, bh, 0x000000ff, PD_RIGHT);
			slider(c, SK_SEGMENTS, bar, value, q->brightness_max, panel_console_color(panel, 4));
		}
		snprintf(num, sizeof(num), "%d", value);
		text(c, font, num, bar.x + bar.width, y, 40, bh, st->fg, PD_RIGHT);
		y += bh + 6;
	}
	y += 6;

	// the foot: the battery and the settings at the ends of one bar
	int foot = 24;
	int left = 0;
	if (q->battery) {
		char label[32];
		snprintf(label, sizeof(label), q->charging ? "POWER %d%% +" : "POWER %d%%", q->capacity);
		left = text_width(c, font, label) + foot + 14;
		q->battery_box = (struct pbox){ x0, y, left, foot };
		pd_console_block(cr, x0, y, left, foot, true, false, hovered(c, q->battery_box) ?
			panel_console_color(panel, 1) : panel_console_color(panel, 2));
		text(c, font, label, x0, y, left - 8, foot, 0x000000ff, PD_RIGHT);
		left += 4;
	}
	int sw = text_width(c, font, "SETTINGS") + foot + 14;
	q->settings_box = (struct pbox){ x0 + cw - sw, y, sw, foot };
	pd_console_block(cr, x0 + cw - sw, y, sw, foot, false, true, hovered(c, q->settings_box) ?
		panel_console_color(panel, 1) : panel_console_color(panel, 6));
	text(c, font, "SETTINGS", x0 + cw - sw + 8, y, sw - 8 - foot / 2, foot, 0x000000ff, PD_LEFT);
	pd_console_block(cr, x0 + left, y, cw - left - sw - 4, foot, !q->battery, false,
		panel_console_color(panel, 0));
	return y + foot + pad - c->y;
}

/* ---------- drawing and measuring ---------- */

static int lay(struct ctx *c, enum qs_look look) {
	struct qs *q = c->q;
	memset(q->tiles, 0, sizeof(q->tiles));
	memset(q->more, 0, sizeof(q->more));
	q->volume_icon = q->volume_slider = q->volume_more = q->brightness_slider =
		q->battery_box = q->settings_box = q->close_box = q->close_title =
		(struct pbox){ 0 };
	int h;
	switch (look) {
	case QL_TILES:
		h = lay_tiles(c);
		break;
	case QL_CHARMS:
		h = lay_charms(c);
		break;
	case QL_MOBILITY:
		h = lay_mobility(c);
		break;
	case QL_TASKPANE:
		h = lay_taskpane(c);
		break;
	case QL_DIALOG:
	case QL_GEM:
		h = lay_dialog(c, look == QL_GEM);
		break;
	case QL_CONSOLE:
		h = lay_console(c);
		break;
	default:
		h = 0;
		break;
	}
	if (c->p) {
		// the keyboard walks them in the same order in every look
		for (int t = 0; t < QT_COUNT; t++) {
			qs_stop(q, c->p, q->tiles[t], QH_TILE, t);
			qs_stop(q, c->p, q->more[t], QH_MORE, t);
		}
		qs_stop(q, c->p, q->volume_icon, QH_MUTE, 0);
		if (q->volume_slider.width) {
			qs_stop(q, c->p, q->volume_slider, QH_VOLUME, 0);
			psurface_hotspot_is_slider(c->p->surface);
		}
		qs_stop(q, c->p, q->volume_more, QH_VOLUME_MORE, 0);
		if (q->brightness_slider.width) {
			qs_stop(q, c->p, q->brightness_slider, QH_BRIGHTNESS, 0);
			psurface_hotspot_is_slider(c->p->surface);
		}
		qs_stop(q, c->p, q->battery_box, QH_BATTERY, 0);
		qs_stop(q, c->p, q->settings_box, QH_SETTINGS, 0);
		if (look == QL_DIALOG || look == QL_GEM) {
			qs_stop(q, c->p, q->close_box, QH_CLOSE, 0);
		}
	}
	return h;
}

int qs_look_height(struct qs *q, enum qs_look look) {
	// drawn once on a pixel, the boxes of what is on the screen kept
	struct qs saved = *q;
	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
	cairo_t *cr = cairo_create(surface);
	struct fly_style st;
	fly_style_init(&st, q->panel);
	struct ctx c = { .q = q, .panel = q->panel, .cr = cr, .st = &st, .w = qs_look_width(look) };
	q->measuring = true;
	int h = lay(&c, look);
	cairo_destroy(cr);
	cairo_surface_destroy(surface);
	*q = saved;
	return h;
}

void qs_look_render(struct qs *q, struct popup *p, cairo_t *cr, enum qs_look look) {
	struct fly_style st;
	fly_style_init(&st, p->panel);
	int M = popup_shadow_margin(p->panel);
	int W = p->surface->width, H = p->surface->height;
	fly_draw_frame(p, cr, &st);
	struct ctx c = { .q = q, .p = p, .panel = p->panel, .cr = cr, .st = &st, .x = M, .y = M,
		.w = W - 2 * M, .h = H - 2 * M };
	lay(&c, look);
}
