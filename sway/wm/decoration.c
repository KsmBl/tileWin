#include <linux/input-event-codes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/types/wlr_output_layout.h>
#include "sway/desktop/transaction.h"
#include "sway/ipc-server.h"
#include "sway/server.h"
#include "sway/tree/root.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/output.h"
#include "sway/tilewin.h"
#include "sway/tree/container.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "log.h"


// Decoration button currently held down, and the container whose buttons
// are hovered. Pointers are only compared after destruction checks.
static struct {
	struct sway_container *con;
	enum tw_hit hit;
} press;

static struct sway_container *hover_con = NULL;

/*
 * Snap Layouts, as on Windows 11: resting on the maximize button of a window
 * for a moment has the taskbar show the layouts it can be snapped into
 * (tilewin event "snap_layouts"), and leaving the button lets it close them
 * again ("snap_layouts_leave"), unless the pointer went over to them.
 */
#define SNAP_LAYOUTS_MS 500
static struct sway_container *layouts_con = NULL;
static bool layouts_shown = false;
static struct wl_event_source *layouts_timer = NULL;

static void layouts_event(const char *change, struct sway_container *con) {
	json_object *data = json_object_new_object();
	json_object_object_add(data, "con_id", json_object_new_int64((int64_t)con->node.id));
	if (strcmp(change, "snap_layouts") == 0) {
		struct tw_buttons b;
		tw_style_buttons(tw_theme, con->current.width, con->current.tw_maximized, &b);
		double lx = con->current.x + b.maximize.x;
		double ly = con->current.y + b.maximize.y + b.maximize.height;
		struct wlr_output *wo = wlr_output_layout_output_at(root->output_layout,
			lx + b.maximize.width / 2.0, ly - 1);
		struct wlr_box ob = { 0 };
		if (wo) {
			wlr_output_layout_get_box(root->output_layout, wo, &ob);
			json_object_object_add(data, "output", json_object_new_string(wo->name));
		}
		json_object_object_add(data, "x", json_object_new_int((int)(lx - ob.x)));
		json_object_object_add(data, "y", json_object_new_int((int)(ly - ob.y)));
		json_object_object_add(data, "width", json_object_new_int(b.maximize.width));
	}
	ipc_event_tilewin(change, data);
}

static int layouts_timeout(void *data) {
	if (layouts_con && hover_con == layouts_con) {
		layouts_shown = true;
		layouts_event("snap_layouts", layouts_con);
	}
	return 0;
}

static void layouts_hover(struct sway_container *con) {
	if (con == layouts_con) {
		return;
	}
	if (layouts_con && layouts_shown) {
		layouts_event("snap_layouts_leave", layouts_con);
	}
	layouts_con = con;
	layouts_shown = false;
	if (!layouts_timer) {
		layouts_timer = wl_event_loop_add_timer(server.wl_event_loop, layouts_timeout, NULL);
	}
	if (layouts_timer) {
		wl_event_source_timer_update(layouts_timer, con ? SNAP_LAYOUTS_MS : 0);
	}
}

/* A button of the window was pressed: the layouts go away at once, as on Windows. */
static void layouts_cancel(void) {
	if (layouts_con && layouts_shown) {
		layouts_event("snap_layouts_close", layouts_con);
	}
	layouts_con = NULL;
	layouts_shown = false;
	if (layouts_timer) {
		wl_event_source_timer_update(layouts_timer, 0);
	}
}

static struct {
	struct sway_container *con;
	enum tw_hit hit;
	enum wlr_edges edges;
	uint32_t time;
} last_click;

void tw_container_update_deco_state(struct sway_container *con) {
	con->pending.tw_deco = tw_mode == TW_MODE_WINDOW && con->view &&
		container_is_floating(con) &&
		con->pending.border != B_CSD && con->pending.border != B_NONE &&
		con->pending.fullscreen_mode == FULLSCREEN_NONE && !tw_appopup_owns(con);
}

/*
 * A message box or another dialog of a fixed size over the window it belongs
 * to (tileWin's dialogs, the about boxes of apps): its frame has a close button
 * only, as on Windows, and nothing to maximize or minimize.
 */
