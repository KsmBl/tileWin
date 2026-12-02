#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cairo_util.h"
#include "draw.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void pd_color(cairo_t *cr, uint32_t color) {
	cairo_set_source_u32(cr, color);
}

void pd_rect(cairo_t *cr, double x, double y, double w, double h, uint32_t color) {
	if (w <= 0 || h <= 0 || (color & 0xff) == 0) {
		return;
	}
	cairo_set_source_u32(cr, color);
	cairo_rectangle(cr, x, y, w, h);
	cairo_fill(cr);
}

void pd_rounded4(cairo_t *cr, double x, double y, double w, double h,
		double tl, double tr, double br, double bl) {
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + w - tr, y + tr, tr, -M_PI / 2, 0);
	cairo_arc(cr, x + w - br, y + h - br, br, 0, M_PI / 2);
	cairo_arc(cr, x + bl, y + h - bl, bl, M_PI / 2, M_PI);
	cairo_arc(cr, x + tl, y + tl, tl, M_PI, 3 * M_PI / 2);
	cairo_close_path(cr);
}

void pd_rounded(cairo_t *cr, double x, double y, double w, double h, double r) {
	if (r > h / 2) {
		r = h / 2;
	}
	if (r > w / 2) {
		r = w / 2;
	}
	pd_rounded4(cr, x, y, w, h, r, r, r, r);
}

cairo_pattern_t *pd_gradient(const char *stops, double x0, double y0, double x1, double y1) {
	cairo_pattern_t *pattern = cairo_pattern_create_linear(x0, y0, x1, y1);
	char *copy = strdup(stops);
	char *save = NULL;
	int count = 0;
	for (char *tok = strtok_r(copy, " ,", &save); tok; tok = strtok_r(NULL, " ,", &save)) {
		char *colon = strchr(tok, ':');
		double offset = count > 0 ? 1 : 0;
		const char *color_str = tok;
		if (colon) {
			*colon = '\0';
			offset = strtod(tok, NULL);
			color_str = colon + 1;
		}
		uint32_t c;
		if (tw_parse_color(color_str, &c)) {
			cairo_pattern_add_color_stop_rgba(pattern, offset,
				(c >> 24 & 0xff) / 255.0, (c >> 16 & 0xff) / 255.0,
				(c >> 8 & 0xff) / 255.0, (c & 0xff) / 255.0);
			count++;
		}
	}
	free(copy);
	return pattern;
}

bool pd_source(cairo_t *cr, const struct tw_theme *t, const char *base,
		double y, double h, uint32_t fallback) {
	char key[128];
	snprintf(key, sizeof(key), "%s_gradient", base);
	const char *stops = tw_theme_str(t, key, NULL);
	if (stops) {
		cairo_pattern_t *p = pd_gradient(stops, 0, y, 0, y + h);
		cairo_set_source(cr, p);
		cairo_pattern_destroy(p);
		return true;
	}
	uint32_t color = tw_theme_color(t, base, fallback);
	cairo_set_source_u32(cr, color);
	return (color & 0xff) != 0;
}

void pd_fill(cairo_t *cr, const struct tw_theme *t, const char *base,
		double y, double h, uint32_t fallback) {
	if (pd_source(cr, t, base, y, h, fallback)) {
		cairo_fill(cr);
	} else {
		cairo_new_path(cr);
	}
}

// the edges of Windows 95 boxes; the theme's dark scheme darkens them
static uint32_t bevel_hi = 0xffffffff, bevel_light = 0xdfdfdfff, bevel_shadow = 0x808080ff,
	bevel_dark = 0x000000ff;

void pd_set_bevel_colors(uint32_t hi, uint32_t light, uint32_t shadow, uint32_t dark) {
	bevel_hi = hi;
	bevel_light = light;
	bevel_shadow = shadow;
	bevel_dark = dark;
}

void pd_bevel(cairo_t *cr, double x, double y, double w, double h, bool sunken) {
	uint32_t hi = bevel_hi, light = bevel_light, shadow = bevel_shadow, dark = bevel_dark;
	uint32_t o_tl = sunken ? dark : hi, o_br = sunken ? hi : dark;
	uint32_t i_tl = sunken ? shadow : light, i_br = sunken ? light : shadow;
	cairo_save(cr);
	cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
	pd_rect(cr, x, y, w - 1, 1, o_tl);
	pd_rect(cr, x, y, 1, h - 1, o_tl);
	pd_rect(cr, x + w - 1, y, 1, h, o_br);
	pd_rect(cr, x, y + h - 1, w, 1, o_br);
	pd_rect(cr, x + 1, y + 1, w - 3, 1, i_tl);
	pd_rect(cr, x + 1, y + 1, 1, h - 3, i_tl);
	pd_rect(cr, x + w - 2, y + 1, 1, h - 2, i_br);
	pd_rect(cr, x + 1, y + h - 2, w - 2, 1, i_br);
	cairo_restore(cr);
}

void pd_border_sunken_thin(cairo_t *cr, double x, double y, double w, double h) {
	cairo_save(cr);
	cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
	pd_rect(cr, x, y, w - 1, 1, 0x808080ff);
	pd_rect(cr, x, y, 1, h - 1, 0x808080ff);
	pd_rect(cr, x + w - 1, y, 1, h, 0xffffffff);
	pd_rect(cr, x, y + h - 1, w, 1, 0xffffffff);
	cairo_restore(cr);
}

