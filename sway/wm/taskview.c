/*
 * Task view (Win+Tab): thumbnails of the windows of a desktop and a strip of
 * all desktops (workspaces) of the output. Click a window to switch to it,
 * click a desktop to go to it and see its windows (click it again to close
 * the view), drag windows onto desktops or "New desktop" to move them, close
 * windows and desktops. Drag a desktop along the strip to give it another
 * place; click its name to rename it.
 */
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <linux/input-event-codes.h>
#include <pango/pangocairo.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include "sway/commands.h"
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/ipc-server.h"
#include "sway/output.h"
#include "sway/server.h"
#include "sway/tilewin.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "cairo_util.h"
#include "list.h"
#include "log.h"
#include "stringop.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MARGIN 48
#define GAP 32
#define TITLE_H 30
#define MIN_CARD_W 180
#define STRIP_H 180
#define DESK_W 200
#define DESK_GAP 24
#define LABEL_H 26
#define DRAG_THRESHOLD 8
#define REFRESH_MS 1000
#define TILE 256 // the chrome is shown in tiles this big (logical pixels)

struct tv_window {
	struct sway_container *con;
	struct wlr_box card;  // title bar and thumbnail, output-local
	struct wlr_box thumb;
	struct wlr_box close;
	struct wlr_scene_tree *tree;
};

struct tv_desk {
	struct sway_workspace *ws; // NULL for "New desktop" or a destroyed desktop
	bool is_new;
	struct wlr_box preview;
	struct wlr_box close;
	struct wlr_scene_tree *tree;
};

enum tv_target {
	TV_NONE,
	TV_WINDOW,
	TV_WINDOW_CLOSE,
	TV_DESK,
	TV_DESK_CLOSE,
	TV_DESK_LABEL, // the name under a desktop: a click renames it
};

static struct {
	bool active;
	struct sway_seat *seat;
	struct sway_output *output;
	struct sway_workspace *shown; // desktop whose windows are shown
	struct wlr_scene_tree *tree;
	/*
	 * The chrome (the backdrop, the titles of the windows, the desktops) is
	 * drawn into one picture of the screen that is kept, and shown in tiles
	 * that share its pixels: a change of the hover draws again only the boxes
	 * of what was and what is hovered, and only their tiles are handed over
	 * again (it was a new picture of the whole screen, at 4K some 33 MB, for
	 * every move from one window to the next and every second).
	 */
	struct wlr_scene_tree *chrome;
	struct wlr_scene_buffer **tiles;
	int tiles_x, tiles_y, tile_px; // tile_px: a tile in buffer pixels
	cairo_surface_t *canvas;
	float canvas_scale;
	uint32_t layout_sig, content_sig; // of what was shown at the last build
	struct wlr_scene_tree *thumbs;
	/*
	 * The close button of the desktop under the pointer: over the copy of the
	 * desktop (its wallpaper, its windows), which is over the chrome and would
	 * hide it.
	 */
	struct wlr_scene_buffer *desk_close;
	list_t *windows; // struct tv_window *
	list_t *desks;   // struct tv_desk *
	int columns;
	enum tv_target hover;
	int hover_index;
	int selected; // window selected with the keyboard, -1 for none
	struct {
		bool pressed;
		enum tv_target target;
		int index;
		double x, y;   // press position, output-local
		bool dragging;
		double dx, dy; // pointer offset in the dragged thumbnail
		int drop_slot; // where a dragged desktop lands: before that desktop
	} press;
	struct {
		struct sway_workspace *ws; // the desktop being renamed, NULL for none
		char text[64];
		bool fresh; // the name is selected: typing replaces it
	} edit;
	struct wl_event_source *refresh;
	struct wl_event_source *idle;
} tv;

static void rebuild(void);

bool tw_taskview_active(void) {
	return tv.active;
}

/* ---------- theme ---------- */

static uint32_t theme_color(const char *key, uint32_t fallback) {
	return tw_theme_color(tw_theme, key, fallback);
}

static bool classic_style(void) {
	return tw_theme && tw_theme->style && (strcmp(tw_theme->style, "win95") == 0 ||
		strcmp(tw_theme->style, "win3") == 0 || strcmp(tw_theme->style, "win1") == 0 ||
		strcmp(tw_theme->style, "atari") == 0);
}

static double radius(void) {
	const char *style = tw_theme && tw_theme->style ? tw_theme->style : "";
	int fallback = strcmp(style, "win11") == 0 ? 8 :
		strcmp(style, "winxp") == 0 || strcmp(style, "win7") == 0 ? 6 : 0;
	return tw_theme_int(tw_theme, "taskview.radius", fallback);
}

static uint32_t accent(void) {
	return theme_color("taskview.accent", classic_style() ? 0x000080ff : 0x0078d7ff);
}

static const char *font(void) {
	return tw_theme_str(tw_theme, "taskview.font",
		tw_theme_str(tw_theme, "alttab.font", "Segoe UI, Noto Sans 10"));
}

/* ---------- drawing ---------- */

static void rounded(cairo_t *cr, double x, double y, double w, double h, double r) {
	if (r <= 0) {
		cairo_rectangle(cr, x, y, w, h);
		return;
	}
	r = fmin(r, fmin(w, h) / 2);
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
	cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
	cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
	cairo_close_path(cr);
}

static void draw_label(cairo_t *cr, const char *text, double x, double y, double w,
		double h, uint32_t color, bool center) {
	if (!text || !*text || w <= 4) {
		return;
	}
	PangoLayout *layout = pango_cairo_create_layout(cr);
	PangoFontDescription *desc = pango_font_description_from_string(font());
	pango_layout_set_font_description(layout, desc);
	pango_font_description_free(desc);
	pango_layout_set_text(layout, text, -1);
	pango_layout_set_width(layout, (int)(w * PANGO_SCALE));
	pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
	pango_layout_set_single_paragraph_mode(layout, true);
	int tw, th;
	pango_layout_get_pixel_size(layout, &tw, &th);
	cairo_set_source_u32(cr, color);
	cairo_move_to(cr, center ? x + (w - tw) / 2 : x, y + floor((h - th) / 2));
	pango_cairo_show_layout(cr, layout);
	g_object_unref(layout);
}

static void draw_close(cairo_t *cr, const struct wlr_box *b, bool hot, uint32_t fg) {
	if (hot) {
		rounded(cr, b->x, b->y, b->width, b->height, radius() > 0 ? 4 : 0);
		cairo_set_source_u32(cr, 0xe81123ff);
		cairo_fill(cr);
		fg = 0xffffffff;
	}
	double cx = b->x + b->width / 2.0, cy = b->y + b->height / 2.0, s = 5;
	cairo_set_source_u32(cr, fg);
	cairo_set_line_width(cr, 1.5);
	cairo_move_to(cr, cx - s, cy - s);
	cairo_line_to(cr, cx + s, cy + s);
	cairo_move_to(cr, cx + s, cy - s);
	cairo_line_to(cr, cx - s, cy + s);
	cairo_stroke(cr);
}

/* The name shown under a desktop: the one it was given, or "Desktop <n>". */
static void desk_label(struct sway_workspace *ws, int number, char *out, size_t size) {
	const char *given = tw_desktop_label(ws);
	if (given) {
		snprintf(out, size, "%s", given);
	} else {
		snprintf(out, size, "Desktop %d", number);
	}
}