static bool deco_is_dialog(struct sway_container *con) {
	struct sway_view *view = con ? con->view : NULL;
	if (!view || view->type != SWAY_VIEW_XDG_SHELL || !view->wlr_xdg_toplevel) {
		return false;
	}
	// tileWin's own message box, also when its app gave it no window to belong to
	const char *app_id = view_get_app_id(view);
	if (app_id && strcmp(app_id, "org.tilewin.Dialog") == 0) {
		return true;
	}
	if (!view->wlr_xdg_toplevel->parent) {
		return false;
	}
	const struct wlr_xdg_toplevel_state *s = &view->wlr_xdg_toplevel->current;
	return s->min_width > 0 && s->min_width == s->max_width &&
		s->min_height > 0 && s->min_height == s->max_height;
}

struct tw_insets tw_deco_insets(bool maximized) {
	struct tw_insets insets;
	tw_style_insets(tw_theme, maximized, &insets, NULL);
	return insets;
}

static float container_scale(struct sway_container *con) {
	struct sway_workspace *ws = con->current.workspace ?
		con->current.workspace : con->pending.workspace;
	if (ws && ws->output && ws->output->wlr_output) {
		return ws->output->wlr_output->scale;
	}
	return 1.0f;
}

static void render_strip(struct sway_container *con, enum tw_deco_strip index,
		const struct wlr_box *box, const struct tw_frame *frame, float scale) {
	struct wlr_scene_buffer *node = con->tw.strips[index];
	if (!node) {
		node = wlr_scene_buffer_create(con->tw.deco_tree, NULL);
		if (!node) {
			return;
		}
		con->tw.strips[index] = node;
	}
	if (box->width <= 0 || box->height <= 0) {
		wlr_scene_node_set_enabled(&node->node, false);
		return;
	}
	int pw = (int)ceil(box->width * scale);
	int ph = (int)ceil(box->height * scale);
	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
	if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(surface);
		return;
	}
	cairo_t *cr = cairo_create(surface);
	cairo_scale(cr, (double)pw / box->width, (double)ph / box->height);
	cairo_translate(cr, -box->x, -box->y);
	cairo_rectangle(cr, box->x, box->y, box->width, box->height);
	cairo_clip(cr);
	tw_style_draw_frame(cr, tw_theme, frame);
	cairo_destroy(cr);

	tw_scene_buffer_set_surface(node, surface, box->width, box->height);
	wlr_scene_node_set_position(&node->node, box->x, box->y);
	wlr_scene_node_set_enabled(&node->node, true);
}

static void release_strips(struct sway_container *con) {
	for (int i = 0; i < TW_STRIP_COUNT; i++) {
		if (con->tw.strips[i]) {
			tw_scene_buffer_show(con->tw.strips[i], NULL);
		}
	}
	con->tw.frame_cache.valid = false;
	con->tw.top_cache.valid = false;
}

