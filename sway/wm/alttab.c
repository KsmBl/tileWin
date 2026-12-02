#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include "sway/config.h"
#include "sway/desktop/transaction.h"
#include "sway/input/seat.h"
#include "sway/output.h"
#include "sway/server.h"
#include "sway/tilewin.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "list.h"

static struct {
	bool active;
	struct sway_seat *seat;
	list_t *items; // struct sway_container *
	int index;
	uint32_t modifiers;
	struct wlr_scene_tree *tree;
	struct wlr_scene_buffer *buffer;
	/* The 3D stack slides from the old order to the new one. */
	double offset, offset_start; // cards away from where they belong, towards 0
	struct timespec stepped;
	struct wl_event_source *timer;
	/*
	 * Flip 3D keeps its wash and its title while the stack slides: only the
	 * cards are built again for each step of the slide, and the title (a
	 * picture as wide as the screen) is drawn again only for another one.
	 */
	struct sway_output *flip_output; // what the tree was built for; NULL: not flip
	struct wlr_box flip_box;          // and where that screen was then
	struct wlr_scene_rect *wash;
	struct wlr_scene_tree *cards;
	struct sway_container *title_con;
	char *title_text;
	float title_scale;
} state;

static void drop_tree(void) {
	if (state.tree) {
		wlr_scene_node_destroy(&state.tree->node);
	}
	state.tree = NULL;
	state.buffer = NULL;
	state.flip_output = NULL;
	state.wash = NULL;
	state.cards = NULL;
	state.title_con = NULL;
	free(state.title_text);
	state.title_text = NULL;
}

bool tw_alttab_active(void) {
	return state.active;
}

/*
 * The windows of every screen, the desktop each one shows, most recently used
 * first: Alt+Tab goes through all of them and a window on another screen gets
 * the focus there. Desktops not on view stay out, like on Windows.
 */
static void collect(struct sway_seat *seat) {
	struct sway_seat_node *current;
	wl_list_for_each(current, &seat->focus_stack, link) {
		struct sway_node *node = current->node;
		if (node->type != N_CONTAINER) {
			continue;
		}
		struct sway_container *c = node->sway_container;
		if (!c->view || !c->view->surface || c->node.destroying) {
			continue;
		}
		struct sway_workspace *ws = c->pending.workspace;
		if ((!ws || !workspace_is_visible(ws)) && !container_is_sticky(c)) {
			continue;
		}
		list_add(state.items, c);
	}
}

static void finish(void) {
	state.active = false;
	state.offset = 0;
	if (state.timer) {
		wl_event_source_timer_update(state.timer, 0);
	}
	if (state.items) {
		list_free(state.items);
		state.items = NULL;
	}
	drop_tree();
}

/* ---------- Flip 3D: the windows themselves, stacked in perspective ---------- */

#define FLIP_CARDS 8     // windows of the stack that are drawn
#define FLIP_SQUASH 0.76 // how flat a card looks, as if it were tilted back
#define FLIP_STEP 0.87   // how much smaller each card behind the front one is
#define FLIP_TITLE 46

static void content_size(struct sway_container *con, double *w, double *h) {
	*w = con->pending.content_width > 0 ? con->pending.content_width : con->pending.width;
	*h = con->pending.content_height > 0 ? con->pending.content_height : con->pending.height;
	*w = *w < 1 ? 1 : *w;
	*h = *h < 1 ? 1 : *h;
}

static void color_floats(uint32_t color, float out[4]) {
	float alpha = (color & 0xff) / 255.0f;
	// the scene wants the color multiplied by its alpha
	out[0] = (color >> 24 & 0xff) / 255.0f * alpha;
	out[1] = (color >> 16 & 0xff) / 255.0f * alpha;
	out[2] = (color >> 8 & 0xff) / 255.0f * alpha;
	out[3] = alpha;
}

