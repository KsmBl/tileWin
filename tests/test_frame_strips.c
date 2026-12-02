/*
 * The frame of a window is drawn in four strips (sway/wm/decoration.c): the
 * top with the title and the buttons, the bottom, the left and the right. While
 * a window is made only wider or narrower, the left and the right strip are
 * not drawn again (the right one only moves), so for every theme they have to
 * look the same whatever the width of the window. (Not so the top and the
 * bottom with the height: Vista's and 7's run a gradient down the whole
 * window.) This draws them as the compositor does at two widths and compares
 * the pixels.
 */
#include <cairo.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "sway/tilewin.h"
#include "tw_theme.h"

static int failures;

static cairo_surface_t *strip(const struct tw_theme *theme, const struct tw_frame *frame,
		int x, int y, int w, int h, float scale) {
	int pw = (int)ceil(w * scale), ph = (int)ceil(h * scale);
	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
	cairo_t *cr = cairo_create(surface);
	cairo_scale(cr, (double)pw / w, (double)ph / h);
	cairo_translate(cr, -x, -y);
	cairo_rectangle(cr, x, y, w, h);
	cairo_clip(cr);
	tw_style_draw_frame(cr, theme, frame);
	cairo_destroy(cr);
	cairo_surface_flush(surface);
	return surface;
}

static bool same(cairo_surface_t *a, cairo_surface_t *b) {
	int w = cairo_image_surface_get_width(a), h = cairo_image_surface_get_height(a);
	if (w != cairo_image_surface_get_width(b) || h != cairo_image_surface_get_height(b)) {
		return false;
	}
	int stride = cairo_image_surface_get_stride(a);
	const unsigned char *pa = cairo_image_surface_get_data(a);
	const unsigned char *pb = cairo_image_surface_get_data(b);
	for (int y = 0; y < h; y++) {
		if (memcmp(pa + (size_t)y * stride, pb + (size_t)y * stride, (size_t)w * 4) != 0) {
			return false;
		}
	}
	return true;
}

enum side { LEFT, RIGHT };

static cairo_surface_t *side_strip(const struct tw_theme *theme, struct tw_frame frame,
		int width, int height, enum side side, float scale) {
	frame.width = width;
	frame.height = height;
	struct tw_insets in;
	int grab;
	tw_style_insets(theme, frame.maximized, &in, &grab);
	int mid_h = height - in.top - in.bottom;
	return side == LEFT ?
		strip(theme, &frame, -grab, in.top, in.left + grab, mid_h, scale) :
		strip(theme, &frame, width - in.right, in.top, in.right + grab, mid_h, scale);
}

static void compare(const char *name, const struct tw_theme *theme, struct tw_frame frame,
		enum side side, float scale) {
	cairo_surface_t *a = side_strip(theme, frame, 500, 340, side, scale);
	cairo_surface_t *b = side_strip(theme, frame, 731, 340, side, scale);
	if (!same(a, b)) {
		printf("FAIL %s: the %s strip (%s%s%s, scale %.2f) changes with the width\n", name,
			side == LEFT ? "left" : "right", frame.focused ? "focused" : "unfocused",
			frame.maximized ? ", maximized" : "", frame.dialog ? ", dialog" : "", scale);
		failures++;
	}
	cairo_surface_destroy(a);
	cairo_surface_destroy(b);
}

int main(void) {
	static const char *const themes[] = { "atari", "console", "moderncc", "sway", "vista",
		"win1", "win10", "win11", "win2000", "win3", "win7", "win8", "win95", "winxp",
		"winxp-dark" };
	static const float scales[] = { 1.0f, 1.5f };
	for (size_t t = 0; t < sizeof(themes) / sizeof(themes[0]); t++) {
		char *error = NULL;
		struct tw_theme *theme = tw_theme_load(themes[t], &error);
		if (!theme) {
			printf("FAIL %s does not load: %s\n", themes[t], error ? error : "?");
			failures++;
			continue;
		}
		for (int state = 0; state < 8; state++) {
			struct tw_frame frame = {
				.focused = state & 1,
				.maximized = state & 2,
				.dialog = state & 4,
				.title = "A window with a title",
			};
			for (size_t s = 0; s < sizeof(scales) / sizeof(scales[0]); s++) {
				compare(themes[t], theme, frame, LEFT, scales[s]);
				compare(themes[t], theme, frame, RIGHT, scales[s]);
			}
		}
		tw_theme_free(theme);
		printf("ok   %s\n", themes[t]);
	}
	if (failures) {
		printf("%d failed\n", failures);
		return 1;
	}
	printf("all passed\n");
	return 0;
}