void tw_deco_arrange(struct sway_container *con, int width, int height) {
	struct tw_container *tw = &con->tw;
	if (!tw->deco_tree || !con->view) {
		return;
	}
	wlr_scene_node_set_enabled(&tw->deco_tree->node, true);

	bool maximized = con->current.tw_maximized;
	bool focused = con->current.focused;
	bool dialog = deco_is_dialog(con);
	float scale = container_scale(con);
	const char *title = con->title ? con->title : "";
	cairo_surface_t *icon = tw_icon_for_view(con->view, (int)ceil(16 * scale));

	bool frame_ok = tw->frame_cache.valid &&
		tw->frame_cache.width == width && tw->frame_cache.height == height &&
		tw->frame_cache.focused == focused && tw->frame_cache.maximized == maximized &&
		tw->frame_cache.dialog == dialog && tw->frame_cache.scale == scale &&
		tw->frame_cache.theme_generation == tw_theme_generation;
	bool top_ok = frame_ok && tw->top_cache.valid &&
		tw->top_cache.hover == tw->hover && tw->top_cache.pressed == tw->pressed &&
		tw->top_cache.icon == icon && tw->top_cache.title &&
		strcmp(tw->top_cache.title, title) == 0;
	if (top_ok) {
		return;
	}

	struct tw_insets in;
	int grab;
	tw_style_insets(tw_theme, maximized, &in, &grab);
	struct tw_frame frame = {
		.width = width,
		.height = height,
		.focused = focused,
		.maximized = maximized,
		.title = title,
		.icon = icon,
		.hover = tw->hover,
		.pressed = tw->pressed,
		.dialog = dialog,
	};

	struct wlr_box top = { -grab, -grab, width + 2 * grab, in.top + grab };
	render_strip(con, TW_STRIP_TOP, &top, &frame, scale);
	if (!frame_ok) {
		// only wider or narrower: the left and the right strip look the same at
		// any width (tests/test_frame_strips.c), so they are not drawn again and
		// the right one only moves. (The top and the bottom change with the
		// height in some themes: they are drawn again for any new size.)
		bool sides_ok = tw->frame_cache.valid && tw->frame_cache.height == height &&
			tw->frame_cache.focused == focused && tw->frame_cache.maximized == maximized &&
			tw->frame_cache.dialog == dialog && tw->frame_cache.scale == scale &&
			tw->frame_cache.theme_generation == tw_theme_generation &&
			tw->strips[TW_STRIP_LEFT] && tw->strips[TW_STRIP_RIGHT];
		int mid_h = height - in.top - in.bottom;
		struct wlr_box bottom = { -grab, height - in.bottom, width + 2 * grab, in.bottom + grab };
		struct wlr_box left = { -grab, in.top, in.left + grab, mid_h };
		struct wlr_box right = { width - in.right, in.top, in.right + grab, mid_h };
		render_strip(con, TW_STRIP_BOTTOM, &bottom, &frame, scale);
		if (sides_ok) {
			wlr_scene_node_set_position(&tw->strips[TW_STRIP_RIGHT]->node, right.x, right.y);
		} else {
			render_strip(con, TW_STRIP_LEFT, &left, &frame, scale);
			render_strip(con, TW_STRIP_RIGHT, &right, &frame, scale);
		}
	}

	tw->frame_cache.valid = true;
	tw->frame_cache.width = width;
	tw->frame_cache.height = height;
	tw->frame_cache.focused = focused;
	tw->frame_cache.maximized = maximized;
	tw->frame_cache.dialog = dialog;
	tw->frame_cache.scale = scale;
	tw->frame_cache.theme_generation = tw_theme_generation;
	tw->top_cache.valid = true;
	free(tw->top_cache.title);
	tw->top_cache.title = strdup(title);
	tw->top_cache.hover = tw->hover;
	tw->top_cache.pressed = tw->pressed;
	tw->top_cache.icon = icon;
}

void tw_deco_disable(struct sway_container *con) {
	if (!con->tw.deco_tree || !con->tw.deco_tree->node.enabled) {
		return;
	}
	wlr_scene_node_set_enabled(&con->tw.deco_tree->node, false);
	release_strips(con);
}

void tw_container_destroy(struct sway_container *con) {
	tw_forget_home(con);
	free(con->tw.top_cache.title);
	con->tw.top_cache.title = NULL;
	if (press.con == con) {
		press.con = NULL;
	}
	if (hover_con == con) {
		hover_con = NULL;
	}
	if (layouts_con == con) {
		layouts_hover(NULL);
	}
	if (last_click.con == con) {
		last_click.con = NULL;
	}
	tw_alttab_container_destroyed(con);
	tw_taskview_container_destroyed(con);
	tw_animate_container_destroyed(con);
	tw_peek_container_destroyed(con);
	tw_appopup_container_destroyed(con);
}

static void refresh_top(struct sway_container *con) {
	if (con->node.destroying || !con->current.tw_deco) {
		return;
	}
	tw_deco_arrange(con, con->current.width, con->current.height);
}

static bool box_contains(const struct wlr_box *box, double x, double y) {
	return x >= box->x && y >= box->y &&
		x < box->x + box->width && y < box->y + box->height;
}

#define SHARED_EDGE_ZONE 6 // on each side of the line between snapped windows

/*
 * A window against the top of its screen (maximized, or snapped to a half or
 * a quarter there) has its buttons reach up to the edge, and against the right
 * edge too the last one reaches into the corner: the pointer pushed against the
 * edge, where it stops by itself, is on them, as on Windows.
 */