static void render_flip(struct sway_output *output, int n) {
	struct wlr_box box = { output->lx, output->ly, output->width, output->height };
	if (!state.tree || state.flip_output != output || !state.wash ||
			memcmp(&box, &state.flip_box, sizeof(box)) != 0) {
		drop_tree(); // the first step, another screen, or the other style before
		state.tree = wlr_scene_tree_create(root->layers.seat);
		if (!state.tree) {
			return;
		}
		state.flip_output = output;
		state.flip_box = box;
		wlr_scene_node_set_position(&state.tree->node, output->lx, output->ly);
		float wash[4];
		color_floats(tw_style_alttab_wash(tw_theme), wash);
		state.wash = wlr_scene_rect_create(state.tree, output->width, output->height, wash);
		if (!state.wash) {
			drop_tree();
			return;
		}
	}
	// the cards are built anew for every step, in the order they are shown in,
	// between the wash and the title
	if (state.cards) {
		wlr_scene_node_destroy(&state.cards->node);
	}
	state.cards = wlr_scene_tree_create(state.tree);
	if (!state.cards) {
		return;
	}
	wlr_scene_node_place_above(&state.cards->node, &state.wash->node);

	int shown = n < FLIP_CARDS ? n : FLIP_CARDS;
	double max_w = output->width * 0.44, max_h = output->height * 0.5;
	double cx = output->width * 0.40, cy = output->height * 0.52;
	double dx = output->width * 0.045, dy = output->height * 0.055;
	float frame[4];
	color_floats(0xffffff60, frame);
	/*
	 * A card sits at its place in the stack plus the offset the animation has
	 * left, so the whole stack slides while the one that was in front flies
	 * out towards the viewer.
	 */
	for (int k = shown - 1; k >= -1; k--) { // from the back to the front
		double depth = k + state.offset;
		if (depth < -0.95 || depth > shown - 0.05) {
			continue;
		}
		int index = ((state.index + k) % n + n) % n;
		struct sway_container *con = state.items->items[index];
		double w, h;
		content_size(con, &w, &h);
		double fit = fmin(max_w / w, max_h / h) * pow(FLIP_STEP, depth);
		double sx = fit, sy = fit * FLIP_SQUASH;
		double cw = w * sx, ch = h * sy;
		double x = cx + depth * dx - cw / 2, y = cy - depth * dy - ch / 2;
		struct wlr_scene_rect *edge = wlr_scene_rect_create(state.cards,
			(int)round(cw) + 4, (int)round(ch) + 4, frame);
		if (edge) {
			wlr_scene_node_set_position(&edge->node, (int)round(x) - 2, (int)round(y) - 2);
		}
		tw_snapshot_view(state.cards, con->view, sx, sy, x, y);
	}

	struct sway_container *front = state.items->items[state.index];
	const char *title = front->title ? front->title : "";
	float scale = output->wlr_output->scale;
	if (state.buffer && state.title_con == front && state.title_scale == scale &&
			state.title_text && strcmp(state.title_text, title) == 0) {
		return; // the same title: the picture of it stays
	}
	int pw = (int)ceil(output->width * scale), ph = (int)ceil(FLIP_TITLE * scale);
	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
	cairo_t *cr = cairo_create(surface);
	cairo_scale(cr, scale, scale);
	tw_style_draw_alttab_title(cr, tw_theme, title, output->width, FLIP_TITLE);
	cairo_destroy(cr);
	if (!state.buffer) {
		state.buffer = wlr_scene_buffer_create(state.tree, NULL);
	}
	if (!state.buffer) {
		cairo_surface_destroy(surface);
		return;
	}
	tw_scene_buffer_set_surface(state.buffer, surface, output->width, FLIP_TITLE);
	state.title_con = front;
	state.title_scale = scale;
	free(state.title_text);
	state.title_text = strdup(title);
	wlr_scene_node_set_position(&state.buffer->node, 0,
		(int)(output->height * 0.82));
}

static void render(void);

#define FLIP_STEP_MS 160

static double flip_elapsed_ms(void) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (now.tv_sec - state.stepped.tv_sec) * 1000.0 +
		(now.tv_nsec - state.stepped.tv_nsec) / 1000000.0;
}

static double flip_duration(void) {
	double speed = config && config->tw_animation_speed > 0 ? config->tw_animation_speed : 1;
	return FLIP_STEP_MS / speed;
}

static int flip_tick(void *data) {
	if (!state.active) {
		return 0;
	}
	double t = flip_elapsed_ms() / flip_duration();
	if (t >= 1) {
		state.offset = 0;
	} else {
		// eases out, so the stack settles instead of stopping dead
		double eased = 1 - pow(1 - t, 3);
		state.offset = state.offset > 0 ? (1 - eased) * fabs(state.offset_start) :
			-(1 - eased) * fabs(state.offset_start);
	}
	render();
	if (state.offset != 0 && state.timer) {
		wl_event_source_timer_update(state.timer, 8);
	}
	return 0;
}

/* Starts the slide after the selection moved by one. */
static void flip_step_started(int direction) {
	if (!config || !config->tw_animations || tw_battery_saver_active()) {
		state.offset = 0;
		return;
	}
	state.offset_start = direction > 0 ? 1.0 : -1.0;
	state.offset = state.offset_start;
	clock_gettime(CLOCK_MONOTONIC, &state.stepped);
	if (!state.timer && server.wl_event_loop) {
		state.timer = wl_event_loop_add_timer(server.wl_event_loop, flip_tick, NULL);
	}
	if (state.timer) {
		wl_event_source_timer_update(state.timer, 8);
	}
}