/* The name of a desktop as a field being typed into, with its caret. */
static void draw_edit(cairo_t *cr, const struct wlr_box *b) {
	double pad = 6;
	cairo_rectangle(cr, b->x, b->y + 2, b->width, b->height - 4);
	cairo_set_source_u32(cr, theme_color("menu.field_bg", 0xffffffff));
	cairo_fill(cr);
	cairo_rectangle(cr, b->x + 0.5, b->y + 2.5, b->width - 1, b->height - 5);
	cairo_set_source_u32(cr, accent());
	cairo_set_line_width(cr, 1);
	cairo_stroke(cr);
	PangoLayout *layout = pango_cairo_create_layout(cr);
	PangoFontDescription *desc = pango_font_description_from_string(font());
	pango_layout_set_font_description(layout, desc);
	pango_font_description_free(desc);
	pango_layout_set_text(layout, tv.edit.text, -1);
	int tw, th;
	pango_layout_get_pixel_size(layout, &tw, &th);
	double room = b->width - 2 * pad - 2;
	double tx = b->x + pad + (tw > room ? room - tw : 0); // the end stays in view
	double ty = b->y + floor((b->height - th) / 2);
	cairo_save(cr);
	cairo_rectangle(cr, b->x + 2, b->y + 2, b->width - 4, b->height - 4);
	cairo_clip(cr);
	if (tv.edit.fresh && *tv.edit.text) {
		cairo_rectangle(cr, tx - 1, ty, tw + 2, th);
		cairo_set_source_u32(cr, accent());
		cairo_fill(cr);
	}
	cairo_set_source_u32(cr, tv.edit.fresh && *tv.edit.text ? 0xffffffff :
		theme_color("menu.field_fg", 0x000000ff));
	cairo_move_to(cr, tx, ty);
	pango_cairo_show_layout(cr, layout);
	if (!tv.edit.fresh || !*tv.edit.text) {
		cairo_rectangle(cr, tx + tw + 1, ty + 1, 1, th - 2);
		cairo_set_source_u32(cr, theme_color("menu.field_fg", 0x000000ff));
		cairo_fill(cr);
	}
	cairo_restore(cr);
	g_object_unref(layout);
}

/* The box of the name under a desktop. */
static struct wlr_box label_box(const struct tv_desk *d) {
	return (struct wlr_box){ d->preview.x - DESK_GAP / 2 + 4, d->preview.y + d->preview.height,
		d->preview.width + DESK_GAP - 8, LABEL_H };
}

static bool target_is(enum tv_target target, int index) {
	return tv.hover == target && tv.hover_index == index;
}

/* All that a window's card draws: its highlight and the frame of the selection too. */
static struct wlr_box window_reach(const struct tv_window *w) {
	return (struct wlr_box){ w->card.x - 10, w->card.y - 8, w->card.width + 20,
		w->card.height + 18 };
}

/* All that a desktop draws: its frame, its close button and its name. */
static struct wlr_box desk_reach(const struct tv_desk *d) {
	return (struct wlr_box){ d->preview.x - DESK_GAP / 2 - 2, d->preview.y - 8,
		d->preview.width + DESK_GAP + 4, d->preview.height + LABEL_H + 16 };
}

static bool meets(const struct wlr_box *a, const struct wlr_box *b) {
	return a->x < b->x + b->width && b->x < a->x + a->width &&
		a->y < b->y + b->height && b->y < a->y + a->height;
}

