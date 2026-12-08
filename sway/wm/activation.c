/*
 * Focusing the window of an app that is asked to open while it is open
 * already: a second start of an app that runs once (a task manager, VS Code),
 * or a link opened in a browser that runs, hands over to the running process,
 * which then asks for its window to be activated (xdg-activation). Its window
 * has not had the focus for a while, so the token it asks for itself has no
 * serial of a recent input (GTK sends 0): wlroots refuses such a token, and
 * the request to activate with it never reached tileWin; one with a token
 * that no focused window asked for only made the window urgent.
 *
 * tileWin lets it have the focus when the user just did something: a key or
 * a button pressed, a touch, a program started by tileWin (a shortcut, the
 * Start menu, the taskbar) or a token asked for by the focused window, within
 * the last few seconds. Otherwise, an app asking out of the blue, the window
 * is only marked as wanting attention.
 *
 * The refused requests are seen through libwayland's protocol logger, which
 * sees every request before it is handled: an "activate" of xdg_activation_v1
 * is noted, and once the request is handled (from an idle callback) a window
 * that did not get the focus from it gets it then, if that was expected.
 */
#include <string.h>
#include <time.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_xdg_shell.h>
#include "list.h"
#include "log.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/server.h"
#include "sway/tilewin.h"
#include "sway/tree/container.h"
#include "sway/tree/view.h"

#define EXPECTED_MS 4000

static int64_t last_action_ms;

struct pending {
	struct wl_resource *surface; // NULL once it is gone
	struct wl_listener destroy;
	struct wl_event_source *idle;
};

static int64_t now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void tw_activation_user_action(void) {
	last_action_ms = now_ms();
}

bool tw_activation_expected(void) {
	return last_action_ms != 0 && now_ms() - last_action_ms <= EXPECTED_MS;
}

static void pending_free(struct pending *p) {
	if (p->surface) {
		wl_list_remove(&p->destroy.link);
	}
	free(p);
}

static void handle_surface_destroy(struct wl_listener *listener, void *data) {
	struct pending *p = wl_container_of(listener, p, destroy);
	wl_list_remove(&p->destroy.link);
	p->surface = NULL;
}

/* After the request was handled: the window it was for, if it is not focused now. */
static void handle_idle(void *data) {
	struct pending *p = data;
	struct wlr_surface *surface = p->surface ? wlr_surface_from_resource(p->surface) : NULL;
	struct wlr_xdg_surface *xdg = surface ? wlr_xdg_surface_try_from_wlr_surface(surface) : NULL;
	struct sway_view *view = xdg && xdg->surface->mapped ? xdg->data : NULL;
	pending_free(p);
	if (!view || !view->container) {
		return;
	}
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_container *focus = seat_get_focused_container(seat);
	if (focus == view->container && !view->container->pending.tw_minimized) {
		return; // handled: it has the focus
	}
	if (tw_activation_expected()) {
		sway_log(SWAY_DEBUG, "Activating '%s', opened again right after the user did something",
			view_get_title(view) ? view_get_title(view) : "");
		view_request_activate(view, seat);
	} else {
		view_request_urgent(view);
	}
}

static void protocol_logger(void *data, enum wl_protocol_logger_type type,
		const struct wl_protocol_logger_message *message) {
	if (type != WL_PROTOCOL_LOGGER_REQUEST || message->arguments_count != 2 ||
			strcmp(message->message->name, "activate") != 0 ||
			strcmp(wl_resource_get_class(message->resource), "xdg_activation_v1") != 0) {
		return;
	}
	struct wl_resource *surface = (struct wl_resource *)message->arguments[1].o;
	if (!surface) {
		return;
	}
	struct pending *p = calloc(1, sizeof(*p));
	if (!p) {
		return;
	}
	p->surface = surface;
	p->destroy.notify = handle_surface_destroy;
	wl_resource_add_destroy_listener(surface, &p->destroy);
	p->idle = wl_event_loop_add_idle(server.wl_event_loop, handle_idle, p);
	if (!p->idle) {
		pending_free(p);
	}
}

void tw_activation_init(struct wl_display *display) {
	wl_display_add_protocol_logger(display, protocol_logger, NULL);
}
