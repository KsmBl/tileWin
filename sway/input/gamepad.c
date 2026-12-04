/*
 * Game controllers count as activity for the idle time (the dimming, the lock
 * and the screen saver). libinput does not take joysticks: a game opens them
 * itself, so the compositor never heard of a controller in use and a game
 * played with one alone was locked after the idle time.
 *
 * The event devices udev marks as joysticks (ID_INPUT_JOYSTICK, which logind
 * gives the user of the seat) are opened to read along, never grabbed, so the
 * game gets every event as before; ones plugged in later come through udev.
 * A pressed button counts, and an axis moved further than the noise of a stick
 * at rest (an eighth of its range at least, the driver's flat if it is more);
 * at most once a second, and not while the session is on another VT.
 * TILEWIN_GAMEPAD_NAME, for tests, takes only the controllers whose name has it.
 */
#include <errno.h>
#include <fcntl.h>
#include <libudev.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wlr/backend/session.h>
#include "log.h"
#include "sway/config.h"
#include "sway/input/gamepad.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/server.h"

#define ACTIVITY_EVERY_MS 1000

struct gamepad {
	struct wl_list link;
	char *syspath;
	int fd;
	struct wl_event_source *source;
	struct gamepad_axes axes;
};

static struct {
	struct udev *udev;
	struct udev_monitor *monitor;
	struct wl_event_source *monitor_source;
	struct wl_list pads;
	struct timespec last;
	bool started;
} gp;

int gamepad_axis_threshold(int minimum, int maximum, int flat) {
	int threshold = (maximum - minimum) / 8;
	if (flat > threshold) {
		threshold = flat;
	}
	return threshold;
}

bool gamepad_event_is_activity(struct gamepad_axes *axes, const struct input_event *ev) {
	if (ev->type == EV_KEY) {
		return ev->value == 1; // pressed (not released, not repeated)
	}
	if (ev->type != EV_ABS || ev->code >= ABS_CNT) {
		return false;
	}
	int moved = ev->value - axes->value[ev->code];
	if (moved < 0) {
		moved = -moved;
	}
	if (moved <= axes->threshold[ev->code]) {
		return false;
	}
	axes->value[ev->code] = ev->value;
	return true;
}

static void activity(void) {
	if (server.session && !server.session->active) {
		return; // another VT: what is played there is none of this session's
	}
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	long ms = (now.tv_sec - gp.last.tv_sec) * 1000 + (now.tv_nsec - gp.last.tv_nsec) / 1000000;
	if (gp.last.tv_sec && ms < ACTIVITY_EVERY_MS) {
		return;
	}
	gp.last = now;
	struct sway_seat *seat = input_manager_get_default_seat();
	if (seat) {
		seat_idle_notify_activity(seat, IDLE_SOURCE_GAMEPAD);
	}
}

static void pad_remove(struct gamepad *pad) {
	sway_log(SWAY_DEBUG, "Game controller gone: %s", pad->syspath);
	wl_list_remove(&pad->link);
	wl_event_source_remove(pad->source);
	close(pad->fd);
	free(pad->syspath);
	free(pad);
}

static int pad_readable(int fd, uint32_t mask, void *data) {
	struct gamepad *pad = data;
	struct input_event events[64];
	bool active = false;
	for (;;) {
		ssize_t n = read(fd, events, sizeof(events));
		if (n < 0 && errno == EINTR) {
			continue;
		}
		if (n <= 0) {
			if (n == 0 || errno != EAGAIN || (mask & (WL_EVENT_HANGUP | WL_EVENT_ERROR))) {
				pad_remove(pad); // unplugged
				return 0;
			}
			break;
		}
		for (size_t i = 0; i < (size_t)n / sizeof(events[0]); i++) {
			active |= gamepad_event_is_activity(&pad->axes, &events[i]);
		}
	}
	if (active) {
		activity();
	}
	return 0;
}

static bool is_gamepad(struct udev_device *dev) {
	const char *sysname = udev_device_get_sysname(dev);
	const char *joystick = udev_device_get_property_value(dev, "ID_INPUT_JOYSTICK");
	return sysname && strncmp(sysname, "event", 5) == 0 &&
		joystick && strcmp(joystick, "1") == 0 && udev_device_get_devnode(dev);
}