static void reach_screen_edges(struct sway_container *con, struct tw_buttons *b, int W,
		int grab) {
	struct sway_output *output = con->pending.workspace ? con->pending.workspace->output : NULL;
	if (!output) {
		return;
	}
	// a maximized frame may hang over the edges by its border
	bool top = con->current.y <= output->ly + 0.5;
	double screen_right = output->lx + output->width - con->current.x; // in the frame
	bool right = con->current.x + W >= output->lx + output->width - 0.5;
	if (!top) {
		return;
	}
	double screen_top = output->ly - con->current.y; // in the frame, 0 or above it
	struct wlr_box *boxes[] = { &b->close, &b->maximize, &b->minimize };
	int rightmost = 0;
	for (size_t i = 0; i < 3; i++) {
		if (boxes[i]->width > 0 && boxes[i]->x + boxes[i]->width > rightmost) {
			rightmost = boxes[i]->x + boxes[i]->width;
		}
	}
	int reach = grab > 0 ? grab : 1; // the pointer can sit just outside the frame
	for (size_t i = 0; i < 3; i++) {
		struct wlr_box *box = boxes[i];
		if (box->width <= 0 || box->height <= 0) {
			continue;
		}
		int top_y = (int)floor(screen_top) - reach;
		if (top_y < box->y) {
			box->height += box->y - top_y;
			box->y = top_y;
		}
		if (right && box->x + box->width == rightmost) {
			int right_x = (int)ceil(screen_right) + reach;
			if (right_x > box->x + box->width) {
				box->width = right_x - box->x;
			}
		}
	}
}

enum tw_hit tw_deco_hit_test(struct sway_container *con, double lx, double ly,
		enum wlr_edges *edges) {
	*edges = WLR_EDGE_NONE;
	if (!con || !con->view || !con->current.tw_deco) {
		return TW_HIT_NONE;
	}
	bool maximized = con->current.tw_maximized;
	struct tw_insets in;
	int grab;
	tw_style_insets(tw_theme, maximized, &in, &grab);
	double x = lx - con->current.x;
	double y = ly - con->current.y;
	int W = con->current.width, H = con->current.height;
	if (x < -grab || y < -grab || x >= W + grab || y >= H + grab) {
		return TW_HIT_NONE;
	}

	struct tw_buttons b;
	tw_style_buttons(tw_theme, W, maximized, &b);
	reach_screen_edges(con, &b, W, grab);
	if (box_contains(&b.close, x, y)) {
		return TW_HIT_CLOSE;
	}
	bool dialog = deco_is_dialog(con); // a close button only
	if (!dialog && box_contains(&b.maximize, x, y)) {
		return TW_HIT_MAXIMIZE;
	}
	if (!dialog && box_contains(&b.minimize, x, y)) {
		return TW_HIT_MINIMIZE;
	}

	if (!maximized) {
		const int corner = 16;
		// each side resizes as wide as its own frame, at least a few pixels: the
		// Starship Console has a thick bar down the left and no line on the right,
		// and the right edge must not take the window's own scrollbar
		int side = in.left > 0 ? in.left : 1;
		int right_side = in.right > 4 ? in.right : 4;
		// the band along the top as thin as the thinner side: a thick bar down the
		// left would otherwise leave only a sliver of the title bar to move it by
		int thin = in.right < side ? in.right : side;
		int top_zone = thin < 4 ? 4 : thin > 8 ? 8 : thin;
		if (top_zone > in.top) {
			top_zone = in.top;
		}
		int bottom_zone = in.bottom > 0 ? in.bottom : 1;
		// the sides snapped windows share are easy to grab, as on Windows:
		// dragging them resizes the windows on both sides
		enum wlr_edges inner = tw_snap_inner_edges(con->tw.snap);
		int left_zone = inner & WLR_EDGE_LEFT ? SHARED_EDGE_ZONE : side;
		int right_zone = inner & WLR_EDGE_RIGHT ? SHARED_EDGE_ZONE : right_side;
		if (inner & WLR_EDGE_TOP) {
			top_zone = SHARED_EDGE_ZONE;
		}
		if (inner & WLR_EDGE_BOTTOM) {
			bottom_zone = SHARED_EDGE_ZONE;
		}
		enum wlr_edges e = WLR_EDGE_NONE;
		if (x < left_zone) {
			e |= WLR_EDGE_LEFT;
		} else if (x >= W - right_zone) {
			e |= WLR_EDGE_RIGHT;
		}
		if (y < top_zone) {
			e |= WLR_EDGE_TOP;
		} else if (y >= H - bottom_zone) {
			e |= WLR_EDGE_BOTTOM;
		}
		if ((e & (WLR_EDGE_LEFT | WLR_EDGE_RIGHT)) && !(e & (WLR_EDGE_TOP | WLR_EDGE_BOTTOM))) {
			if (y < corner) {
				e |= WLR_EDGE_TOP;
			} else if (y >= H - corner) {
				e |= WLR_EDGE_BOTTOM;
			}
		}
		if ((e & (WLR_EDGE_TOP | WLR_EDGE_BOTTOM)) && !(e & (WLR_EDGE_LEFT | WLR_EDGE_RIGHT))) {
			if (x < corner) {
				e |= WLR_EDGE_LEFT;
			} else if (x >= W - corner) {
				e |= WLR_EDGE_RIGHT;
			}
		}
		if (e != WLR_EDGE_NONE) {
			*edges = e;
			return TW_HIT_EDGE;
		}
	}

	if (y < in.top) {
		if (x >= in.left && x < in.left + 26) {
			return TW_HIT_ICON;
		}
		return TW_HIT_TITLE;
	}
	return TW_HIT_CLIENT;
}