/*
 * Text is drawn hundreds of times a redraw of the taskbar, and most widgets
 * measure their text before drawing it. So there is one Pango context (made
 * fit for each cairo context in turn, which costs nothing when it already is),
 * the few fonts are parsed once, and the size of a text is kept: the next
 * redraw that measures it again only looks it up. Per thread, though only the
 * main one draws.
 */
#define FONTS_MAX 32
#define SIZES_BUCKETS 1024
#define SIZES_MAX 4096

struct font_entry {
	char *name;
	PangoFontDescription *desc;
};

struct size_entry {
	struct size_entry *next;
	uint32_t hash;
	double xx, yx, xy, yy; // the cairo matrix: the size is in device units scaled back
	unsigned long options;  // the hash of the surface's font options
	int w, h;
	size_t font_len;
	char key[];             // font, NUL, text, NUL
};

static __thread PangoContext *context;
static __thread struct font_entry fonts[FONTS_MAX];
static __thread int nfonts;
static __thread struct size_entry *sizes[SIZES_BUCKETS];
static __thread int nsizes;
static __thread cairo_font_options_t *surface_options;

static void sizes_clear(void) {
	for (int b = 0; b < SIZES_BUCKETS; b++) {
		while (sizes[b]) {
			struct size_entry *e = sizes[b];
			sizes[b] = e->next;
			free(e);
		}
	}
	nsizes = 0;
}

void pd_text_cache_clear(void) {
	sizes_clear();
	for (int i = 0; i < nfonts; i++) {
		free(fonts[i].name);
		pango_font_description_free(fonts[i].desc);
	}
	nfonts = 0;
	if (context) {
		g_object_unref(context); // fonts installed since are found by a new one
		context = NULL;
	}
}

static const PangoFontDescription *font_desc(const char *font) {
	for (int i = 0; i < nfonts; i++) {
		if (strcmp(fonts[i].name, font) == 0) {
			return fonts[i].desc;
		}
	}
	if (nfonts == FONTS_MAX) {
		// more fonts than a theme has: start over (no layout outlives a call here)
		for (int i = 0; i < nfonts; i++) {
			free(fonts[i].name);
			pango_font_description_free(fonts[i].desc);
		}
		nfonts = 0;
	}
	fonts[nfonts].name = strdup(font);
	fonts[nfonts].desc = pango_font_description_from_string(font);
	return fonts[nfonts++].desc;
}

static PangoLayout *make_layout(cairo_t *cr, const char *font, const char *text,
		double width) {
	if (!context) {
		context = pango_font_map_create_context(pango_cairo_font_map_get_default());
	}
	pango_cairo_update_context(cr, context);
	PangoLayout *layout = pango_layout_new(context);
	pango_layout_set_font_description(layout, font_desc(font ? font : ""));
	pango_layout_set_text(layout, text ? text : "", -1);
	pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
	if (width > 0) {
		pango_layout_set_width(layout, (int)(width * PANGO_SCALE));
	}
	return layout;
}

static uint32_t size_hash(const char *font, const char *text, const cairo_matrix_t *m,
		unsigned long options) {
	uint32_t h = 2166136261u;
	for (const char *s = font; *s; s++) {
		h = (h ^ (uint8_t)*s) * 16777619u;
	}
	h = (h ^ 0xff) * 16777619u;
	for (const char *s = text; *s; s++) {
		h = (h ^ (uint8_t)*s) * 16777619u;
	}
	double parts[4] = { m->xx, m->yx, m->xy, m->yy };
	const uint8_t *bytes = (const uint8_t *)parts;
	for (size_t i = 0; i < sizeof(parts); i++) {
		h = (h ^ bytes[i]) * 16777619u;
	}
	return (h ^ (uint32_t)options) * 16777619u;
}

void pd_text_size(cairo_t *cr, const char *font, const char *text, int *w, int *h) {
	font = font ? font : "";
	text = text ? text : "";
	cairo_matrix_t m;
	cairo_get_matrix(cr, &m);
	if (!surface_options) {
		surface_options = cairo_font_options_create();
	}
	cairo_surface_get_font_options(cairo_get_target(cr), surface_options);
	unsigned long options = cairo_font_options_hash(surface_options);
	uint32_t hash = size_hash(font, text, &m, options);
	size_t font_len = strlen(font);
	struct size_entry *found = NULL;
	for (struct size_entry *e = sizes[hash % SIZES_BUCKETS]; e; e = e->next) {
		if (e->hash == hash && e->xx == m.xx && e->yx == m.yx && e->xy == m.xy &&
				e->yy == m.yy && e->options == options && e->font_len == font_len &&
				strcmp(e->key, font) == 0 && strcmp(e->key + font_len + 1, text) == 0) {
			found = e;
			break;
		}
	}
	int tw, th;
	if (found) {
		tw = found->w;
		th = found->h;
	} else {
		PangoLayout *layout = make_layout(cr, font, text, -1);
		pango_layout_get_pixel_size(layout, &tw, &th);
		g_object_unref(layout);
		if (nsizes >= SIZES_MAX) {
			sizes_clear(); // texts change (clocks, titles): what is still shown comes back
		}
		size_t text_len = strlen(text);
		struct size_entry *e = malloc(sizeof(*e) + font_len + text_len + 2);
		if (e) {
			*e = (struct size_entry){ .hash = hash, .xx = m.xx, .yx = m.yx, .xy = m.xy,
				.yy = m.yy, .options = options, .w = tw, .h = th, .font_len = font_len };
			memcpy(e->key, font, font_len + 1);
			memcpy(e->key + font_len + 1, text, text_len + 1);
			e->next = sizes[hash % SIZES_BUCKETS];
			sizes[hash % SIZES_BUCKETS] = e;
			nsizes++;
		}
	}
	if (w) {
		*w = tw;
	}
	if (h) {
		*h = th;
	}
}

