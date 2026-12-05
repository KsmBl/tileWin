/*
 * Moon: the phase of the moon, drawn, with how much of it is lit; on the
 * desktop also its name and the days to the next full and new moon.
 * An example of a code widget of tileWin (README.md beside it says how they work).
 *
 * @title Moon phase
 * @description The moon as it is tonight, and when it is full next
 *
 * Option: hemisphere south (in its block of taskbar.conf) draws it as it is
 * seen from the south, lit on the other side.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <tilewin-widget.h>

#define SYNODIC 29.530588853 // days from one new moon to the next
#define KNOWN_NEW 947182440.0 // a new moon: 2000-01-06 18:14 UTC

struct moon {
	double phase; // 0 new, 0.25 first quarter, 0.5 full, 0.75 last quarter
};

static void update(struct tw_widget *w, void *state) {
	struct moon *m = state;
	double days = (time(NULL) - KNOWN_NEW) / 86400.0;
	m->phase = fmod(days / SYNODIC, 1.0);
	if (m->phase < 0) {
		m->phase += 1;
	}
}

static double lit(const struct moon *m) {
	return (1 - cos(2 * M_PI * m->phase)) / 2;
}

static const char *phase_name(double p) {
	static const struct { double until; const char *name; } names[] = {
		{ 0.034, "New moon" }, { 0.216, "Waxing crescent" }, { 0.284, "First quarter" },
		{ 0.466, "Waxing gibbous" }, { 0.534, "Full moon" }, { 0.716, "Waning gibbous" },
		{ 0.784, "Last quarter" }, { 0.966, "Waning crescent" }, { 1.01, "New moon" },
	};
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (p < names[i].until) {
			return names[i].name;
		}
	}
	return "New moon";
}

/* Days until the phase comes next (0.5 the full moon, 0 or 1 the new one). */
static double days_until(const struct moon *m, double target) {
	double left = target - m->phase;
	if (left <= 0.01) {
		left += 1;
	}
	return left * SYNODIC;
}

/*
 * The moon in a circle of radius r around cx, cy: the dark disc, and over it
 * the lit part, between the edge on its lit side and the terminator, an
 * ellipse as wide as cos(phase) of the radius.
 */
static void draw_moon(struct tw_widget *w, const struct moon *m, cairo_t *cr, double cx,
		double cy, double r) {
	cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
	tw_widget_set_source(w, cr, TW_COLOR_TRACK);
	cairo_fill(cr);
	double side = m->phase < 0.5 ? 1 : -1; // waxing: lit on the right
	const char *hemisphere = tw_widget_option(w, "hemisphere", "north");
	if (strcmp(hemisphere, "south") == 0) {
		side = -side;
	}
	double c = cos(2 * M_PI * m->phase);
	const int steps = 48;
	for (int i = 0; i <= steps; i++) { // down along the edge
		double y = -r + 2 * r * i / steps;
		double half = sqrt(fmax(0, r * r - y * y));
		double x = cx + side * half;
		i == 0 ? cairo_move_to(cr, x, cy + y) : cairo_line_to(cr, x, cy + y);
	}
	for (int i = steps; i >= 0; i--) { // and up along the terminator
		double y = -r + 2 * r * i / steps;
		double half = sqrt(fmax(0, r * r - y * y));
		cairo_line_to(cr, cx + side * c * half, cy + y);
	}
	cairo_close_path(cr);
	cairo_set_source_rgba(cr, 0.98, 0.95, 0.82, 1); // moonlight, in every theme
	cairo_fill(cr);
	cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
	tw_widget_set_source(w, cr, TW_COLOR_DIM);
	cairo_set_line_width(cr, fmax(1, r / 16));
	cairo_stroke(cr);
}

static int width(struct tw_widget *w, void *state, int height) {
	struct moon *m = state;
	char text[16];
	snprintf(text, sizeof(text), "%.0f%%", lit(m) * 100);
	// the measure needs a cairo context for the font: one of a tiny surface
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
	cairo_t *cr = cairo_create(s);
	double tw = tw_widget_text_width(w, cr, text, 0, 0);
	cairo_destroy(cr);
	cairo_surface_destroy(s);
	return (int)(height * 0.6 + tw + 18);
}

static void draw(struct tw_widget *w, void *state, cairo_t *cr, double width, double height) {
	struct moon *m = state;
	char percent[16];
	snprintf(percent, sizeof(percent), "%.0f%%", lit(m) * 100);
	if (!tw_widget_on_desktop(w)) {
		double r = height * 0.3;
		draw_moon(w, m, cr, 6 + r, height / 2, r);
		tw_widget_set_source(w, cr, TW_COLOR_TEXT);
		tw_widget_text(w, cr, percent, 12 + 2 * r, 0, width - 12 - 2 * r, height, 0,
			TW_TEXT_LEFT);
		return;
	}
	// the card: the moon above, what it is below
	double sc = tw_widget_scale(w), pad = 10 * sc;
	double text_h = 60 * sc;
	double r = fmin(width - 2 * pad, height - 2 * pad - text_h) / 2;
	if (r < 8) {
		r = fmin(width, height) / 2 - pad;
		text_h = 0;
	}
	draw_moon(w, m, cr, width / 2, pad + r, r);
	if (text_h > 0) {
		double y = 2 * pad + 2 * r;
		char line[64];
		snprintf(line, sizeof(line), "%s · %s", phase_name(m->phase), percent);
		tw_widget_set_source(w, cr, TW_COLOR_TEXT);
		tw_widget_text(w, cr, line, pad, y, width - 2 * pad, 20 * sc, 13 * sc,
			TW_TEXT_CENTER | TW_TEXT_BOLD);
		snprintf(line, sizeof(line), "Full in %.0f d · new in %.0f d", days_until(m, 0.5),
			days_until(m, 1.0));
		tw_widget_set_source(w, cr, TW_COLOR_DIM);
		tw_widget_text(w, cr, line, pad, y + 20 * sc, width - 2 * pad, 18 * sc, 11 * sc,
			TW_TEXT_CENTER);
	}
}

static char *tooltip(struct tw_widget *w, void *state) {
	struct moon *m = state;
	time_t full = time(NULL) + (time_t)(days_until(m, 0.5) * 86400);
	char date[64];
	strftime(date, sizeof(date), "%A, %e %B", localtime(&full));
	char *text = malloc(160);
	snprintf(text, 160, "%s, %.0f%% lit\nNext full moon: %s", phase_name(m->phase),
		lit(m) * 100, date);
	return text;
}

TW_WIDGET_CLASS = {
	.api = TW_WIDGET_API,
	.state_size = sizeof(struct moon),
	.interval_ms = 10 * 60 * 1000, // the moon is in no hurry
	.update = update,
	.width = width,
	.draw = draw,
	.tooltip = tooltip,
};