static void set_pressed(struct sway_container *con, enum tw_hit hit) {
	if (press.con && press.con != con && !press.con->node.destroying) {
		press.con->tw.pressed = TW_HIT_NONE;
		refresh_top(press.con);
	}
	press.con = con;
	press.hit = hit;
	if (con) {
		con->tw.pressed = hit;
		refresh_top(con);
	}
}

static void send_window_menu(struct sway_seat *seat, struct sway_container *con) {
	json_object *data = json_object_new_object();
	json_object_object_add(data, "con_id", json_object_new_int64(con->node.id));
	double lx = seat->cursor->cursor->x, ly = seat->cursor->cursor->y;
	struct sway_output *output = con->pending.workspace ?
		con->pending.workspace->output : NULL;
	if (output) {
		json_object_object_add(data, "output",
			json_object_new_string(output->wlr_output->name));
		lx -= output->lx;
		ly -= output->ly;
	}
	json_object_object_add(data, "x", json_object_new_int((int)lx));
	json_object_object_add(data, "y", json_object_new_int((int)ly));
	json_object_object_add(data, "maximized",
		json_object_new_boolean(con->pending.tw_maximized));
	ipc_event_tilewin("window_menu", data);
}

bool tw_handle_button(struct sway_seat *seat, uint32_t time_msec,
		struct sway_container *cont, struct wlr_surface *surface,
		uint32_t button, bool pressed) {
	if (!pressed) {
		if (!press.con) {
			return false;
		}
		struct sway_container *target = press.con;
		enum tw_hit hit = press.hit;
		bool same = cont == target && !surface;
		if (same) {
			enum wlr_edges edges;
			same = tw_deco_hit_test(target, seat->cursor->cursor->x,
				seat->cursor->cursor->y, &edges) == hit;
		}
		set_pressed(NULL, TW_HIT_NONE);
		target->tw.pressed = TW_HIT_NONE;
		refresh_top(target);
		if (same && !target->node.destroying) {
			switch (hit) {
			case TW_HIT_MINIMIZE:
				tw_minimize(target, true);
				break;
			case TW_HIT_MAXIMIZE:
				tw_maximize(target, !target->pending.tw_maximized);
				break;
			case TW_HIT_CLOSE:
				view_close(target->view);
				break;
			default:
				break;
			}
			transaction_commit_dirty();
		}
		return true;
	}

	if (!cont || !cont->view || !cont->current.tw_deco) {
		return false;
	}
	if (surface) {
		// click inside the client: raise the window like Windows does
		container_raise_floating(cont);
		return false;
	}

	enum wlr_edges edges;
	enum tw_hit hit = tw_deco_hit_test(cont, seat->cursor->cursor->x,
		seat->cursor->cursor->y, &edges);
	if (hit == TW_HIT_NONE || hit == TW_HIT_CLIENT) {
		return false;
	}

	seat_set_focus_container(seat, cont);
	container_raise_floating(cont);
	transaction_commit_dirty();

	switch (hit) {
	case TW_HIT_MINIMIZE:
	case TW_HIT_MAXIMIZE:
	case TW_HIT_CLOSE:
		if (button == BTN_LEFT) {
			layouts_cancel();
			set_pressed(cont, hit);
			// an open menu of the window goes on the press, as a click outside
			// it does: while it is open a GTK app takes the close of no window
			// but the menu's, so the X would do nothing
			view_close_popups(cont->view);
		}
		return true;
	case TW_HIT_EDGE:
		if (button != BTN_LEFT) {
			return true;
		}
		// double-click on a side: stretch the window to the next window or
		// the screen edge (again: back to its size)
		if (config->tw_stretch && last_click.con == cont && last_click.hit == hit &&
				last_click.edges == edges &&
				time_msec - last_click.time < (uint32_t)config->tw_double_click_time) {
			last_click.con = NULL;
			if (tw_expand(cont, edges)) {
				transaction_commit_dirty();
				return true;
			}
		} else {
			last_click.con = cont;
			last_click.hit = hit;
			last_click.edges = edges;
			last_click.time = time_msec;
		}
		// a snapped window keeps its slot when resized at a side it shares
		// with other snapped windows, and is unsnapped otherwise
		seatop_begin_resize_floating(seat, cont, edges);
		return true;
	case TW_HIT_TITLE:
	case TW_HIT_ICON:
		if (button == BTN_RIGHT) {
			send_window_menu(seat, cont);
			return true;
		}
		if (button != BTN_LEFT) {
			return true;
		}
		if (last_click.con == cont && last_click.hit == hit &&
				time_msec - last_click.time < (uint32_t)config->tw_double_click_time) {
			last_click.con = NULL;
			if (hit == TW_HIT_ICON) {
				view_close(cont->view);
			} else {
				tw_maximize(cont, !cont->pending.tw_maximized);
			}
			transaction_commit_dirty();
			return true;
		}
		last_click.con = cont;
		last_click.hit = hit;
		last_click.time = time_msec;
		if (hit == TW_HIT_ICON) {
			send_window_menu(seat, cont);
		} else {
			seatop_begin_move_floating(seat, cont);
		}
		return true;
	default:
		return false;
	}
}