/* The chrome where it meets the box; the cairo context is clipped to it. */
static void paint_chrome(cairo_t *cr, const struct wlr_box *dirty) {
	int W = tv.output->width, H = tv.output->height;
	float scale = tv.output->wlr_output->scale;
	uint32_t fg = theme_color("taskview.fg", 0xffffffff);
	uint32_t hover_bg = theme_color("taskview.hover", 0xffffff26);
	// the backdrop replaces what was there: the picture is kept between draws
	cairo_save(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_u32(cr, theme_color("taskview.bg", 0x141414d8));
	cairo_paint(cr);
	cairo_restore(cr);

	for (int i = 0; i < tv.windows->length; i++) {
		struct tv_window *w = tv.windows->items[i];
		struct wlr_box reach = window_reach(w);
		if (!meets(&reach, dirty)) {
			continue;
		}
		bool dragged = tv.press.dragging && tv.press.index == i;
		bool hot = !tv.press.dragging && (target_is(TV_WINDOW, i) || target_is(TV_WINDOW_CLOSE, i));
		bool selected = i == tv.selected;
		struct wlr_box c = w->card;
		if (hot || selected || dragged) {
			rounded(cr, c.x - 6, c.y - 4, c.width + 12, c.height + 10, radius());
			cairo_set_source_u32(cr, hover_bg);
			cairo_fill(cr);
		}
		if (selected) {
			rounded(cr, c.x - 6, c.y - 4, c.width + 12, c.height + 10, radius());
			cairo_set_source_u32(cr, accent());
			cairo_set_line_width(cr, 3);
			cairo_stroke(cr);
		}
		if (dragged) {
			continue;
		}
		// placeholder behind the thumbnail, visible while a window has no buffer
		cairo_rectangle(cr, w->thumb.x, w->thumb.y, w->thumb.width, w->thumb.height);
		cairo_set_source_u32(cr, 0x00000060);
		cairo_fill(cr);
		double tx = c.x + 4;
		cairo_surface_t *icon = w->con->view ?
			tw_icon_for_view(w->con->view, (int)ceil(20 * scale)) : NULL;
		if (icon) {
			int iw = cairo_image_surface_get_width(icon);
			cairo_save(cr);
			cairo_translate(cr, tx, c.y + (TITLE_H - 20) / 2.0);
			cairo_scale(cr, 20.0 / iw, 20.0 / iw);
			cairo_set_source_surface(cr, icon, 0, 0);
			cairo_paint(cr);
			cairo_restore(cr);
			tx += 26;
		}
		draw_label(cr, w->con->title, tx, c.y, c.x + c.width - tx - (hot ? 32 : 4), TITLE_H,
			fg, false);
		if (hot) {
			draw_close(cr, &w->close, target_is(TV_WINDOW_CLOSE, i), fg);
		}
	}
	if (tv.windows->length == 0) {
		draw_label(cr, "No windows on this desktop", 0, 0, W, H - STRIP_H, fg, true);
	}

	// desktop strip
	cairo_rectangle(cr, 0, H - STRIP_H, W, STRIP_H);
	cairo_set_source_u32(cr, theme_color("taskview.strip", 0x00000040));
	cairo_fill(cr);
	struct sway_workspace *active = output_get_active_workspace(tv.output);
	uint32_t wallpaper = tw_theme_color(tw_theme, "wallpaper.color", 0x3a6ea5ff);
	int number = 0;
	for (int i = 0; i < tv.desks->length; i++) {
		struct tv_desk *d = tv.desks->items[i];
		if (!d->ws && !d->is_new) {
			continue;
		}
		struct wlr_box p = d->preview;
		struct wlr_box reach = desk_reach(d);
		if (!meets(&reach, dirty)) {
			if (!d->is_new) {
				number++; // the numbers of the names go on
			}
			continue;
		}
		bool desk_drag = tv.press.dragging && tv.press.target == TV_DESK;
		bool hot = !desk_drag && (target_is(TV_DESK, i) || target_is(TV_DESK_CLOSE, i));
		if (d->is_new) {
			rounded(cr, p.x + 0.5, p.y + 0.5, p.width - 1, p.height - 1, radius());
			cairo_set_source_u32(cr, hot ? 0xffffff40 : 0xffffff18);
			cairo_fill_preserve(cr);
			cairo_set_source_u32(cr, hot ? accent() : 0xffffff60);
			cairo_set_line_width(cr, hot ? 2 : 1);
			cairo_stroke(cr);
			double cx = p.x + p.width / 2.0, cy = p.y + p.height / 2.0;
			cairo_set_source_u32(cr, fg);
			cairo_set_line_width(cr, 2);
			cairo_move_to(cr, cx - 12, cy);
			cairo_line_to(cr, cx + 12, cy);
			cairo_move_to(cr, cx, cy - 12);
			cairo_line_to(cr, cx, cy + 12);
			cairo_stroke(cr);
			draw_label(cr, "New desktop", p.x, p.y + p.height, p.width, LABEL_H, fg, true);
			continue;
		}
		number++;
		if (desk_drag && tv.press.index == i) {
			// its place, while the desktop itself follows the pointer
			rounded(cr, p.x + 0.5, p.y + 0.5, p.width - 1, p.height - 1, radius());
			cairo_set_source_u32(cr, 0xffffff18);
			cairo_fill_preserve(cr);
			cairo_set_source_u32(cr, 0xffffff60);
			cairo_set_line_width(cr, 1);
			cairo_stroke(cr);
			continue;
		}
		cairo_rectangle(cr, p.x, p.y, p.width, p.height);
		cairo_set_source_u32(cr, wallpaper);
		cairo_fill(cr);
		bool current = d->ws == active, shown = d->ws == tv.shown;
		if (current || hot || shown) {
			cairo_rectangle(cr, p.x - 2, p.y - 2, p.width + 4, p.height + 4);
			cairo_set_source_u32(cr, hot || current ? accent() : 0xffffff90);
			cairo_set_line_width(cr, hot ? 4 : 3);
			cairo_stroke(cr);
		}
		struct wlr_box lb = label_box(d);
		if (tv.edit.ws == d->ws) {
			draw_edit(cr, &lb);
		} else {
			char label[64];
			desk_label(d->ws, number, label, sizeof(label));
			if (target_is(TV_DESK_LABEL, i) && !tv.press.dragging &&
					isdigit((unsigned char)d->ws->name[0])) {
				// it can be renamed: a field shows on hover, as on Windows
				rounded(cr, lb.x, lb.y + 2, lb.width, lb.height - 4, radius() > 0 ? 4 : 0);
				cairo_set_source_u32(cr, hover_bg);
				cairo_fill(cr);
			}
			draw_label(cr, label, p.x, p.y + p.height, p.width, LABEL_H, fg, true);
		}
	}
	if (tv.press.dragging && tv.press.target == TV_DESK && tv.press.drop_slot >= 0) {
		// where the dragged desktop lands: a line in the gap before that desktop
		struct tv_desk *before = tv.desks->items[tv.press.drop_slot];
		double lx = before->preview.x - DESK_GAP / 2.0;
		cairo_rectangle(cr, lx - 2, before->preview.y - 6, 4, before->preview.height + 12);
		cairo_set_source_u32(cr, accent());
		cairo_fill(cr);
	}
}

static const cairo_user_data_key_t canvas_key;

static void drop_canvas(void) {
	if (tv.tiles) {
		for (int i = 0; i < tv.tiles_x * tv.tiles_y; i++) {
			if (tv.tiles[i]) {
				wlr_scene_node_destroy(&tv.tiles[i]->node);
			}
		}
		free(tv.tiles);
	}
	tv.tiles = NULL;
	tv.tiles_x = tv.tiles_y = 0;
	if (tv.canvas) {
		cairo_surface_destroy(tv.canvas); // the tiles shown still hold it
	}
	tv.canvas = NULL;
}

/* The picture and its tiles for the size and scale of the screen; false if none. */
static bool ensure_canvas(void) {
	float scale = tv.output->wlr_output->scale;
	int pw = (int)ceil(tv.output->width * scale), ph = (int)ceil(tv.output->height * scale);
	if (tv.canvas && tv.canvas_scale == scale &&
			cairo_image_surface_get_width(tv.canvas) == pw &&
			cairo_image_surface_get_height(tv.canvas) == ph) {
		return true;
	}
	drop_canvas();
	tv.canvas = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
	if (cairo_surface_status(tv.canvas) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(tv.canvas);
		tv.canvas = NULL;
		return false;
	}
	tv.canvas_scale = scale;
	// tiles only where they meet whole pixels; at a fractional scale one picture
	bool whole = scale == floorf(scale) && scale >= 1;
	tv.tile_px = whole ? TILE * (int)scale : (pw > ph ? pw : ph);
	tv.tiles_x = (pw + tv.tile_px - 1) / tv.tile_px;
	tv.tiles_y = (ph + tv.tile_px - 1) / tv.tile_px;
	tv.tiles = calloc(tv.tiles_x * tv.tiles_y, sizeof(*tv.tiles));
	if (!tv.tiles) {
		drop_canvas();
		return false;
	}
	for (int i = 0; i < tv.tiles_x * tv.tiles_y; i++) {
		tv.tiles[i] = wlr_scene_buffer_create(tv.chrome, NULL);
	}
	return true;
}

/* Hands a tile its part of the picture again. */
static void show_tile(int tx, int ty) {
	struct wlr_scene_buffer *node = tv.tiles[ty * tv.tiles_x + tx];
	if (!node) {
		return;
	}
	int pw = cairo_image_surface_get_width(tv.canvas);
	int ph = cairo_image_surface_get_height(tv.canvas);
	int stride = cairo_image_surface_get_stride(tv.canvas);
	int x = tx * tv.tile_px, y = ty * tv.tile_px;
	int w = pw - x < tv.tile_px ? pw - x : tv.tile_px;
	int h = ph - y < tv.tile_px ? ph - y : tv.tile_px;
	unsigned char *data = cairo_image_surface_get_data(tv.canvas) + (size_t)y * stride + x * 4;
	cairo_surface_t *tile = cairo_image_surface_create_for_data(data, CAIRO_FORMAT_ARGB32,
		w, h, stride);
	// the pixels are the picture's: it lives as long as the tile does
	cairo_surface_set_user_data(tile, &canvas_key, cairo_surface_reference(tv.canvas),
		(cairo_destroy_func_t)cairo_surface_destroy);
	if (tv.tiles_x * tv.tiles_y == 1) {
		tw_scene_buffer_set_surface(node, tile, tv.output->width, tv.output->height);
		wlr_scene_node_set_position(&node->node, 0, 0);
	} else {
		int s = (int)tv.canvas_scale;
		tw_scene_buffer_set_surface(node, tile, w / s, h / s);
		wlr_scene_node_set_position(&node->node, x / s, y / s);
	}
}

static void show_desk_close(void);

/* Draws the chrome again where it meets the box (output-local), and shows that. */
static void render_chrome_box(struct wlr_box dirty) {
	if (!tv.active || !tv.chrome) {
		return;
	}
	int W = tv.output->width, H = tv.output->height;
	if (!tv.canvas || tv.canvas_scale != tv.output->wlr_output->scale ||
			cairo_image_surface_get_width(tv.canvas) !=
				(int)ceil(W * tv.output->wlr_output->scale) ||
			cairo_image_surface_get_height(tv.canvas) !=
				(int)ceil(H * tv.output->wlr_output->scale)) {
		dirty = (struct wlr_box){ 0, 0, W, H }; // a new picture: all of it
	}
	if (!ensure_canvas()) {
		return;
	}
	struct wlr_box screen = { 0, 0, W, H };
	if (!wlr_box_intersection(&dirty, &dirty, &screen)) {
		return;
	}
	float scale = tv.canvas_scale;
	cairo_t *cr = cairo_create(tv.canvas);
	cairo_scale(cr, scale, scale);
	cairo_rectangle(cr, dirty.x, dirty.y, dirty.width, dirty.height);
	cairo_clip(cr);
	paint_chrome(cr, &dirty);
	cairo_destroy(cr);
	cairo_surface_flush(tv.canvas);

	int x0 = (int)floor(dirty.x * scale), y0 = (int)floor(dirty.y * scale);
	int x1 = (int)ceil((dirty.x + dirty.width) * scale);
	int y1 = (int)ceil((dirty.y + dirty.height) * scale);
	for (int ty = y0 / tv.tile_px; ty < tv.tiles_y && ty * tv.tile_px < y1; ty++) {
		for (int tx = x0 / tv.tile_px; tx < tv.tiles_x && tx * tv.tile_px < x1; tx++) {
			show_tile(tx, ty);
		}
	}
	show_desk_close();
}

/* The close button of the desktop under the pointer, if it has one, over its copy. */
static void show_desk_close(void) {
	if (!tv.desk_close) {
		return;
	}
	struct tv_desk *d = NULL;
	for (int i = 0; i < tv.desks->length && !tv.press.dragging && tv.desks->length > 2; i++) {
		struct tv_desk *desk = tv.desks->items[i];
		if (!desk->is_new && (target_is(TV_DESK, i) || target_is(TV_DESK_CLOSE, i) ||
				target_is(TV_DESK_LABEL, i))) {
			d = desk;
		}
	}
	if (!d) {
		wlr_scene_node_set_enabled(&tv.desk_close->node, false);
		return;
	}
	float scale = tv.output->wlr_output->scale;
	int pw = (int)ceil(d->close.width * scale), ph = (int)ceil(d->close.height * scale);
	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
	cairo_t *cr = cairo_create(surface);
	cairo_scale(cr, scale, scale);
	struct wlr_box b = { 0, 0, d->close.width, d->close.height };
	bool hot = target_is(TV_DESK_CLOSE, list_find(tv.desks, d));
	rounded(cr, b.x, b.y, b.width, b.height, 4);
	cairo_set_source_u32(cr, hot ? 0xe81123ff : 0x000000a0);
	cairo_fill(cr);
	draw_close(cr, &b, false, 0xffffffff);
	cairo_destroy(cr);
	cairo_surface_flush(surface);
	tw_scene_buffer_set_surface(tv.desk_close, surface, d->close.width, d->close.height);
	wlr_scene_node_set_position(&tv.desk_close->node, d->close.x, d->close.y);
	wlr_scene_node_set_enabled(&tv.desk_close->node, true);
	wlr_scene_node_raise_to_top(&tv.desk_close->node);
}

static void render_chrome(void) {
	if (tv.active && tv.output) {
		render_chrome_box((struct wlr_box){ 0, 0, tv.output->width, tv.output->height });
	}
}

/* What a hover on that target draws; nothing for none. */
static struct wlr_box target_reach(enum tv_target target, int index) {
	if ((target == TV_WINDOW || target == TV_WINDOW_CLOSE) && index >= 0 &&
			index < tv.windows->length) {
		return window_reach(tv.windows->items[index]);
	}
	if ((target == TV_DESK || target == TV_DESK_CLOSE || target == TV_DESK_LABEL) &&
			index >= 0 && index < tv.desks->length) {
		return desk_reach(tv.desks->items[index]);
	}
	return (struct wlr_box){ 0 };
}

/* Draws again what the hover changed: what was hovered and what is now. */
static void render_hover_change(enum tv_target before, int before_index) {
	struct wlr_box a = target_reach(before, before_index);
	struct wlr_box b = target_reach(tv.hover, tv.hover_index);
	if (wlr_box_empty(&a) && wlr_box_empty(&b)) {
		return;
	}
	if (!wlr_box_empty(&a)) {
		render_chrome_box(a);
	}
	if (!wlr_box_empty(&b) && !(a.x == b.x && a.y == b.y && a.width == b.width &&
			a.height == b.height)) {
		render_chrome_box(b);
	}
}

/* ---------- thumbnails ---------- */

static void collect_view(struct sway_container *con, void *data) {
	list_t *list = data;
	if (con->view && con->view->surface && !con->node.destroying) {
		list_add(list, con);
	}
}

static void content_size(struct sway_container *con, double *w, double *h) {
	*w = con->pending.content_width > 0 ? con->pending.content_width : con->pending.width;
	*h = con->pending.content_height > 0 ? con->pending.content_height : con->pending.height;
	if (*w < 1) {
		*w = 1;
	}
	if (*h < 1) {
		*h = 1;
	}
}

static void layout_windows(void) {
	int n = tv.windows->length;
	if (n == 0) {
		return;
	}
	int W = tv.output->width, H = tv.output->height;
	struct wlr_box area = { MARGIN, MARGIN, W - 2 * MARGIN, H - STRIP_H - MARGIN - 16 };
	int best_cols = 1;
	double best = -1;
	for (int cols = 1; cols <= n; cols++) {
		int rows = (n + cols - 1) / cols;
		double cell_w = (area.width - (cols - 1) * GAP) / (double)cols;
		double cell_h = (area.height - (rows - 1) * GAP) / (double)rows - TITLE_H;
		if (cell_w < 40 || cell_h < 30) {
			break;
		}
		double worst = 1e9;
		for (int i = 0; i < n; i++) {
			double cw, ch;
			content_size(((struct tv_window *)tv.windows->items[i])->con, &cw, &ch);
			worst = fmin(worst, fmin(cell_w / cw, cell_h / ch));
		}
		if (worst > best) {
			best = worst;
			best_cols = cols;
		}
	}
	int cols = best_cols, rows = (n + cols - 1) / cols;
	tv.columns = cols;
	double cell_w = (area.width - (cols - 1) * GAP) / (double)cols;
	double cell_h = (area.height - (rows - 1) * GAP) / (double)rows - TITLE_H;
	double max_scale = tw_theme_double(tw_theme, "taskview.max_scale", 0.6);
	for (int i = 0; i < n; i++) {
		struct tv_window *w = tv.windows->items[i];
		int row = i / cols, col = i % cols;
		int in_row = row < rows - 1 ? cols : n - (rows - 1) * cols;
		double row_x = area.x + (area.width - (in_row * cell_w + (in_row - 1) * GAP)) / 2;
		double cw, ch;
		content_size(w->con, &cw, &ch);
		double s = fmin(fmin(cell_w / cw, cell_h / ch), max_scale);
		int tw = (int)round(cw * s), th = (int)round(ch * s);
		double cx = row_x + col * (cell_w + GAP) + cell_w / 2;
		double cy = area.y + row * (cell_h + TITLE_H + GAP) + TITLE_H + cell_h / 2;
		w->thumb = (struct wlr_box){ (int)round(cx - tw / 2.0), (int)round(cy - th / 2.0), tw, th };
		int card_w = tw > MIN_CARD_W ? tw : MIN_CARD_W;
		w->card = (struct wlr_box){ (int)round(cx - card_w / 2.0), w->thumb.y - TITLE_H,
			card_w, th + TITLE_H };
		w->close = (struct wlr_box){ w->card.x + w->card.width - 28, w->card.y + 3, 24, 24 };
	}
}

static void layout_desks(void) {
	int W = tv.output->width, H = tv.output->height;
	int n = tv.desks->length;
	int dw = DESK_W;
	int max_w = (W - 2 * MARGIN - (n - 1) * DESK_GAP) / (n > 0 ? n : 1);
	if (dw > max_w) {
		dw = max_w > 40 ? max_w : 40;
	}
	int dh = (int)round(dw * (double)H / W);
	if (dh > STRIP_H - LABEL_H - 32) {
		dh = STRIP_H - LABEL_H - 32;
		dw = (int)round(dh * (double)W / H);
	}
	int total = n * dw + (n - 1) * DESK_GAP;
	int x = (W - total) / 2;
	int y = H - STRIP_H + (STRIP_H - dh - LABEL_H) / 2;
	for (int i = 0; i < n; i++) {
		struct tv_desk *d = tv.desks->items[i];
		d->preview = (struct wlr_box){ x + i * (dw + DESK_GAP), y, dw, dh };
		d->close = (struct wlr_box){ d->preview.x + dw - 26, d->preview.y + 4, 22, 22 };
	}
}

static void snapshot_desk(struct tv_desk *d) {
	if (!d->ws) {
		return;
	}
	d->tree = wlr_scene_tree_create(tv.thumbs);
	if (!d->tree) {
		return;
	}
	wlr_scene_node_set_position(&d->tree->node, d->preview.x, d->preview.y);
	double s = (double)d->preview.width / tv.output->width;
	// what reaches past the screen stays out of the desktops next to it
	struct wlr_box clip = { 0, 0, d->preview.width, d->preview.height };
	if (tv.output->tw_wallpaper) {
		tw_snapshot_tree_clipped(d->tree, &tv.output->tw_wallpaper->node, s, 0, 0, &clip);
	}
	list_t *cons = create_list();
	workspace_for_each_container(d->ws, collect_view, cons);
	for (int i = 0; i < cons->length; i++) {
		struct sway_container *con = cons->items[i];
		if (con->pending.tw_minimized) {
			continue;
		}
		double x = (con->pending.content_x - tv.output->lx) * s;
		double y = (con->pending.content_y - tv.output->ly) * s;
		if (x >= d->preview.width || y >= d->preview.height) {
			continue;
		}
		tw_snapshot_view_clipped(d->tree, con->view, s, x, y, &clip);
	}
	list_free(cons);
}

static void clear(void) {
	if (tv.thumbs) {
		wlr_scene_node_destroy(&tv.thumbs->node);
		tv.thumbs = NULL;
	}
	if (tv.windows) {
		list_free_items_and_destroy(tv.windows);
	}
	if (tv.desks) {
		list_free_items_and_destroy(tv.desks);
	}
	tv.windows = create_list();
	tv.desks = create_list();
}

static bool output_valid(void) {
	return tv.output && list_find(root->outputs, tv.output) >= 0 && tv.output->enabled;
}

/* The copies of the windows, in the desktops and as the cards, where laid out. */
static void snapshot_all(void) {
	if (!tv.thumbs) {
		return;
	}
	for (int i = 0; i < tv.desks->length; i++) {
		snapshot_desk(tv.desks->items[i]);
	}
	for (int i = 0; i < tv.windows->length; i++) {
		struct tv_window *w = tv.windows->items[i];
		w->tree = wlr_scene_tree_create(tv.thumbs);
		if (!w->tree) {
			continue;
		}
		wlr_scene_node_set_position(&w->tree->node, w->thumb.x, w->thumb.y);
		double cw, ch;
		content_size(w->con, &cw, &ch);
		tw_snapshot_view(w->tree, w->con->view, w->thumb.width / cw,
			w->thumb.width / cw, 0, 0);
	}
}

static uint32_t mix(uint32_t h, uint64_t v) {
	for (int i = 0; i < 8; i++, v >>= 8) {
		h = (h ^ (uint8_t)v) * 16777619u;
	}
	return h;
}

static void sign_buffer(struct wlr_scene_buffer *buffer, int sx, int sy, void *data) {
	uint32_t *h = data;
	*h = mix(*h, (uintptr_t)buffer->buffer);
	*h = mix(*h, (uint64_t)(uint32_t)sx << 32 | (uint32_t)sy);
	struct wlr_scene_surface *surface = wlr_scene_surface_try_from_buffer(buffer);
	if (surface) {
		// a client may draw anew into the buffer it had: its commits count
		*h = mix(*h, surface->surface->current.seq);
	}
}

static uint32_t mix_str(uint32_t h, const char *s) {
	for (; s && *s; s++) {
		h = (h ^ (uint8_t)*s) * 16777619u;
	}
	return (h ^ 0xff) * 16777619u;
}

/*
 * What the view shows, in two parts: the desktops of the screen and their
 * windows, with their titles, places and sizes (a change builds the view
 * again), and what their surfaces show (a change only copies them again).
 * Neither changed: the view stays as it is, chrome and copies.
 */
static void signatures(uint32_t *layout, uint32_t *content) {
	*layout = *content = 2166136261u;
	*layout = mix(*layout, (uintptr_t)output_get_active_workspace(tv.output));
	for (int i = 0; i < tv.output->workspaces->length; i++) {
		struct sway_workspace *ws = tv.output->workspaces->items[i];
		*layout = mix(*layout, (uintptr_t)ws);
		*layout = mix_str(*layout, ws->name);
		list_t *cons = create_list();
		workspace_for_each_container(ws, collect_view, cons);
		for (int j = 0; j < cons->length; j++) {
			struct sway_container *con = cons->items[j];
			*layout = mix(*layout, (uintptr_t)con);
			*layout = mix_str(*layout, con->title);
			*layout = mix(*layout, (uint64_t)(uint32_t)(int)con->pending.content_x << 32 |
				(uint32_t)(int)con->pending.content_y);
			*layout = mix(*layout, (uint64_t)(uint32_t)(int)con->pending.content_width << 32 |
				(uint32_t)(int)con->pending.content_height);
			*layout = mix(*layout, con->pending.tw_minimized);
			struct sway_view *view = con->view;
			struct wlr_scene_tree *source = view->saved_surface_tree ?
				view->saved_surface_tree : view->content_tree;
			if (source) {
				wlr_scene_node_for_each_buffer(&source->node, sign_buffer, content);
			}
		}
		list_free(cons);
	}
}

static void rebuild(void) {
	if (!tv.active) {
		return;
	}
	if (!output_valid()) {
		tw_taskview_close();
		return;
	}
	struct sway_container *selected = tv.selected >= 0 && tv.selected < tv.windows->length ?
		((struct tv_window *)tv.windows->items[tv.selected])->con : NULL;
	clear();
	tv.thumbs = wlr_scene_tree_create(tv.tree);
	if (tv.desk_close) {
		wlr_scene_node_raise_to_top(&tv.desk_close->node);
	}
	if (!tv.shown || tv.shown->node.destroying || tv.shown->output != tv.output) {
		tv.shown = output_get_active_workspace(tv.output);
	}

	for (int i = 0; i < tv.output->workspaces->length; i++) {
		struct tv_desk *d = calloc(1, sizeof(*d));
		d->ws = tv.output->workspaces->items[i];
		list_add(tv.desks, d);
	}
	struct tv_desk *add = calloc(1, sizeof(*add));
	add->is_new = true;
	list_add(tv.desks, add);
	layout_desks();

	list_t *cons = create_list();
	if (tv.shown) {
		workspace_for_each_container(tv.shown, collect_view, cons);
	}
	tv.selected = -1;
	for (int i = 0; i < cons->length; i++) {
		struct tv_window *w = calloc(1, sizeof(*w));
		w->con = cons->items[i];
		if (w->con == selected) {
			tv.selected = i;
		}
		list_add(tv.windows, w);
	}
	list_free(cons);
	layout_windows();
	snapshot_all();
	signatures(&tv.layout_sig, &tv.content_sig);
	if (tv.hover_index >= (tv.hover == TV_DESK || tv.hover == TV_DESK_CLOSE ||
			tv.hover == TV_DESK_LABEL ?
			tv.desks->length : tv.windows->length)) {
		tv.hover = TV_NONE;
	}
	render_chrome();
}

static void handle_idle(void *data) {
	tv.idle = NULL;
	rebuild();
}

static void rebuild_later(void) {
	if (tv.active && !tv.idle) {
		tv.idle = wl_event_loop_add_idle(server.wl_event_loop, handle_idle, NULL);
	}
}

/* Only the copies of the windows again, in the places they have. */
static void resnapshot(void) {
	if (tv.thumbs) {
		wlr_scene_node_destroy(&tv.thumbs->node);
		for (int i = 0; i < tv.windows->length; i++) {
			((struct tv_window *)tv.windows->items[i])->tree = NULL;
		}
		for (int i = 0; i < tv.desks->length; i++) {
			((struct tv_desk *)tv.desks->items[i])->tree = NULL;
		}
	}
	tv.thumbs = wlr_scene_tree_create(tv.tree);
	if (tv.desk_close) {
		wlr_scene_node_raise_to_top(&tv.desk_close->node);
	}
	snapshot_all();
}

static int handle_refresh(void *data) {
	// keep the thumbnails live, but never under a dragged window; only what
	// changed: a still desktop costs nothing, a playing video its copies
	if (tv.active && !tv.press.pressed && output_valid()) {
		uint32_t layout, content;
		signatures(&layout, &content);
		if (layout != tv.layout_sig) {
			rebuild();
		} else if (content != tv.content_sig) {
			resnapshot();
			tv.content_sig = content;
		}
	} else if (tv.active && !tv.press.pressed) {
		rebuild(); // closes the view for a screen that went
	}
	if (tv.active && tv.refresh) {
		wl_event_source_timer_update(tv.refresh, REFRESH_MS);
	}
	return 0;
}

/* ---------- desktops ---------- */

static void move_to_workspace(struct sway_container *con, struct sway_workspace *ws) {
	if (!con || !ws || con->pending.workspace == ws || strchr(ws->name, '"')) {
		return;
	}
	if (con->pending.workspace) {
		// the desktop the window leaves stays, even when it becomes empty
		con->pending.workspace->tw_keep = true;
	}
	char *cmd = format_str("move container to workspace \"%s\"", ws->name);
	list_t *results = execute_command(cmd, tv.active ? tv.seat : input_manager_current_seat(), con);
	while (results && results->length > 0) {
		free_cmd_results(results->items[0]);
		list_del(results, 0);
	}
	list_free(results);
	free(cmd);
}

/*
 * A desktop keeps its place by its number, so a name given to one is kept
 * beside that number as "2:Work". Everything that sorts, moves or switches
 * desktops goes on reading the number; only what is shown to the user reads
 * the part after the colon.
 */
const char *tw_desktop_label(struct sway_workspace *ws) {
	const char *colon = ws && ws->name ? strchr(ws->name, ':') : NULL;
	return colon && colon[1] ? colon + 1 : NULL;
}

bool tw_desktop_rename(struct sway_workspace *ws, const char *label) {
	if (!ws || !ws->name || !isdigit((unsigned char)ws->name[0])) {
		return false; // a workspace named by hand keeps the name it was given
	}
	int number = (int)strtol(ws->name, NULL, 10);
	char *trimmed = label ? strdup(label) : NULL;
	if (trimmed) {
		for (char *c = trimmed; *c; c++) {
			if (*c == ':' || *c == '\n') {
				*c = ' '; // a colon would look like another number
			}
		}
		while (*trimmed == ' ') {
			memmove(trimmed, trimmed + 1, strlen(trimmed));
		}
		for (size_t n = strlen(trimmed); n > 0 && trimmed[n - 1] == ' '; n--) {
			trimmed[n - 1] = '\0';
		}
	}
	char *name = trimmed && *trimmed ? format_str("%d:%s", number, trimmed) :
		format_str("%d", number);
	free(trimmed);
	if (!name) {
		return false;
	}
	free(ws->name);
	ws->name = name;
	if (ws->ext_workspace) {
		wlr_ext_workspace_handle_v1_set_name(ws->ext_workspace, ws->name);
	}
	ipc_event_workspace(NULL, ws, "rename");
	return true;
}

/* Sets *data to the number of the workspace when that is higher. */
static void highest_number(struct sway_workspace *ws, void *data) {
	int *highest = data;
	if (ws->name && isdigit((unsigned char)ws->name[0])) {
		int number = (int)strtol(ws->name, NULL, 10);
		*highest = number > *highest ? number : *highest;
	}
}

/*
 * A new desktop comes last, to the right of all there are: it gets the number
 * after the highest one in use, not the first free one, which would put it in
 * the place of a desktop closed before (the numbers sort the desktops).
 */
struct sway_workspace *tw_desktop_new(struct sway_output *output) {
	if (!output) {
		return NULL;
	}
	int highest = 0;
	root_for_each_workspace(highest_number, &highest);
	char name[16];
	snprintf(name, sizeof(name), "%d", highest + 1);
	struct sway_workspace *ws = workspace_create(output, name);
	if (ws) {
		ws->tw_keep = true;
	}
	return ws;
}

/*
 * Moves a desktop one place to the left or right. Desktops are numbered and
 * sorted by their number, so the two desktops swap numbers: the windows stay
 * where they are and the desktop lands in the other place.
 */
bool tw_desktop_move(struct sway_workspace *ws, int direction) {
	struct sway_output *output = ws ? ws->output : NULL;
	if (!output || direction == 0) {
		return false;
	}
	int index = list_find(output->workspaces, ws);
	int target = index + (direction < 0 ? -1 : 1);
	if (index < 0 || target < 0 || target >= output->workspaces->length) {
		return false;
	}
	struct sway_workspace *other = output->workspaces->items[target];
	if (!isdigit((unsigned char)ws->name[0]) || !isdigit((unsigned char)other->name[0])) {
		return false; // named workspaces keep their name and their place
	}
	// only the numbers change places: a name stays with the desktop it was
	// given to, the way it does on Windows
	int number = (int)strtol(ws->name, NULL, 10);
	int other_number = (int)strtol(other->name, NULL, 10);
	const char *label = tw_desktop_label(ws);
	const char *other_label = tw_desktop_label(other);
	char *name = label ? format_str("%d:%s", other_number, label) :
		format_str("%d", other_number);
	char *other_name = other_label ? format_str("%d:%s", number, other_label) :
		format_str("%d", number);
	free(ws->name);
	free(other->name);
	ws->name = name;
	other->name = other_name;
	wlr_ext_workspace_handle_v1_set_name(ws->ext_workspace, ws->name);
	wlr_ext_workspace_handle_v1_set_name(other->ext_workspace, other->name);
	output_sort_workspaces(output);
	ipc_event_workspace(NULL, ws, "rename");
	ipc_event_workspace(NULL, other, "rename");
	return true;
}

bool tw_desktop_close(struct sway_workspace *ws) {
	struct sway_output *output = ws ? ws->output : NULL;
	if (!output || output->workspaces->length < 2) {
		return false;
	}
	int index = list_find(output->workspaces, ws);
	struct sway_workspace *target = output->workspaces->items[index > 0 ? index - 1 : index + 1];
	if (workspace_is_visible(ws)) {
		workspace_switch(target);
	}
	list_t *cons = create_list();
	workspace_for_each_container(ws, collect_view, cons);
	for (int i = 0; i < cons->length; i++) {
		move_to_workspace(cons->items[i], target);
	}
	list_free(cons);
	ws->tw_keep = false;
	if (tv.shown == ws) {
		tv.shown = target;
	}
	if (!ws->node.destroying) {
		workspace_consider_destroy(ws);
	}
	transaction_commit_dirty();
	return true;
}

/* ---------- renaming a desktop ---------- */

/* The number a desktop is shown with: its place among the desktops. */
static int desk_number(struct sway_workspace *ws) {
	int index = ws && ws->output ? list_find(ws->output->workspaces, ws) : -1;
	return index + 1;
}

static void edit_start(struct sway_workspace *ws) {
	if (!ws || !ws->name || !isdigit((unsigned char)ws->name[0])) {
		return; // a workspace named by hand keeps the name it was given
	}
	tv.edit.ws = ws;
	desk_label(ws, desk_number(ws), tv.edit.text, sizeof(tv.edit.text));
	tv.edit.fresh = true;
}

/* Gives the desktop the name typed; an empty one or the one it has changes nothing. */
static void edit_commit(void) {
	struct sway_workspace *ws = tv.edit.ws;
	tv.edit.ws = NULL;
	if (!ws || ws->node.destroying) {
		return;
	}
	char shown[64];
	desk_label(ws, desk_number(ws), shown, sizeof(shown));
	if (strcmp(tv.edit.text, shown) == 0) {
		return;
	}
	char fallback[32];
	snprintf(fallback, sizeof(fallback), "Desktop %d", desk_number(ws));
	// "Desktop 2" typed for desktop 2 is no name of its own
	tw_desktop_rename(ws, strcmp(tv.edit.text, fallback) == 0 ? NULL : tv.edit.text);
}

static void edit_append(uint32_t ch) {
	char utf8[5] = { 0 };
	if (ch < 0x80) {
		utf8[0] = (char)ch;
	} else if (ch < 0x800) {
		utf8[0] = (char)(0xc0 | (ch >> 6));
		utf8[1] = (char)(0x80 | (ch & 0x3f));
	} else if (ch < 0x10000) {
		utf8[0] = (char)(0xe0 | (ch >> 12));
		utf8[1] = (char)(0x80 | ((ch >> 6) & 0x3f));
		utf8[2] = (char)(0x80 | (ch & 0x3f));
	} else {
		utf8[0] = (char)(0xf0 | (ch >> 18));
		utf8[1] = (char)(0x80 | ((ch >> 12) & 0x3f));
		utf8[2] = (char)(0x80 | ((ch >> 6) & 0x3f));
		utf8[3] = (char)(0x80 | (ch & 0x3f));
	}
	if (tv.edit.fresh) {
		tv.edit.text[0] = '\0';
		tv.edit.fresh = false;
	}
	if (strlen(tv.edit.text) + strlen(utf8) < 48) {
		strcat(tv.edit.text, utf8);
	}
}

static void edit_backspace(void) {
	if (tv.edit.fresh) {
		tv.edit.text[0] = '\0';
		tv.edit.fresh = false;
		return;
	}
	size_t n = strlen(tv.edit.text);
	while (n > 0 && ((unsigned char)tv.edit.text[n - 1] & 0xc0) == 0x80) {
		n--; // the continuation bytes of the last character
	}
	if (n > 0) {
		n--;
	}
	tv.edit.text[n] = '\0';
}

/* Typing into the name of a desktop; true when the key was taken. */
static bool edit_key(xkb_keysym_t sym, uint32_t modifiers) {
	switch (sym) {
	case XKB_KEY_Escape:
		tv.edit.ws = NULL;
		break;
	case XKB_KEY_Return:
	case XKB_KEY_KP_Enter:
		edit_commit();
		rebuild();
		return true;
	case XKB_KEY_BackSpace:
		edit_backspace();
		break;
	default: {
		uint32_t ch = xkb_keysym_to_utf32(sym);
		if (ch < 0x20 || ch == 0x7f || (modifiers & (WLR_MODIFIER_CTRL | WLR_MODIFIER_LOGO))) {
			return true; // nothing to type, and nothing for the view either
		}
		edit_append(ch);
		break;
	}
	}
	render_chrome();
	return true;
}

/* ---------- dragging a desktop ---------- */

/* The desktop a dragged one would land before; the "New desktop" slot for the end. */
static int drop_slot(double x) {
	for (int i = 0; i < tv.desks->length; i++) {
		struct tv_desk *d = tv.desks->items[i];
		if (d->is_new || (d->ws && x < d->preview.x + d->preview.width / 2.0)) {
			return i;
		}
	}
	return tv.desks->length - 1;
}

/* Moves the dragged desktop to its slot, one place at a time. */
static void drop_desk(int from, int slot) {
	struct tv_desk *d = from >= 0 && from < tv.desks->length ? tv.desks->items[from] : NULL;
	int to = slot > from ? slot - 1 : slot;
	if (!d || !d->ws || to == from) {
		return;
	}
	struct sway_workspace *ws = d->ws;
	int steps = to - from;
	for (int i = 0; i < abs(steps); i++) {
		if (!tw_desktop_move(ws, steps)) {
			break; // a workspace named by hand keeps its place
		}
	}
}

/* ---------- open and close ---------- */

void tw_taskview_open(struct sway_seat *seat) {
	if (tv.active) {
		return;
	}
	tw_alttab_cancel();
	tw_panel_command("close"); // the start menu and other taskbar popups
	struct sway_workspace *ws = seat_get_focused_workspace(seat);
	if (!ws || !ws->output) {
		return;
	}
	memset(&tv, 0, sizeof(tv));
	tv.active = true;
	tv.seat = seat;
	tv.output = ws->output;
	tv.shown = ws;
	tv.selected = -1;
	tv.tree = wlr_scene_tree_create(root->layers.seat);
	if (!tv.tree) {
		tv.active = false;
		return;
	}
	wlr_scene_node_set_position(&tv.tree->node, tv.output->lx, tv.output->ly);
	tv.chrome = wlr_scene_tree_create(tv.tree);
	tv.desk_close = wlr_scene_buffer_create(tv.tree, NULL);
	if (tv.desk_close) {
		wlr_scene_node_set_enabled(&tv.desk_close->node, false);
	}
	rebuild();
	struct sway_container *focus = seat_get_focused_container(seat);
	for (int i = 0; tv.windows && i < tv.windows->length; i++) {
		if (((struct tv_window *)tv.windows->items[i])->con == focus) {
			tv.selected = i;
		}
	}
	render_chrome();
	wlr_seat_pointer_notify_clear_focus(seat->wlr_seat);
	cursor_set_image(seat->cursor, "default", NULL);
	tv.refresh = wl_event_loop_add_timer(server.wl_event_loop, handle_refresh, NULL);
	if (tv.refresh) {
		wl_event_source_timer_update(tv.refresh, REFRESH_MS);
	}
}

void tw_taskview_close(void) {
	if (!tv.active) {
		return;
	}
	edit_commit(); // leaving the view keeps a name being typed, as leaving a field does
	tv.active = false;
	if (tv.refresh) {
		wl_event_source_remove(tv.refresh);
	}
	if (tv.idle) {
		wl_event_source_remove(tv.idle);
	}
	free(tv.tiles); // their nodes go with the tree
	tv.tiles = NULL;
	if (tv.canvas) {
		cairo_surface_destroy(tv.canvas); // what is still shown holds it
	}
	if (tv.tree) {
		wlr_scene_node_destroy(&tv.tree->node);
	}
	if (tv.windows) {
		list_free_items_and_destroy(tv.windows);
	}
	if (tv.desks) {
		list_free_items_and_destroy(tv.desks);
	}
	struct sway_seat *seat = tv.seat;
	memset(&tv, 0, sizeof(tv));
	if (seat) {
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		seatop_rebase(seat, now.tv_sec * 1000 + now.tv_nsec / 1000000);
	}
}

void tw_taskview_toggle(struct sway_seat *seat) {
	if (tv.active) {
		tw_taskview_close();
	} else {
		tw_taskview_open(seat);
	}
}

static void activate(struct sway_container *con) {
	struct sway_seat *seat = tv.seat;
	tw_taskview_close();
	if (!con || con->node.destroying) {
		return;
	}
	struct sway_workspace *ws = con->pending.workspace;
	if (ws && !workspace_is_visible(ws)) {
		workspace_switch(ws);
	}
	if (con->pending.tw_minimized) {
		tw_minimize(con, false);
	}
	seat_set_focus_container(seat, con);
	container_raise_floating(con);
	transaction_commit_dirty();
}

/* ---------- input ---------- */

static bool in_box(const struct wlr_box *b, double x, double y) {
	return x >= b->x && y >= b->y && x < b->x + b->width && y < b->y + b->height;
}

static void hit_test(double x, double y, enum tv_target *target, int *index) {
	*target = TV_NONE;
	*index = -1;
	for (int i = 0; i < tv.desks->length; i++) {
		struct tv_desk *d = tv.desks->items[i];
		if (!d->ws && !d->is_new) {
			continue;
		}
		struct wlr_box area = d->preview;
		area.height += LABEL_H;
		struct wlr_box label = label_box(d);
		if (!d->is_new && in_box(&label, x, y)) {
			*index = i;
			*target = TV_DESK_LABEL;
			return;
		}
		if (in_box(&area, x, y)) {
			*index = i;
			*target = !d->is_new && tv.desks->length > 2 && in_box(&d->close, x, y) ?
				TV_DESK_CLOSE : TV_DESK;
			return;
		}
	}
	for (int i = 0; i < tv.windows->length; i++) {
		struct tv_window *w = tv.windows->items[i];
		if (in_box(&w->card, x, y)) {
			*index = i;
			*target = in_box(&w->close, x, y) ? TV_WINDOW_CLOSE : TV_WINDOW;
			return;
		}
	}
}

static void local_cursor(struct sway_seat *seat, double *x, double *y) {
	*x = seat->cursor->cursor->x - tv.output->lx;
	*y = seat->cursor->cursor->y - tv.output->ly;
}

void tw_taskview_motion(struct sway_seat *seat) {
	if (!tv.active || !output_valid()) {
		return;
	}
	double x, y;
	local_cursor(seat, &x, &y);
	if (tv.press.pressed && tv.press.target == TV_WINDOW && !tv.press.dragging &&
			hypot(x - tv.press.x, y - tv.press.y) > DRAG_THRESHOLD &&
			tv.press.index < tv.windows->length) {
		struct tv_window *w = tv.windows->items[tv.press.index];
		tv.press.dragging = true;
		tv.press.dx = tv.press.x - w->thumb.x;
		tv.press.dy = tv.press.y - w->thumb.y;
		if (w->tree) {
			wlr_scene_node_raise_to_top(&w->tree->node);
		}
	}
	if (tv.press.pressed && tv.press.target == TV_DESK && !tv.press.dragging &&
			hypot(x - tv.press.x, y - tv.press.y) > DRAG_THRESHOLD &&
			tv.press.index < tv.desks->length) {
		struct tv_desk *d = tv.desks->items[tv.press.index];
		if (d->ws && !d->is_new && isdigit((unsigned char)d->ws->name[0])) {
			tv.press.dragging = true;
			tv.press.dx = tv.press.x - d->preview.x;
			tv.press.dy = tv.press.y - d->preview.y;
			if (d->tree) {
				wlr_scene_node_raise_to_top(&d->tree->node);
			}
		}
	}
	if (tv.press.dragging && tv.press.target == TV_DESK) {
		// the desktop follows the pointer along the strip
		struct tv_desk *d = tv.desks->items[tv.press.index];
		if (d->tree) {
			wlr_scene_node_set_position(&d->tree->node, round(x - tv.press.dx),
				d->preview.y);
		}
		int slot = drop_slot(x);
		if (slot != tv.press.drop_slot) {
			tv.press.drop_slot = slot;
			render_chrome();
		}
		return;
	}
	enum tv_target target;
	int index;
	hit_test(x, y, &target, &index);
	if (tv.press.dragging) {
		struct tv_window *w = tv.windows->items[tv.press.index];
		if (w->tree) {
			wlr_scene_node_set_position(&w->tree->node, round(x - tv.press.dx),
				round(y - tv.press.dy));
		}
		if (target != TV_DESK && target != TV_DESK_CLOSE && target != TV_DESK_LABEL) {
			target = TV_NONE;
			index = -1;
		} else {
			target = TV_DESK;
		}
	}
	if (target == tv.hover && index == tv.hover_index) {
		return;
	}
	enum tv_target before = tv.hover;
	int before_index = tv.hover_index;
	tv.hover = target;
	tv.hover_index = index;
	if (tv.press.dragging) {
		render_chrome(); // the drop slot and the dragged one's place go along
	} else {
		render_hover_change(before, before_index);
	}
}

static void drop(struct tv_window *w, int desk_index) {
	struct sway_container *con = w->con;
	struct tv_desk *d = desk_index >= 0 && desk_index < tv.desks->length ?
		tv.desks->items[desk_index] : NULL;
	struct sway_workspace *target = NULL;
	if (d && d->is_new) {
		target = tw_desktop_new(tv.output);
	} else if (d) {
		target = d->ws;
	}
	if (target) {
		move_to_workspace(con, target);
		transaction_commit_dirty();
	}
}

void tw_taskview_button(struct sway_seat *seat, uint32_t button, bool pressed) {
	if (!tv.active || !output_valid()) {
		return;
	}
	double x, y;
	local_cursor(seat, &x, &y);
	enum tv_target target;
	int index;
	hit_test(x, y, &target, &index);
	if (pressed) {
		if (tv.edit.ws && !(target == TV_DESK_LABEL && index >= 0 &&
				((struct tv_desk *)tv.desks->items[index])->ws == tv.edit.ws)) {
			edit_commit(); // a click elsewhere keeps the name typed
			rebuild();
			hit_test(x, y, &target, &index);
		}
		if (button == BTN_LEFT || button == BTN_MIDDLE) {
			tv.press.pressed = true;
			tv.press.target = button == BTN_MIDDLE && target == TV_WINDOW ?
				TV_WINDOW_CLOSE : target;
			tv.press.index = index;
			tv.press.x = x;
			tv.press.y = y;
			tv.press.dragging = false;
			tv.press.drop_slot = -1;
		}
		return;
	}
	if (!tv.press.pressed) {
		return;
	}
	tv.press.pressed = false;
	if (tv.press.dragging && tv.press.target == TV_DESK) {
		tv.press.dragging = false;
		drop_desk(tv.press.index, drop_slot(x));
		tv.press.drop_slot = -1;
		rebuild();
		return;
	}
	if (tv.press.dragging) {
		tv.press.dragging = false;
		if (tv.press.index < tv.windows->length && (target == TV_DESK || target == TV_DESK_CLOSE ||
				target == TV_DESK_LABEL)) {
			drop(tv.windows->items[tv.press.index], index);
		}
		rebuild();
		return;
	}
	if (target != tv.press.target || index != tv.press.index) {
		if (tv.press.target == TV_WINDOW_CLOSE && target == TV_WINDOW && index == tv.press.index &&
				button == BTN_MIDDLE) {
			target = TV_WINDOW_CLOSE; // middle click closes
		} else {
			return;
		}
	}
	switch (target) {
	case TV_NONE:
		tw_taskview_close();
		break;
	case TV_WINDOW:
		activate(((struct tv_window *)tv.windows->items[index])->con);
		break;
	case TV_WINDOW_CLOSE:
		view_close(((struct tv_window *)tv.windows->items[index])->con->view);
		break;
	case TV_DESK: {
		struct tv_desk *d = tv.desks->items[index];
		if (d->is_new) {
			struct sway_workspace *ws = tw_desktop_new(tv.output);
			if (ws) {
				tv.shown = ws;
			}
			rebuild();
		} else if (d->ws && d->ws == tv.shown) {
			struct sway_workspace *ws = d->ws;
			tw_taskview_close();
			workspace_switch(ws);
			transaction_commit_dirty();
		} else if (d->ws) {
			// go to the desktop and show its windows; the view stays open and
			// the desktop left stays, even when it is empty
			struct sway_workspace *left = seat_get_focused_workspace(tv.seat);
			if (left) {
				left->tw_keep = true;
			}
			workspace_switch(d->ws);
			transaction_commit_dirty();
			tv.shown = d->ws;
			tv.selected = -1;
			rebuild();
		}
		break;
	}
	case TV_DESK_CLOSE: {
		struct tv_desk *d = tv.desks->items[index];
		if (d->ws) {
			tw_desktop_close(d->ws);
			rebuild();
		}
		break;
	}
	case TV_DESK_LABEL: {
		struct tv_desk *d = tv.desks->items[index];
		if (tv.edit.ws && tv.edit.ws == d->ws) {
			tv.edit.fresh = false; // a second click puts the caret at the end
		} else {
			edit_start(d->ws);
		}
		render_chrome();
		break;
	}
	}
}

bool tw_taskview_handle_key(xkb_keysym_t sym, bool pressed, uint32_t modifiers) {
	if (!tv.active) {
		return false;
	}
	if (!pressed) {
		return false;
	}
	if (tv.edit.ws) {
		return edit_key(sym, modifiers);
	}
	int n = tv.windows->length;
	switch (sym) {
	case XKB_KEY_Escape:
		tw_taskview_close();
		break;
	case XKB_KEY_Tab:
	case XKB_KEY_ISO_Left_Tab:
		if (modifiers & WLR_MODIFIER_LOGO) {
			tw_taskview_close();
		} else if (n > 0) {
			tv.selected = (tv.selected + ((modifiers & WLR_MODIFIER_SHIFT) ? n - 1 : 1)) % n;
			render_chrome();
		}
		break;
	case XKB_KEY_Left:
	case XKB_KEY_Right:
	case XKB_KEY_Up:
	case XKB_KEY_Down:
		if (n > 0) {
			int step = sym == XKB_KEY_Left ? -1 : sym == XKB_KEY_Right ? 1 :
				sym == XKB_KEY_Up ? -tv.columns : tv.columns;
			int next = tv.selected < 0 ? 0 : tv.selected + step;
			if (next >= 0 && next < n) {
				tv.selected = next;
			}
			render_chrome();
		}
		break;
	case XKB_KEY_Return:
	case XKB_KEY_KP_Enter:
	case XKB_KEY_space:
		if (tv.selected >= 0 && tv.selected < n) {
			activate(((struct tv_window *)tv.windows->items[tv.selected])->con);
		} else {
			tw_taskview_close();
		}
		break;
	case XKB_KEY_Delete:
		if (tv.selected >= 0 && tv.selected < n) {
			view_close(((struct tv_window *)tv.windows->items[tv.selected])->con->view);
		}
		break;
	default:
		break;
	}
	// keys never reach the windows behind the task view
	return true;
}

void tw_taskview_container_destroyed(struct sway_container *con) {
	if (!tv.active || !tv.windows) {
		return;
	}
	for (int i = 0; i < tv.windows->length; i++) {
		struct tv_window *w = tv.windows->items[i];
		if (w->con != con) {
			continue;
		}
		if (w->tree) {
			wlr_scene_node_destroy(&w->tree->node);
		}
		free(w);
		list_del(tv.windows, i);
		if (tv.press.pressed && tv.press.index >= i) {
			tv.press.pressed = false;
			tv.press.dragging = false;
		}
		tv.selected = tv.selected >= tv.windows->length ? tv.windows->length - 1 : tv.selected;
		tv.hover = TV_NONE;
		break;
	}
	rebuild_later();
}

void tw_taskview_workspace_destroyed(struct sway_workspace *ws) {
	if (!tv.active || !tv.desks) {
		return;
	}
	for (int i = 0; i < tv.desks->length; i++) {
		struct tv_desk *d = tv.desks->items[i];
		if (d->ws == ws) {
			d->ws = NULL;
		}
	}
	if (tv.shown == ws) {
		tv.shown = NULL;
	}
	if (tv.edit.ws == ws) {
		tv.edit.ws = NULL;
	}
	rebuild_later();
}
