/*
 * Focus timer: a click starts it, a click again pauses it, the right button
 * sets it back, and the wheel sets the minutes while it does not run. A ring
 * shows the time left; once it is over a notification says so.
 * An example of a code widget of tileWin (README.md beside it says how they work).
 *
 * @title Focus timer
 * @description A countdown of 25 minutes to work without a break
 *
 * Option: minutes 50 (in its block of taskbar.conf) for another length.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <tilewin-widget.h>

struct timer {
	int minutes;    // the length of one round
	bool running;
	double end;     // when it ends, on the monotonic clock, while it runs
	double left;    // seconds left while it does not run
	int rounds;     // done this time the taskbar runs
};

static double now(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static double seconds_left(const struct timer *t) {
	return t->running ? fmax(0, t->end - now()) : t->left;
}

static void init(struct tw_widget *w, void *state) {
	struct timer *t = state;
	t->minutes = atoi(tw_widget_option(w, "minutes", "25"));
	if (t->minutes < 1 || t->minutes > 180) {
		t->minutes = 25;
	}
	t->left = t->minutes * 60;
}

/* Every second: is it over? */
static void update(struct tw_widget *w, void *state) {
	struct timer *t = state;
	if (t->running && seconds_left(t) <= 0) {
		t->running = false;
		t->left = t->minutes * 60;
		t->rounds++;
		tw_widget_command(w, "exec notify-send -a tileWin -i alarm-symbolic "
			"'Focus time is over' 'Time for a break.'");
	}
}

static bool click(struct tw_widget *w, void *state, int button, double x, double y) {
	struct timer *t = state;
	if (button == TW_BUTTON_LEFT) {
		if (t->running) {
			t->left = seconds_left(t);
			t->running = false;
		} else {
			t->end = now() + t->left;
			t->running = true;
		}
		return true;
	}
	if (button == TW_BUTTON_RIGHT) {
		t->running = false;
		t->left = t->minutes * 60;
		return true;
	}
	return false;
}

static void scroll(struct tw_widget *w, void *state, int direction) {
	struct timer *t = state;
	if (t->running) {
		return;
	}
	t->minutes -= direction; // up: longer
	t->minutes = t->minutes < 1 ? 1 : t->minutes > 180 ? 180 : t->minutes;
	t->left = t->minutes * 60;
}

static void ring(struct tw_widget *w, const struct timer *t, cairo_t *cr, double cx, double cy,
		double r, double thickness) {
	double share = seconds_left(t) / (t->minutes * 60.0);
	cairo_set_line_width(cr, thickness);
	cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
	tw_widget_set_source(w, cr, TW_COLOR_TRACK);
	cairo_stroke(cr);
	if (share > 0) {
		cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
		cairo_arc(cr, cx, cy, r, -M_PI / 2, -M_PI / 2 + 2 * M_PI * share);
		tw_widget_set_source(w, cr, t->running ? TW_COLOR_ACCENT : TW_COLOR_DIM);
		cairo_stroke(cr);
	}
}

static void clock_text(const struct timer *t, char *out, size_t size) {
	int s = (int)ceil(seconds_left(t));
	snprintf(out, size, "%d:%02d", s / 60, s % 60);
}

static int width(struct tw_widget *w, void *state, int height) {
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
	cairo_t *cr = cairo_create(s);
	double tw = tw_widget_text_width(w, cr, "000:00", 0, 0);
	cairo_destroy(cr);
	cairo_surface_destroy(s);
	return (int)(height * 0.6 + tw + 16);
}

static void draw(struct tw_widget *w, void *state, cairo_t *cr, double width, double height) {
	struct timer *t = state;
	char text[16];
	clock_text(t, text, sizeof(text));
	if (!tw_widget_on_desktop(w)) {
		double r = height * 0.26;
		ring(w, t, cr, 6 + r, height / 2, r, 3);
		tw_widget_set_source(w, cr, t->running ? TW_COLOR_TEXT : TW_COLOR_DIM);
		tw_widget_text(w, cr, text, 12 + 2 * r, 0, width - 12 - 2 * r, height, 0, TW_TEXT_LEFT);
		return;
	}
	double sc = tw_widget_scale(w);
	double r = fmin(width, height) / 2 - 16 * sc;
	ring(w, t, cr, width / 2, height / 2, r, 8 * sc);
	tw_widget_set_source(w, cr, TW_COLOR_TEXT);
	tw_widget_text(w, cr, text, 0, height / 2 - 22 * sc, width, 30 * sc, 26 * sc,
		TW_TEXT_CENTER | TW_TEXT_BOLD);
	const char *what = t->running ? "Focus" : seconds_left(t) < t->minutes * 60 ? "Paused" :
		"Click to start";
	tw_widget_set_source(w, cr, TW_COLOR_DIM);
	tw_widget_text(w, cr, what, 0, height / 2 + 10 * sc, width, 18 * sc, 12 * sc,
		TW_TEXT_CENTER);
}

static char *tooltip(struct tw_widget *w, void *state) {
	struct timer *t = state;
	char *text = malloc(200);
	snprintf(text, 200, "%s\n%d minutes a round, %d done\nClick: %s · right-click: back to "
		"the start · wheel: minutes", t->running ? "Focus time" : "Focus timer", t->minutes,
		t->rounds, t->running ? "pause" : "start");
	return text;
}

TW_WIDGET_CLASS = {
	.api = TW_WIDGET_API,
	.state_size = sizeof(struct timer),
	.interval_ms = 1000,
	.init = init,
	.update = update,
	.width = width,
	.draw = draw,
	.click = click,
	.scroll = scroll,
	.tooltip = tooltip,
};