static void render(void) {
	int n = state.items->length;
	struct sway_workspace *ws = seat_get_focused_workspace(state.seat);
	struct sway_output *output = ws ? ws->output : NULL;
	if (!output || n == 0) {
		return;
	}
	// "alttab_style" wins over the theme when it was set
	bool flip = config && config->tw_alttab_style >= 0 ?
		config->tw_alttab_style == 1 : tw_style_alttab_flip(tw_theme);
	if (flip) {
		render_flip(output, n);
		return;
	}
	float scale = output->wlr_output->scale;
	int w, h, cols;
	tw_style_alttab_size(tw_theme, n, output->width - 80, &w, &h, &cols);
	if (state.flip_output) {
		drop_tree(); // Flip 3D's before: this one is built differently
	}

	struct tw_alttab_item *items = calloc(n, sizeof(*items));
	for (int i = 0; i < n; i++) {
		struct sway_container *c = state.items->items[i];
		items[i].title = c->title ? c->title : "";
		items[i].icon = tw_icon_for_view(c->view, (int)ceil(48 * scale));
	}
	int pw = (int)ceil(w * scale), ph = (int)ceil(h * scale);
	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
	cairo_t *cr = cairo_create(surface);
	cairo_scale(cr, scale, scale);
	tw_style_draw_alttab(cr, tw_theme, items, n, state.index, w, h, cols);
	cairo_destroy(cr);
	free(items);

	if (!state.tree) {
		state.tree = wlr_scene_tree_create(root->layers.seat);
		if (!state.tree) {
			cairo_surface_destroy(surface);
			return;
		}
		state.buffer = wlr_scene_buffer_create(state.tree, NULL);
	}
	if (!state.buffer) {
		cairo_surface_destroy(surface);
		return;
	}
	tw_scene_buffer_set_surface(state.buffer, surface, w, h);
	wlr_scene_node_set_position(&state.tree->node,
		output->lx + (output->width - w) / 2, output->ly + (output->height - h) / 2);
}

void tw_alttab_commit(void) {
	if (!state.active) {
		return;
	}
	struct sway_seat *seat = state.seat;
	struct sway_container *target = NULL;
	if (state.items && state.index >= 0 && state.index < state.items->length) {
		target = state.items->items[state.index];
	}
	finish();
	if (target && !target->node.destroying) {
		seat_set_focus_container(seat, target);
		container_raise_floating(target);
		transaction_commit_dirty();
	}
}

void tw_alttab_cancel(void) {
	finish();
}

void tw_alttab_step(struct sway_seat *seat, int direction) {
	if (!state.active) {
		state.items = create_list();
		state.seat = seat;
		collect(seat);
		int n = state.items->length;
		tw_panel_command("close"); // the start menu and other taskbar popups
		if (n == 0) {
			finish();
			return;
		}
		struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(seat->wlr_seat);
		state.modifiers = keyboard ?
			wlr_keyboard_get_modifiers(keyboard) & ~WLR_MODIFIER_SHIFT : 0;
		state.index = 0;
		state.active = true;
		if (!state.modifiers) {
			// invoked without a held modifier (e.g. over IPC): switch directly
			state.index = ((direction > 0 ? 1 : -1) % n + n) % n;
			tw_alttab_commit();
			return;
		}
	}
	int n = state.items->length;
	state.index = ((state.index + direction) % n + n) % n;
	if (tw_style_alttab_flip(tw_theme) || (config && config->tw_alttab_style == 1)) {
		flip_step_started(direction);
	}
	render();
}

void tw_alttab_modifiers(uint32_t modifiers) {
	if (state.active && (modifiers & state.modifiers) == 0) {
		tw_alttab_commit();
	}
}

bool tw_alttab_handle_key(xkb_keysym_t sym, bool pressed) {
	if (!state.active) {
		return false;
	}
	switch (sym) {
	case XKB_KEY_Escape:
		if (pressed) {
			tw_alttab_cancel();
		}
		return true;
	case XKB_KEY_Left:
	case XKB_KEY_Up:
		if (pressed) {
			tw_alttab_step(state.seat, -1);
		}
		return true;
	case XKB_KEY_Right:
	case XKB_KEY_Down:
		if (pressed) {
			tw_alttab_step(state.seat, 1);
		}
		return true;
	case XKB_KEY_Return:
		if (pressed) {
			tw_alttab_commit();
		}
		return true;
	default:
		return false;
	}
}

void tw_alttab_container_destroyed(struct sway_container *con) {
	if (!state.active || !state.items) {
		return;
	}
	int idx = list_find(state.items, con);
	if (idx < 0) {
		return;
	}
	list_del(state.items, idx);
	if (state.items->length == 0) {
		finish();
		return;
	}
	if (state.index >= state.items->length) {
		state.index = state.items->length - 1;
	}
	render();
}
