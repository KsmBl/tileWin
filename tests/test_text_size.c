/*
 * The sizes of texts the taskbar keeps (panel/draw.c): what pd_text_size
 * answers from what it kept is what laying the text out anew gives, for
 * other fonts, other texts and other scales of the cairo context alike, also
 * after the store was full and after it was cleared.
 */
#include <cairo.h>
#include <pango/pangocairo.h>
#include <stdbool.h>
#include <stdio.h>
#include "draw.h"

static int failures;

static void check(bool ok, const char *what) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) {
		failures++;
	}
}

static void fresh_size(cairo_t *cr, const char *font, const char *text, int *w, int *h) {
	PangoLayout *layout = pango_cairo_create_layout(cr);
	PangoFontDescription *desc = pango_font_description_from_string(font);
	pango_layout_set_font_description(layout, desc);
	pango_font_description_free(desc);
	pango_layout_set_text(layout, text, -1);
	pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
	pango_layout_get_pixel_size(layout, w, h);
	g_object_unref(layout);
}

static bool all_match(cairo_t *cr, const char *const *fonts, int nf,
		const char *const *texts, int nt) {
	for (int round = 0; round < 2; round++) { // the second time from what was kept
		for (int f = 0; f < nf; f++) {
			for (int t = 0; t < nt; t++) {
				int w, h, fw, fh;
				pd_text_size(cr, fonts[f], texts[t], &w, &h);
				fresh_size(cr, fonts[f], texts[t], &fw, &fh);
				if (w != fw || h != fh) {
					printf("     \"%s\" in %s: %dx%d, laid out anew %dx%d\n",
						texts[t], fonts[f], w, h, fw, fh);
					return false;
				}
			}
		}
	}
	return true;
}

int main(void) {
	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 400, 100);
	cairo_t *cr = cairo_create(surface);
	static const char *const fonts[] = { "Sans 10", "Sans Bold 10", "Monospace 14", "Serif 8" };
	static const char *const texts[] = { "12:34", "12:35", "Firefox", "",
		"a much longer title of a window that goes on", "ÄÖÜ ß €", "12:34 " };

	check(all_match(cr, fonts, 4, texts, 7), "kept sizes are those of the text laid out anew");

	int a, b;
	pd_text_size(cr, "Sans 10", "WWWWWWWW", &a, NULL);
	pd_text_size(cr, "Sans 20", "WWWWWWWW", &b, NULL);
	check(b > a, "the same text in a bigger font is wider, not the size kept for the other");

	cairo_save(cr);
	cairo_scale(cr, 2, 2);
	check(all_match(cr, fonts, 4, texts, 7), "and so at a scale of 2");
	cairo_restore(cr);
	cairo_save(cr);
	cairo_scale(cr, 1.25, 1.25);
	check(all_match(cr, fonts, 4, texts, 7), "and at a scale of 1.25");
	cairo_restore(cr);

	// more texts than are kept: it starts over and still answers right
	char text[32];
	bool right = true;
	for (int i = 0; i < 10000 && right; i++) {
		snprintf(text, sizeof(text), "%d%%", i);
		int w, h, fw, fh;
		pd_text_size(cr, "Sans 10", text, &w, &h);
		fresh_size(cr, "Sans 10", text, &fw, &fh);
		right = w == fw && h == fh;
	}
	check(right, "10000 texts, more than are kept, are all measured right");

	pd_text_cache_clear();
	check(all_match(cr, fonts, 4, texts, 7), "after clearing what was kept, too");

	cairo_destroy(cr);
	cairo_surface_destroy(surface);
	pd_text_cache_clear();
	if (failures) {
		printf("%d failed\n", failures);
		return 1;
	}
	printf("all passed\n");
	return 0;
}