bool tw_handle_motion(struct sway_seat *seat, struct sway_container *cont,
		struct wlr_surface *surface) {
	struct sway_container *target = cont && !surface && cont->view &&
		cont->current.tw_deco ? cont : NULL;
	enum wlr_edges edges = WLR_EDGE_NONE;
	enum tw_hit hit = target ? tw_deco_hit_test(target, seat->cursor->cursor->x,
		seat->cursor->cursor->y, &edges) : TW_HIT_NONE;

	enum tw_hit button_hit = hit == TW_HIT_MINIMIZE || hit == TW_HIT_MAXIMIZE ||
		hit == TW_HIT_CLOSE ? hit : TW_HIT_NONE;
	struct sway_container *new_hover = button_hit ? target : NULL;
	if (hover_con && hover_con != new_hover) {
		hover_con->tw.hover = TW_HIT_NONE;
		refresh_top(hover_con);
	}
	hover_con = new_hover;
	layouts_hover(button_hit == TW_HIT_MAXIMIZE && config->tw_snap_layouts &&
		tw_mode == TW_MODE_WINDOW && container_is_floating(new_hover) ? new_hover : NULL);
	if (new_hover && new_hover->tw.hover != button_hit) {
		new_hover->tw.hover = button_hit;
		refresh_top(new_hover);
	}

	if (hit == TW_HIT_NONE || hit == TW_HIT_CLIENT) {
		return false;
	}
	cursor_set_image(seat->cursor, hit == TW_HIT_EDGE ?
		wlr_xcursor_get_resize_name(edges) : "default", NULL);
	return true;
}