static void pad_add(struct udev_device *dev) {
	const char *syspath = udev_device_get_syspath(dev);
	struct gamepad *pad;
	wl_list_for_each(pad, &gp.pads, link) {
		if (strcmp(pad->syspath, syspath) == 0) {
			return;
		}
	}
	const char *node = udev_device_get_devnode(dev);
	int fd = open(node, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		sway_log(SWAY_DEBUG, "Game controller %s cannot be read: %s", node, strerror(errno));
		return;
	}
	// tests: only their own controllers, not one played on the computer meanwhile
	const char *only = getenv("TILEWIN_GAMEPAD_NAME");
	char name[256] = "";
	if (only && (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0 || !strstr(name, only))) {
		close(fd);
		return;
	}
	pad = calloc(1, sizeof(*pad));
	pad->syspath = strdup(syspath);
	pad->fd = fd;
	for (int code = 0; code < ABS_CNT; code++) {
		struct input_absinfo info;
		if (ioctl(fd, EVIOCGABS(code), &info) == 0) {
			pad->axes.value[code] = info.value;
			pad->axes.threshold[code] = gamepad_axis_threshold(info.minimum, info.maximum, info.flat);
		}
	}
	pad->source = wl_event_loop_add_fd(server.wl_event_loop, fd, WL_EVENT_READABLE,
		pad_readable, pad);
	wl_list_insert(&gp.pads, &pad->link);
	sway_log(SWAY_DEBUG, "Game controller counts as activity: %s", node);
}

static int monitor_readable(int fd, uint32_t mask, void *data) {
	struct udev_device *dev;
	while ((dev = udev_monitor_receive_device(gp.monitor))) {
		const char *action = udev_device_get_action(dev);
		if (action && strcmp(action, "remove") == 0) {
			struct gamepad *pad, *tmp;
			wl_list_for_each_safe(pad, tmp, &gp.pads, link) {
				if (strcmp(pad->syspath, udev_device_get_syspath(dev)) == 0) {
					pad_remove(pad);
				}
			}
		} else if (is_gamepad(dev)) {
			pad_add(dev);
		}
		udev_device_unref(dev);
	}
	return 0;
}

void gamepad_idle_init(void) {
	wl_list_init(&gp.pads);
	gp.started = true;
	gp.udev = udev_new();
	if (!gp.udev) {
		return;
	}
	gp.monitor = udev_monitor_new_from_netlink(gp.udev, "udev");
	if (gp.monitor) {
		udev_monitor_filter_add_match_subsystem_devtype(gp.monitor, "input", NULL);
		if (udev_monitor_enable_receiving(gp.monitor) == 0) {
			gp.monitor_source = wl_event_loop_add_fd(server.wl_event_loop,
				udev_monitor_get_fd(gp.monitor), WL_EVENT_READABLE, monitor_readable, NULL);
		}
	}
	struct udev_enumerate *e = udev_enumerate_new(gp.udev);
	if (!e) {
		return;
	}
	udev_enumerate_add_match_subsystem(e, "input");
	udev_enumerate_add_match_property(e, "ID_INPUT_JOYSTICK", "1");
	udev_enumerate_scan_devices(e);
	struct udev_list_entry *entry;
	udev_list_entry_foreach(entry, udev_enumerate_get_list_entry(e)) {
		struct udev_device *dev = udev_device_new_from_syspath(gp.udev,
			udev_list_entry_get_name(entry));
		if (dev && is_gamepad(dev)) {
			pad_add(dev);
		}
		if (dev) {
			udev_device_unref(dev);
		}
	}
	udev_enumerate_unref(e);
}

void gamepad_idle_finish(void) {
	if (!gp.started) {
		return;
	}
	struct gamepad *pad, *tmp;
	wl_list_for_each_safe(pad, tmp, &gp.pads, link) {
		pad_remove(pad);
	}
	if (gp.monitor_source) {
		wl_event_source_remove(gp.monitor_source);
	}
	if (gp.monitor) {
		udev_monitor_unref(gp.monitor);
	}
	if (gp.udev) {
		udev_unref(gp.udev);
	}
	memset(&gp, 0, sizeof(gp));
}