void pd_text(cairo_t *cr, const char *font, const char *text, double x, double y,
		double w, double h, uint32_t color, enum pd_align align) {
	if (!text || !*text || w <= 2) {
		return;
	}
	PangoLayout *layout = make_layout(cr, font, text, w);
	pango_layout_set_alignment(layout, align == PD_CENTER ? PANGO_ALIGN_CENTER :
		align == PD_RIGHT ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
	int tw, th;
	pango_layout_get_pixel_size(layout, &tw, &th);
	cairo_set_source_u32(cr, color);
	cairo_move_to(cr, x, y + floor((h - th) / 2.0));
	pango_cairo_show_layout(cr, layout);
	g_object_unref(layout);
}

int pd_text_wrapped(cairo_t *cr, const char *font, const char *text, double x, double y,
		double w, int max_lines, uint32_t color, bool draw) {
	if (!text || !*text || w <= 2) {
		return 0;
	}
	PangoLayout *layout = make_layout(cr, font, text, w);
	pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
	if (max_lines > 0) {
		pango_layout_set_height(layout, -max_lines);
	}
	int tw, th;
	pango_layout_get_pixel_size(layout, &tw, &th);
	if (draw) {
		cairo_set_source_u32(cr, color);
		cairo_move_to(cr, x, y);
		pango_cairo_show_layout(cr, layout);
	}
	g_object_unref(layout);
	return th;
}

void pd_icon(cairo_t *cr, cairo_surface_t *icon, double x, double y, double size) {
	if (!icon) {
		pd_glyph_generic_app(cr, x, y, size);
		return;
	}
	int iw = cairo_image_surface_get_width(icon);
	int ih = cairo_image_surface_get_height(icon);
	if (iw <= 0 || ih <= 0) {
		return;
	}
	cairo_save(cr);
	cairo_translate(cr, x, y);
	cairo_scale(cr, size / iw, size / ih);
	cairo_set_source_surface(cr, icon, 0, 0);
	cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
	cairo_paint(cr);
	cairo_restore(cr);
}

/* ---------- glyphs ---------- */

/* One panel of the XP flag: its top and bottom edges wave, the right ones lifted. */
static void xp_panel_path(cairo_t *cr, double x, double y, double w, double h, double wave) {
	cairo_move_to(cr, x, y + wave);
	cairo_curve_to(cr, x + w * 0.4, y - wave * 0.6, x + w * 0.6, y + wave * 0.4, x + w, y - wave);
	cairo_line_to(cr, x + w, y + h - wave);
	cairo_curve_to(cr, x + w * 0.6, y + h + wave * 0.4, x + w * 0.4, y + h - wave * 0.6, x,
		y + h + wave);
	cairo_close_path(cr);
}

void pd_glyph_xp_flag(cairo_t *cr, double x, double y, double size) {
	// light and dark of each panel: red, green, blue and yellow
	static const uint32_t colors[4][2] = {
		{ 0xff8a4aff, 0xd8380aff }, { 0xb6ec5aff, 0x58a412ff },
		{ 0x6cb8ffff, 0x1c62d4ff }, { 0xffe050ff, 0xe8a000ff },
	};
	double gap = size * 0.07, wave = size * 0.07, drop = size * 0.1;
	double half_w = (size - gap) / 2, half = (size - gap - drop) / 2;
	cairo_save(cr);
	cairo_new_path(cr);
	// the shadow under the whole flag
	for (int i = 0; i < 4; i++) {
		double px = x + (i % 2) * (half_w + gap) + size * 0.06;
		double py = y + (i / 2) * (half + gap) + size * 0.08 + (i % 2) * drop;
		xp_panel_path(cr, px, py, half_w, half, wave);
	}
	cairo_set_source_rgba(cr, 0, 0, 0, 0.35);
	cairo_fill(cr);
	for (int i = 0; i < 4; i++) {
		// the right column hangs a little lower: the flag is tilted as it waves
		double px = x + (i % 2) * (half_w + gap);
		double py = y + (i / 2) * (half + gap) + (i % 2) * drop;
		xp_panel_path(cr, px, py, half_w, half, wave);
		cairo_pattern_t *g = cairo_pattern_create_linear(px, py, px + half_w * 0.4, py + half);
		uint32_t a = colors[i][0], b = colors[i][1];
		cairo_pattern_add_color_stop_rgb(g, 0, ((a >> 24) & 0xff) / 255.0,
			((a >> 16) & 0xff) / 255.0, ((a >> 8) & 0xff) / 255.0);
		cairo_pattern_add_color_stop_rgb(g, 1, ((b >> 24) & 0xff) / 255.0,
			((b >> 16) & 0xff) / 255.0, ((b >> 8) & 0xff) / 255.0);
		cairo_set_source(cr, g);
		cairo_fill_preserve(cr);
		cairo_pattern_destroy(g);
		// a gloss over its upper left
		cairo_pattern_t *gloss = cairo_pattern_create_linear(px, py, px, py + half);
		cairo_pattern_add_color_stop_rgba(gloss, 0, 1, 1, 1, 0.45);
		cairo_pattern_add_color_stop_rgba(gloss, 0.5, 1, 1, 1, 0.05);
		cairo_pattern_add_color_stop_rgba(gloss, 1, 1, 1, 1, 0);
		cairo_set_source(cr, gloss);
		cairo_fill(cr);
		cairo_pattern_destroy(gloss);
	}
	cairo_restore(cr);
}

void pd_glyph_windows(cairo_t *cr, double x, double y, double size, uint32_t c1,
		uint32_t c2, uint32_t c3, uint32_t c4, bool wavy) {
	cairo_new_path(cr);
	double gap = size * 0.08;
	double half = (size - gap) / 2;
	uint32_t colors[4] = { c1, c2, c3, c4 };
	for (int i = 0; i < 4; i++) {
		double px = x + (i % 2) * (half + gap);
		double py = y + (i / 2) * (half + gap);
		cairo_set_source_u32(cr, colors[i]);
		if (wavy) {
			double skew = half * 0.12;
			cairo_move_to(cr, px, py + skew);
			cairo_curve_to(cr, px + half * 0.35, py - skew, px + half * 0.65, py + skew * 2,
				px + half, py);
			cairo_line_to(cr, px + half, py + half - skew);
			cairo_curve_to(cr, px + half * 0.65, py + half + skew, px + half * 0.35,
				py + half - skew * 2, px, py + half);
			cairo_close_path(cr);
		} else {
			cairo_rectangle(cr, px, py, half, half);
		}
		cairo_fill(cr);
	}
}

void pd_glyph_speaker(cairo_t *cr, double x, double y, double s, int level,
		bool muted, uint32_t color) {
	cairo_new_path(cr);
	cairo_save(cr);
	cairo_set_source_u32(cr, color);
	cairo_move_to(cr, x + s * 0.12, y + s * 0.38);
	cairo_line_to(cr, x + s * 0.3, y + s * 0.38);
	cairo_line_to(cr, x + s * 0.52, y + s * 0.18);
	cairo_line_to(cr, x + s * 0.52, y + s * 0.82);
	cairo_line_to(cr, x + s * 0.3, y + s * 0.62);
	cairo_line_to(cr, x + s * 0.12, y + s * 0.62);
	cairo_close_path(cr);
	cairo_fill(cr);
	cairo_set_line_width(cr, s * 0.07);
	if (muted) {
		cairo_move_to(cr, x + s * 0.64, y + s * 0.38);
		cairo_line_to(cr, x + s * 0.88, y + s * 0.62);
		cairo_move_to(cr, x + s * 0.88, y + s * 0.38);
		cairo_line_to(cr, x + s * 0.64, y + s * 0.62);
		cairo_stroke(cr);
	} else {
		int waves = level > 66 ? 3 : level > 33 ? 2 : level > 0 ? 1 : 0;
		for (int i = 0; i < waves; i++) {
			double r = s * (0.16 + 0.12 * i);
			cairo_arc(cr, x + s * 0.52, y + s * 0.5, r, -M_PI / 4, M_PI / 4);
			cairo_stroke(cr);
		}
	}
	cairo_restore(cr);
}

void pd_glyph_battery(cairo_t *cr, double x, double y, double s, int percent,
		bool charging, uint32_t color) {
	cairo_new_path(cr);
	cairo_save(cr);
	cairo_set_source_u32(cr, color);
	cairo_set_line_width(cr, s * 0.07);
	double bx = x + s * 0.1, by = y + s * 0.3, bw = s * 0.72, bh = s * 0.4;
	cairo_rectangle(cr, bx, by, bw, bh);
	cairo_stroke(cr);
	cairo_rectangle(cr, bx + bw, by + bh * 0.3, s * 0.08, bh * 0.4);
	cairo_fill(cr);
	if (percent < 0) {
		percent = 0;
	}
	if (percent > 100) {
		percent = 100;
	}
	double inner = (bw - s * 0.14) * percent / 100.0;
	if (percent <= 15 && !charging) {
		cairo_set_source_u32(cr, 0xe81123ff);
	}
	cairo_rectangle(cr, bx + s * 0.07, by + s * 0.07, inner, bh - s * 0.14);
	cairo_fill(cr);
	if (charging) {
		cairo_set_source_u32(cr, color);
		cairo_move_to(cr, x + s * 0.5, y + s * 0.12);
		cairo_line_to(cr, x + s * 0.36, y + s * 0.52);
		cairo_line_to(cr, x + s * 0.48, y + s * 0.52);
		cairo_line_to(cr, x + s * 0.42, y + s * 0.88);
		cairo_line_to(cr, x + s * 0.62, y + s * 0.44);
		cairo_line_to(cr, x + s * 0.5, y + s * 0.44);
		cairo_close_path(cr);
		cairo_fill(cr);
	}
	cairo_restore(cr);
}

void pd_glyph_network(cairo_t *cr, double x, double y, double s, int bars,
		bool wireless, bool connected, uint32_t color) {
	cairo_new_path(cr);
	cairo_save(cr);
	uint32_t dim = (color & 0xffffff00) | 0x50;
	if (wireless) {
		cairo_set_line_width(cr, s * 0.09);
		cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
		double cx = x + s * 0.5, cy = y + s * 0.82;
		for (int i = 0; i < 3; i++) {
			cairo_set_source_u32(cr, connected && bars > i + 1 ? color : dim);
			cairo_arc(cr, cx, cy, s * (0.26 + 0.2 * i), -M_PI * 0.75, -M_PI * 0.25);
			cairo_stroke(cr);
		}
		cairo_set_source_u32(cr, connected ? color : dim);
		cairo_arc(cr, cx, cy, s * 0.07, 0, 2 * M_PI);
		cairo_fill(cr);
	} else {
		cairo_set_source_u32(cr, connected ? color : dim);
		cairo_set_line_width(cr, s * 0.07);
		cairo_rectangle(cr, x + s * 0.15, y + s * 0.15, s * 0.7, s * 0.48);
		cairo_stroke(cr);
		cairo_rectangle(cr, x + s * 0.44, y + s * 0.63, s * 0.12, s * 0.12);
		cairo_rectangle(cr, x + s * 0.28, y + s * 0.75, s * 0.44, s * 0.07);
		cairo_fill(cr);
	}
	if (!connected) {
		cairo_set_source_u32(cr, 0xe81123ff);
		cairo_set_line_width(cr, s * 0.09);
		cairo_move_to(cr, x + s * 0.62, y + s * 0.62);
		cairo_line_to(cr, x + s * 0.9, y + s * 0.9);
		cairo_move_to(cr, x + s * 0.9, y + s * 0.62);
		cairo_line_to(cr, x + s * 0.62, y + s * 0.9);
		cairo_stroke(cr);
	}
	cairo_restore(cr);
}

void pd_glyph_search(cairo_t *cr, double x, double y, double s, uint32_t color) {
	cairo_new_path(cr);
	cairo_save(cr);
	cairo_set_source_u32(cr, color);
	cairo_set_line_width(cr, s * 0.09);
	cairo_arc(cr, x + s * 0.58, y + s * 0.42, s * 0.26, 0, 2 * M_PI);
	cairo_stroke(cr);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_move_to(cr, x + s * 0.39, y + s * 0.61);
	cairo_line_to(cr, x + s * 0.14, y + s * 0.86);
	cairo_stroke(cr);
	cairo_restore(cr);
}

void pd_glyph_arrow(cairo_t *cr, double x, double y, double s, int direction,
		uint32_t color) {
	cairo_new_path(cr);
	cairo_save(cr);
	cairo_set_source_u32(cr, color);
	cairo_translate(cr, x + s / 2, y + s / 2);
	cairo_rotate(cr, direction * M_PI / 2);
	cairo_move_to(cr, -s * 0.15, -s * 0.3);
	cairo_line_to(cr, s * 0.2, 0);
	cairo_line_to(cr, -s * 0.15, s * 0.3);
	cairo_close_path(cr);
	cairo_fill(cr);
	cairo_restore(cr);
}

void pd_glyph_tile(cairo_t *cr, double x, double y, double s, uint32_t color) {
	cairo_new_path(cr);
	cairo_save(cr);
	cairo_set_source_u32(cr, color);
	cairo_set_line_width(cr, s * 0.08);
	cairo_rectangle(cr, x + s * 0.12, y + s * 0.16, s * 0.76, s * 0.68);
	cairo_move_to(cr, x + s * 0.5, y + s * 0.16);
	cairo_line_to(cr, x + s * 0.5, y + s * 0.84);
	cairo_move_to(cr, x + s * 0.5, y + s * 0.5);
	cairo_line_to(cr, x + s * 0.88, y + s * 0.5);
	cairo_stroke(cr);
	cairo_restore(cr);
}

void pd_glyph_overlap(cairo_t *cr, double x, double y, double s, uint32_t color) {
	cairo_new_path(cr);
	cairo_save(cr);
	cairo_set_source_u32(cr, color);
	cairo_set_line_width(cr, s * 0.08);
	cairo_rectangle(cr, x + s * 0.12, y + s * 0.3, s * 0.5, s * 0.5);
	cairo_stroke(cr);
	cairo_rectangle(cr, x + s * 0.38, y + s * 0.14, s * 0.5, s * 0.5);
	cairo_stroke(cr);
	cairo_rectangle(cr, x + s * 0.38, y + s * 0.14, s * 0.5, s * 0.12);
	cairo_fill(cr);
	cairo_restore(cr);
}

void pd_glyph_power(cairo_t *cr, double x, double y, double s, uint32_t color) {
	cairo_new_path(cr);
	cairo_save(cr);
	cairo_set_source_u32(cr, color);
	cairo_set_line_width(cr, s * 0.09);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_arc(cr, x + s * 0.5, y + s * 0.55, s * 0.3, -M_PI * 0.3, M_PI * 1.3);
	cairo_stroke(cr);
	cairo_move_to(cr, x + s * 0.5, y + s * 0.12);
	cairo_line_to(cr, x + s * 0.5, y + s * 0.5);
	cairo_stroke(cr);
	cairo_restore(cr);
}

void pd_glyph_brightness(cairo_t *cr, double x, double y, double s, uint32_t color) {
	cairo_new_path(cr);
	cairo_save(cr);
	cairo_set_source_u32(cr, color);
	cairo_arc(cr, x + s / 2, y + s / 2, s * 0.18, 0, 2 * M_PI);
	cairo_fill(cr);
	cairo_set_line_width(cr, s * 0.07);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	for (int i = 0; i < 8; i++) {
		double a = i * M_PI / 4;
		cairo_move_to(cr, x + s / 2 + cos(a) * s * 0.3, y + s / 2 + sin(a) * s * 0.3);
		cairo_line_to(cr, x + s / 2 + cos(a) * s * 0.42, y + s / 2 + sin(a) * s * 0.42);
	}
	cairo_stroke(cr);
	cairo_restore(cr);
}

/* Adds a stop of color to a gradient, with its alpha scaled and lightened toward white. */
static void led_stop(cairo_pattern_t *pattern, double offset, uint32_t color, double white,
		double alpha) {
	double c[3];
	for (int i = 0; i < 3; i++) {
		double v = (color >> ((3 - i) * 8) & 0xff) / 255.0;
		c[i] = v + (1 - v) * white;
	}
	cairo_pattern_add_color_stop_rgba(pattern, offset, c[0], c[1], c[2],
		(color & 0xff) / 255.0 * alpha);
}

/*
 * The drive lamp: a round LED. Lit, it glows in its color with a halo around
 * it; dark, it is a dim lens with a rim, so it still shows where it sits.
 */
void pd_glyph_disk(cairo_t *cr, double x, double y, double s, bool active, uint32_t color) {
	double cx = x + s / 2, cy = y + s / 2, r = s * 0.33;
	cairo_new_path(cr);
	cairo_save(cr);
	cairo_pattern_t *pattern;
	if (active) {
		// the glow the light throws around the lens
		pattern = cairo_pattern_create_radial(cx, cy, r * 0.8, cx, cy, s * 0.5);
		led_stop(pattern, 0, color, 0, 0.55);
		led_stop(pattern, 1, color, 0, 0);
		cairo_set_source(cr, pattern);
		cairo_arc(cr, cx, cy, s * 0.5, 0, 2 * M_PI);
		cairo_fill(cr);
		cairo_pattern_destroy(pattern);
	}
	// the lens, brightest toward the top left where the light catches it
	pattern = cairo_pattern_create_radial(cx - r * 0.35, cy - r * 0.35, 0, cx, cy, r);
	if (active) {
		led_stop(pattern, 0, color, 0.6, 1);
		led_stop(pattern, 0.55, color, 0.1, 1);
		led_stop(pattern, 1, color, 0, 1);
	} else {
		led_stop(pattern, 0, color, 0, 0.3);
		led_stop(pattern, 1, color, 0, 0.12);
	}
	cairo_set_source(cr, pattern);
	cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
	cairo_fill_preserve(cr);
	cairo_pattern_destroy(pattern);
	// the rim of the lens
	cairo_set_source_u32(cr, (color & 0xffffff00) | (uint32_t)((color & 0xff) * (active ? 0.9 : 0.7)));
	cairo_set_line_width(cr, s * 0.06);
	cairo_stroke(cr);
	// the reflection on the lens
	cairo_save(cr);
	cairo_translate(cr, cx - r * 0.3, cy - r * 0.4);
	cairo_scale(cr, r * 0.38, r * 0.24);
	cairo_arc(cr, 0, 0, 1, 0, 2 * M_PI);
	cairo_restore(cr);
	cairo_set_source_rgba(cr, 1, 1, 1, active ? 0.75 : 0.3);
	cairo_fill(cr);
	cairo_restore(cr);
}

void pd_glyph_generic_app(cairo_t *cr, double x, double y, double size) {
	cairo_new_path(cr);
	double s = size / 16.0;
	pd_rect(cr, x + 1 * s, y + 2 * s, 14 * s, 12 * s, 0x505a64ff);
	pd_rect(cr, x + 2 * s, y + 3 * s, 12 * s, 2 * s, 0x2f8fe0ff);
	pd_rect(cr, x + 2 * s, y + 6 * s, 12 * s, 7 * s, 0xf0f0f0ff);
}

double pd_nice_ceiling(double v) {
	if (!(v > 0)) {
		return 1;
	}
	double power = pow(10, floor(log10(v)));
	double m = v / power;
	return (m <= 1 ? 1 : m <= 2 ? 2 : m <= 5 ? 5 : 10) * power;
}

void pd_format_axis_rate(char *out, size_t size, double bytes_per_second) {
	static const char *const units[] = { "B/s", "kB/s", "MB/s", "GB/s", "TB/s" };
	if (bytes_per_second <= 0) {
		snprintf(out, size, "0");
		return;
	}
	int unit = 0;
	while (bytes_per_second >= 1000 && unit < 4) {
		bytes_per_second /= 1000;
		unit++;
	}
	double whole = round(bytes_per_second);
	snprintf(out, size, fabs(bytes_per_second - whole) < 0.05 ? "%.0f %s" : "%.1f %s",
		bytes_per_second, units[unit]);
}

void pd_chart_axis(cairo_t *cr, const char *font, double x, double y, double w, double h,
		double top, void (*format)(char *out, size_t size, double value), uint32_t line,
		uint32_t label) {
	cairo_save(cr);
	cairo_set_line_width(cr, 1);
	for (int i = 0; i <= 2; i++) {
		double gy = floor(y + h - h * i / 2.0) + 0.5;
		if (i > 0) {
			cairo_move_to(cr, x, gy);
			cairo_line_to(cr, x + w, gy);
		}
	}
	pd_color(cr, line);
	cairo_stroke(cr);
	for (int i = 0; i <= 2; i++) {
		char text[32];
		format(text, sizeof(text), top * i / 2.0);
		int tw = 0, th = 0;
		pd_text_size(cr, font, text, &tw, &th);
		// above its line, the top one below it, the 0 above the bottom edge
		double ty = i == 2 ? y + 1 : y + h - h * i / 2.0 - th - 1;
		pd_text(cr, font, text, x + 3, ty, tw + 2, th, label, PD_LEFT);
	}
	cairo_restore(cr);
}

void pd_chart_hover(cairo_t *cr, const char *font, double x, double y, double w, double h,
		double px, const double *ys, const uint32_t *colors, int n, const char *text,
		uint32_t fg, uint32_t bg, uint32_t line) {
	if (px < x || px > x + w) {
		return;
	}
	cairo_save(cr);
	pd_rect(cr, floor(px), y, 1, h, line);
	for (int i = 0; i < n; i++) {
		if (ys[i] < 0) {
			continue;
		}
		cairo_new_path(cr);
		cairo_arc(cr, px + 0.5, ys[i], 3.5, 0, 2 * M_PI);
		pd_color(cr, colors[i]);
		cairo_fill_preserve(cr);
		pd_color(cr, bg);
		cairo_set_line_width(cr, 1.5);
		cairo_stroke(cr);
	}
	if (text && *text) {
		// its lines, in a box beside the line: right of it, or left near the end
		char lines[8][160];
		int count = 0, widths[8], heights[8], bw = 0, bh = 0;
		for (const char *p = text; p && count < 8; count++) {
			const char *nl = strchr(p, '\n');
			snprintf(lines[count], sizeof(lines[count]), "%.*s",
				nl ? (int)(nl - p) : (int)strlen(p), p);
			widths[count] = heights[count] = 0;
			pd_text_size(cr, font, lines[count], &widths[count], &heights[count]);
			bw = widths[count] > bw ? widths[count] : bw;
			bh += heights[count];
			p = nl ? nl + 1 : NULL;
		}
		bw += 12;
		bh += 8;
		double bx = px + 8, by = y + 4;
		if (bx + bw > x + w) {
			bx = px - 8 - bw;
		}
		if (bx < x) {
			bx = x;
		}
		pd_rounded(cr, bx, by, bw, bh, 4);
		pd_color(cr, (bg & 0xffffff00) | 0xe8);
		cairo_fill_preserve(cr);
		pd_color(cr, (fg & 0xffffff00) | 0x40);
		cairo_set_line_width(cr, 1);
		cairo_stroke(cr);
		double ty = by + 4;
		for (int i = 0; i < count; i++) {
			pd_text(cr, font, lines[i], bx + 6, ty, bw - 12, heights[i], fg, PD_LEFT);
			ty += heights[i];
		}
	}
	cairo_restore(cr);
}

static void pd_rgba(cairo_t *cr, uint32_t c, double alpha) {
	cairo_set_source_rgba(cr, (c >> 24 & 0xff) / 255.0, (c >> 16 & 0xff) / 255.0,
		(c >> 8 & 0xff) / 255.0, alpha);
}

/*
 * How bars look in the theme: smooth, or in blocks as the progress bars of
 * Windows 95 (in a sunken field) and XP were, as the flyouts and the other
 * desktop widgets draw them.
 */

/* A bar of the share used, on its track. */
void pd_share_bar(cairo_t *cr, double x, double y, double w, double h, double share,
		uint32_t track, double track_alpha, uint32_t fill, double radius, enum pd_bar_look look,
		bool dark) {
	if (look != PD_BAR_SMOOTH) {
		// as the Bar style of the other widgets draws it in these themes: a white field
		// (dark in the dark scheme), sunken in Windows 95, framed and round in XP, and
		// the share in whole blocks two apart
		if (look == PD_BAR_BLOCKS_SUNKEN) {
			pd_rect(cr, x, y, w, h, dark ? 0x2c2c2cff : 0xffffffff);
			pd_bevel(cr, x, y, w, h, true);
		} else {
			cairo_new_path(cr);
			pd_rounded(cr, x + 0.5, y + 0.5, w - 1, h - 1, h > 8 ? 3 : 1);
			pd_color(cr, dark ? 0x0a1a40ff : 0xffffffff);
			cairo_fill_preserve(cr);
			pd_color(cr, dark ? 0x3c78e6ff : 0x686868ff);
			cairo_set_line_width(cr, 1);
			cairo_stroke(cr);
		}
		double inset = h >= 10 ? 3 : 2;
		double bh = h - 2 * inset;
		double chunk = fmax(h * (look == PD_BAR_BLOCKS_SUNKEN ? 0.55 : 0.45), 4), gap = 2;
		double bx = x + inset;
		double end = bx + (w - 2 * inset) * (share < 0 ? 0 : share > 100 ? 100 : share) / 100.0;
		while (bh > 0 && bx + chunk <= end + 0.5) {
			cairo_rectangle(cr, bx, y + inset, chunk, bh);
			if (look == PD_BAR_BLOCKS) {
				// the glossy blocks of XP: lighter at the top
				cairo_pattern_t *g = cairo_pattern_create_linear(0, y + inset, 0, y + inset + bh);
				cairo_pattern_add_color_stop_rgb(g, 0, ((fill >> 24 & 0xff) + 255) / 510.0,
					((fill >> 16 & 0xff) + 255) / 510.0, ((fill >> 8 & 0xff) + 255) / 510.0);
				cairo_pattern_add_color_stop_rgb(g, 1, (fill >> 24 & 0xff) / 255.0,
					(fill >> 16 & 0xff) / 255.0, (fill >> 8 & 0xff) / 255.0);
				cairo_set_source(cr, g);
				cairo_fill(cr);
				cairo_pattern_destroy(g);
			} else {
				pd_rgba(cr, fill, 1);
				cairo_fill(cr);
			}
			bx += chunk + gap;
		}
		return;
	}
	double r = radius > h / 2 ? h / 2 : radius;
	pd_rounded(cr, x, y, w, h, r);
	pd_rgba(cr, track, track_alpha);
	cairo_fill(cr);
	if (share > 0) {
		double fw = w * share / 100.0;
		pd_rounded(cr, x, y, fw < 2 * r ? 2 * r : fw, h, r);
		pd_rgba(cr, fill, 1);
		cairo_fill(cr);
	}
}


/* ---------- the Atari ST theme (GEM) ---------- */

void pd_atari_title_bar(cairo_t *cr, double x, double y, double w, double h, const char *font,
		const char *title, uint32_t ink, uint32_t paper, bool closer, bool active) {
	cairo_save(cr);
	cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
	pd_rect(cr, x, y, w, h, paper);
	if (active) {
		for (int yy = 1; yy < h; yy += 2) {
			for (int xx = (yy / 2) % 2; xx < w; xx += 2) {
				pd_rect(cr, x + xx, y + yy, 1, 1, ink);
			}
		}
	}
	pd_rect(cr, x, y + h, w, 1, ink);
	double left = x;
	if (closer) {
		// the close box: a small window with its corner filled
		pd_rect(cr, x, y, h, h, paper);
		pd_rect(cr, x + h - 1, y, 1, h, ink);
		double r = floor((h - 1) / 3.0), cx = x + floor((h - 1) / 2.0), cy = y + floor(h / 2.0);
		pd_rect(cr, cx - r, cy - r, 2 * r + 1, 1, ink);
		pd_rect(cr, cx - r, cy + r, 2 * r + 1, 1, ink);
		pd_rect(cr, cx - r, cy - r, 1, 2 * r + 1, ink);
		pd_rect(cr, cx + r, cy - r, 1, 2 * r + 1, ink);
		pd_rect(cr, cx - r, cy - r, r + 1, r + 1, ink);
		left = x + h;
	}
	cairo_restore(cr);
	if (title && *title) {
		int tw = 0;
		pd_text_size(cr, font, title, &tw, NULL);
		double room = x + w - left - 12;
		double box_w = tw + 12 < room ? tw + 12 : room;
		double box_x = floor(left + 6 + (room - box_w) / 2);
		pd_rect(cr, box_x, y, box_w, h, paper);
		pd_text(cr, font, title, box_x + 6, y, box_w - 12, h, ink, PD_CENTER);
	}
}

void pd_atari_button(cairo_t *cr, double x, double y, double w, double h, const char *font,
		const char *label, bool is_default, bool pressed, uint32_t ink, uint32_t paper) {
	cairo_save(cr);
	cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
	pd_rect(cr, x, y, w, h, pressed ? ink : paper);
	// one black line, three for the button Return presses
	int lines = is_default ? 3 : 1;
	for (int i = 0; i < lines; i++) {
		pd_rect(cr, x + i, y + i, w - 2 * i, 1, ink);
		pd_rect(cr, x + i, y + h - 1 - i, w - 2 * i, 1, ink);
		pd_rect(cr, x + i, y + i, 1, h - 2 * i, ink);
		pd_rect(cr, x + w - 1 - i, y + i, 1, h - 2 * i, ink);
	}
	cairo_restore(cr);
	pd_text(cr, font, label, x, y, w, h, pressed ? paper : ink, PD_CENTER);
}

void pd_atari_outline(cairo_t *cr, double x, double y, double w, double h, uint32_t ink,
		uint32_t paper, bool double_line) {
	cairo_save(cr);
	cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
	pd_rect(cr, x, y, w, h, paper);
	int insets[] = { 0, 3 };
	for (int k = 0; k < (double_line ? 2 : 1); k++) {
		int i = insets[k];
		pd_rect(cr, x + i, y + i, w - 2 * i, 1, ink);
		pd_rect(cr, x + i, y + h - 1 - i, w - 2 * i, 1, ink);
		pd_rect(cr, x + i, y + i, 1, h - 2 * i, ink);
		pd_rect(cr, x + w - 1 - i, y + i, 1, h - 2 * i, ink);
	}
	cairo_restore(cr);
}

void pd_atari_alert_icon(cairo_t *cr, double x, double y, double size, char kind, uint32_t ink,
		uint32_t paper) {
	cairo_save(cr);
	cairo_new_path(cr);
	if (kind == 's') {
		// the stop sign: an octagon, the word in it
		double c = size * 0.29;
		cairo_move_to(cr, x + c, y);
		cairo_line_to(cr, x + size - c, y);
		cairo_line_to(cr, x + size, y + c);
		cairo_line_to(cr, x + size, y + size - c);
		cairo_line_to(cr, x + size - c, y + size);
		cairo_line_to(cr, x + c, y + size);
		cairo_line_to(cr, x, y + size - c);
		cairo_line_to(cr, x, y + c);
		cairo_close_path(cr);
		pd_color(cr, ink);
		cairo_fill(cr);
		char font[64];
		snprintf(font, sizeof(font), "Terminus, DejaVu Sans Mono, Monospace Bold %dpx",
			(int)(size * 0.3));
		pd_text(cr, font, "STOP", x, y, size, size, paper, PD_CENTER);
	} else {
		// a black box, the sign white in it
		pd_rect(cr, x, y, size, size, ink);
		char font[64];
		snprintf(font, sizeof(font), "Terminus, DejaVu Sans Mono, Monospace Bold %dpx",
			(int)(size * 0.8));
		pd_text(cr, font, kind == '?' ? "?" : "!", x, y, size, size, paper, PD_CENTER);
	}
	cairo_restore(cr);
}

/* ---------- the Starship Console theme ---------- */

void pd_console_block(cairo_t *cr, double x, double y, double w, double h, bool round_left,
		bool round_right, uint32_t color) {
	double r = h / 2;
	if (w < h) {
		round_left = round_right = false;
	}
	cairo_new_path(cr);
	if (round_left) {
		cairo_arc(cr, x + r, y + r, r, M_PI / 2, 3 * M_PI / 2);
	} else {
		cairo_move_to(cr, x, y + h);
		cairo_line_to(cr, x, y);
	}
	if (round_right) {
		cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, M_PI / 2);
	} else {
		cairo_line_to(cr, x + w, y);
		cairo_line_to(cr, x + w, y + h);
	}
	cairo_close_path(cr);
	pd_color(cr, color);
	cairo_fill(cr);
}
