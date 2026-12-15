#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include <time.h>
#include <wlr/interfaces/wlr_keyboard.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_keyboard_group.h>
#include <wlr/types/wlr_seat.h>
#include <xkbcommon/xkbcommon.h>
#include "tw_keytype.h"
#include "tw_search.h"
#include "sway/config.h"
#include "sway/input/input-manager.h"
#include "sway/input/keyboard.h"
#include "sway/input/seat.h"
#include "sway/ipc-server.h"
#include "sway/tilewin.h"
#include "sway/tree/view.h"
#include "sway/tw_priority.h"
#include "sway/tree/container.h"
#include "sway/tree/workspace.h"
#include "sway/tree/root.h"
#include "log.h"
#include "stringop.h"
#include "util.h"

static struct cmd_results *result_from_error(char *error) {
	struct cmd_results *res = cmd_results_new(CMD_FAILURE, "%s",
		error ? error : "Unknown error");
	free(error);
	return res;
}

static struct sway_container *target_window(void) {
	struct sway_container *con = config->handler_context.container;
	return con && con->view ? con : NULL;
}

struct cmd_results *cmd_wm_mode(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "wm_mode", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	enum tw_mode mode;
	if (strcasecmp(argv[0], "toggle") == 0) {
		mode = tw_mode == TW_MODE_WINDOW ? TW_MODE_TILE : TW_MODE_WINDOW;
	} else if (!tw_parse_mode(argv[0], &mode)) {
		return cmd_results_new(CMD_INVALID, "Expected 'wm_mode tile|window|toggle'");
	}
	char *err = NULL;
	if (!tw_request_mode(mode, &err)) {
		return result_from_error(err);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_theme(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "theme", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	// theme <name> [tile|window]
	enum tw_mode mode = tw_mode;
	int count = argc;
	if (argc >= 2 && tw_parse_mode(argv[argc - 1], &mode)) {
		count--;
	}
	char *name = join_args(argv, count);
	char *err = NULL;
	bool ok = tw_set_mode_theme(mode, name, &err);
	free(name);
	if (!ok) {
		return result_from_error(err);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_arrange(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "arrange", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *err = NULL;
	if (!tw_arrange_workspace(config->handler_context.workspace, argv[0], &err)) {
		return result_from_error(err);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_snap(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "snap", EXPECTED_AT_LEAST, 1)) ||
			(error = checkarg(argc, "snap", EXPECTED_AT_MOST, 3))) {
		return error;
	}
	char *err = NULL;
	if (argc > 1) {
		// snap <slot> <fraction x> [<fraction y>]: into exactly that slot of a
		// layout, its lines where the fractions say (Snap Layouts)
		char *end = NULL;
		double fx = strtod(argv[1], &end);
		double fy = argc > 2 ? strtod(argv[2], NULL) : 0.5;
		if (!end || *end || fx <= 0.05 || fx >= 0.95 || fy <= 0.05 || fy >= 0.95) {
			return cmd_results_new(CMD_INVALID, "Expected snap <slot> <fraction 0.1-0.9> "
				"[<fraction>]");
		}
		if (!tw_snap_at(target_window(), argv[0], fx, fy, &err)) {
			return result_from_error(err);
		}
		return cmd_results_new(CMD_SUCCESS, NULL);
	}
	if (!tw_snap(target_window(), argv[0], &err)) {
		return result_from_error(err);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_maximize(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "maximize", EXPECTED_AT_MOST, 1))) {
		return error;
	}
	struct sway_container *con = target_window();
	if (!con) {
		return cmd_results_new(CMD_FAILURE, "No window to maximize");
	}
	if (!container_is_floating(con)) {
		return cmd_results_new(CMD_FAILURE,
			"maximize only works on floating windows (use fullscreen in tile mode)");
	}
	bool current = con->pending.tw_maximized;
	bool enable = argc ? parse_boolean(argv[0], current) : !current;
	tw_maximize(con, enable);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_minimize(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "minimize", EXPECTED_AT_MOST, 1))) {
		return error;
	}
	struct sway_container *con = target_window();
	if (!con) {
		return cmd_results_new(CMD_FAILURE, "No window to minimize");
	}
	bool current = con->pending.tw_minimized;
	bool enable = argc ? parse_boolean(argv[0], current) : !current;
	tw_minimize(con, enable);
	if (!enable) {
		struct sway_seat *seat = config->handler_context.seat ?
			config->handler_context.seat : input_manager_current_seat();
		seat_set_focus_container(seat, con);
		container_raise_floating(con);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_showdesktop(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "showdesktop", EXPECTED_EQUAL_TO, 0))) {
		return error;
	}
	if (tw_mode != TW_MODE_WINDOW) {
		return cmd_results_new(CMD_FAILURE, "showdesktop is only available in window mode");
	}
	char *err = NULL;
	if (!tw_show_desktop(config->handler_context.workspace, &err)) {
		return result_from_error(err);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_alttab(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "alttab", EXPECTED_AT_MOST, 1))) {
		return error;
	}
	struct sway_seat *seat = config->handler_context.seat ?
		config->handler_context.seat : input_manager_current_seat();
	const char *action = argc ? argv[0] : "next";
	if (strcasecmp(action, "next") == 0) {
		tw_alttab_step(seat, 1);
	} else if (strcasecmp(action, "prev") == 0) {
		tw_alttab_step(seat, -1);
	} else if (strcasecmp(action, "commit") == 0) {
		tw_alttab_commit();
	} else if (strcasecmp(action, "cancel") == 0) {
		tw_alttab_cancel();
	} else {
		return cmd_results_new(CMD_INVALID, "Expected 'alttab next|prev|commit|cancel'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_taskview(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "taskview", EXPECTED_AT_MOST, 1))) {
		return error;
	}
	if (config->reading) {
		return cmd_results_new(CMD_FAILURE, "taskview can't be used in the config file");
	}
	struct sway_seat *seat = config->handler_context.seat ?
		config->handler_context.seat : input_manager_current_seat();
	const char *action = argc ? argv[0] : "toggle";
	if (strcasecmp(action, "toggle") == 0) {
		tw_taskview_toggle(seat);
	} else if (strcasecmp(action, "open") == 0) {
		tw_taskview_open(seat);
	} else if (strcasecmp(action, "close") == 0) {
		tw_taskview_close();
	} else {
		return cmd_results_new(CMD_INVALID, "Expected 'taskview [toggle|open|close]'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_desktop(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "desktop", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	if (config->reading) {
		return cmd_results_new(CMD_FAILURE, "desktop can't be used in the config file");
	}
	struct sway_seat *seat = config->handler_context.seat ?
		config->handler_context.seat : input_manager_current_seat();
	struct sway_workspace *ws = seat_get_focused_workspace(seat);
	if (strcasecmp(argv[0], "new") == 0) {
		struct sway_workspace *created = tw_desktop_new(ws ? ws->output : NULL);
		if (!created) {
			return cmd_results_new(CMD_FAILURE, "Cannot create a desktop");
		}
		workspace_switch(created);
	} else if (strcasecmp(argv[0], "close") == 0) {
		if (!ws || !tw_desktop_close(ws)) {
			return cmd_results_new(CMD_FAILURE, "The last desktop cannot be closed");
		}
	} else if (strcasecmp(argv[0], "move") == 0) {
		int direction = argc < 2 ? 0 : strcasecmp(argv[1], "left") == 0 ? -1 :
			strcasecmp(argv[1], "right") == 0 ? 1 : 0;
		if (direction == 0) {
			return cmd_results_new(CMD_INVALID, "Expected 'desktop move left|right'");
		}
		if (!ws || !tw_desktop_move(ws, direction)) {
			return cmd_results_new(CMD_FAILURE, "The desktop cannot move there");
		}
	} else if (strcasecmp(argv[0], "rename") == 0) {
		char *label = argc > 1 ? join_args(argv + 1, argc - 1) : NULL;
		bool ok = ws && tw_desktop_rename(ws, label);
		free(label);
		if (!ok) {
			return cmd_results_new(CMD_FAILURE,
				"This desktop cannot be renamed: it was given a name of its own in the config");
		}
	} else {
		return cmd_results_new(CMD_INVALID,
			"Expected 'desktop new|close|rename [name]|move left|right'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_restart(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "restart", EXPECTED_AT_MOST, 1))) {
		return error;
	}
	if (argc == 1 && strcasecmp(argv[0], "panel") == 0) {
		tw_panel_restart();
		return cmd_results_new(CMD_SUCCESS, NULL);
	}
	bool relaunch = argc == 1 && (strcmp(argv[0], "--relaunch-apps") == 0 ||
		strcmp(argv[0], "relaunch-apps") == 0);
	// "restart session" ends the session even when nothing was replaced
	bool force = argc == 1 && strcasecmp(argv[0], "session") == 0;
	if (argc == 1 && !relaunch && !force) {
		return cmd_results_new(CMD_INVALID,
			"Expected 'restart [panel|session|relaunch-apps]'");
	}
	char *err = NULL;
	if (!tw_restart(relaunch, force, &err)) {
		return result_from_error(err);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_panel(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "panel", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	char *args = join_args(argv, argc);
	tw_panel_command(args);
	free(args);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_panel_command(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "panel_command", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	free(config->tw_panel_command);
	config->tw_panel_command = join_args(argv, argc);
	if (config->active && !config->reading) {
		tw_panel_config_reloaded();
		tw_panel_start();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

static struct cmd_results *check_wallpaper(int argc, char **argv) {
	const char *type = argv[0];
	if (strcasecmp(type, "theme") != 0 && strcasecmp(type, "none") != 0 &&
			strcasecmp(type, "solid") != 0 && strcasecmp(type, "gradient") != 0 &&
			strcasecmp(type, "image") != 0) {
		return cmd_results_new(CMD_INVALID, "Expected 'wallpaper theme|none|"
			"solid <color>|gradient <color> <color> [vertical|horizontal]|"
			"image <path> [fill|fit|stretch|center] [background color]'");
	}
	if (strcasecmp(type, "image") == 0 && argc < 2) {
		return cmd_results_new(CMD_INVALID, "wallpaper image needs a path");
	}
	return NULL;
}

struct cmd_results *cmd_wallpaper(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "wallpaper", EXPECTED_AT_LEAST, 1)) ||
			(error = check_wallpaper(argc, argv))) {
		return error;
	}
	free(config->tw_wallpaper);
	config->tw_wallpaper = join_args(argv, argc);
	if (config->active && !config->reading) {
		tw_wallpaper_invalidate();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* output_wallpaper <name>|"<make model serial>" <wallpaper>|default */
struct cmd_results *cmd_output_wallpaper(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "output_wallpaper", EXPECTED_AT_LEAST, 2))) {
		return error;
	}
	bool reset = strcasecmp(argv[1], "default") == 0;
	if (!reset && (error = check_wallpaper(argc - 1, argv + 1))) {
		return error;
	}
	if (!config->tw_output_wallpapers) {
		config->tw_output_wallpapers = create_list();
	}
	list_t *list = config->tw_output_wallpapers;
	for (int i = 0; i < list->length; i++) {
		struct tw_output_wallpaper *ow = list->items[i];
		if (strcmp(ow->output, argv[0]) == 0) {
			free(ow->output);
			free(ow->wallpaper);
			free(ow);
			list_del(list, i);
			break;
		}
	}
	if (!reset) {
		struct tw_output_wallpaper *ow = calloc(1, sizeof(*ow));
		ow->output = strdup(argv[0]);
		ow->wallpaper = join_args(argv + 1, argc - 1);
		list_add(list, ow);
	}
	if (config->active && !config->reading) {
		tw_wallpaper_invalidate();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_launcher_command(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "launcher_command", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	free(config->tw_launcher_command);
	config->tw_launcher_command = join_args(argv, argc);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_color_scheme(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "color_scheme", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	bool dark;
	if (strcasecmp(argv[0], "toggle") == 0) {
		dark = !tw_color_scheme_is_dark();
	} else if (strcasecmp(argv[0], "dark") == 0) {
		dark = true;
	} else if (strcasecmp(argv[0], "light") == 0) {
		dark = false;
	} else {
		return cmd_results_new(CMD_INVALID, "Expected 'color_scheme light|dark|toggle'");
	}
	char *err = NULL;
	if (!tw_set_color_scheme(dark, &err)) {
		return result_from_error(err);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_accent(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "accent", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	bool wallpaper = strcasecmp(argv[0], "wallpaper") == 0;
	if (!wallpaper && strcasecmp(argv[0], "theme") != 0) {
		return cmd_results_new(CMD_INVALID, "Expected 'accent wallpaper|theme'");
	}
	char *err = NULL;
	if (!tw_set_accent_from_wallpaper(wallpaper, &err)) {
		return result_from_error(err);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_session_restore(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "session_restore", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_session_restore = parse_boolean(argv[0], config->tw_session_restore);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_launcher(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "launcher", EXPECTED_EQUAL_TO, 0))) {
		return error;
	}
	const char *cmd = config->tw_launcher_command;
	if (!cmd || !*cmd || strcasecmp(cmd, "builtin") == 0) {
		json_object *data = json_object_new_object();
		json_object_object_add(data, "args", json_object_new_string("launcher"));
		ipc_event_tilewin("panel", data);
		return cmd_results_new(CMD_SUCCESS, NULL);
	}
	int cmd_argc = 0;
	char **cmd_argv = split_args(cmd, &cmd_argc);
	struct cmd_results *res = cmd_exec_process(cmd_argc, cmd_argv);
	free_argv(cmd_argc, cmd_argv);
	return res;
}

struct cmd_results *cmd_idle_timeout(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "idle_timeout", EXPECTED_EQUAL_TO, 2))) {
		return error;
	}
	enum tw_idle_stage stage;
	char *end = NULL;
	long seconds = strcasecmp(argv[1], "never") == 0 ? 0 : strtol(argv[1], &end, 10);
	if (!tw_idle_stage_parse(argv[0], &stage) || (end && (end == argv[1] || *end)) ||
			seconds < 0) {
		return cmd_results_new(CMD_INVALID,
			"Expected 'idle_timeout dim|screen_off|lock|sleep|screensaver <seconds>|never'");
	}
	config->tw_idle_timeout[stage] = seconds > (1L << 30) ? (1 << 30) : (int)seconds;
	if (config->active && !config->reading) {
		tw_power_config_changed();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

#define POWER_ACTIONS "default|nothing|sleep|hibernate|hybrid_sleep|lock|screen_off|shutdown"

struct cmd_results *cmd_lid_action(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "lid_action", EXPECTED_EQUAL_TO, 2))) {
		return error;
	}
	enum tw_power_action action;
	int which = strcasecmp(argv[0], "closed") == 0 ? 0 :
		strcasecmp(argv[0], "docked") == 0 ? 1 : -1;
	if (which < 0 || !tw_power_action_parse(argv[1], &action)) {
		return cmd_results_new(CMD_INVALID, "Expected 'lid_action closed|docked "
			POWER_ACTIONS "'");
	}
	config->tw_lid_action[which] = action;
	if (config->active && !config->reading) {
		tw_power_config_changed();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/*
 * lid closed|open: what the lid switch says, said by hand: for a lid whose
 * switch is broken or reports wrongly, and for the tests, which have none.
 */
struct cmd_results *cmd_lid(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "lid", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	bool closed = strcasecmp(argv[0], "closed") == 0;
	if (!closed && strcasecmp(argv[0], "open") != 0) {
		return cmd_results_new(CMD_INVALID, "Expected 'lid closed|open'");
	}
	tw_power_lid(closed);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_power_key_action(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "power_key_action", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	enum tw_power_action action;
	if (!tw_power_action_parse(argv[0], &action)) {
		return cmd_results_new(CMD_INVALID, "Expected 'power_key_action " POWER_ACTIONS "'");
	}
	config->tw_power_key_action = action;
	if (config->active && !config->reading) {
		tw_power_config_changed();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_lock_on_sleep(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "lock_on_sleep", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_lock_on_sleep = parse_boolean(argv[0], config->tw_lock_on_sleep);
	if (config->active && !config->reading) {
		tw_power_config_changed();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_animations(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "animations", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_animations = parse_boolean(argv[0], config->tw_animations);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_animation(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "animation", EXPECTED_AT_LEAST, 2))) {
		return error;
	}
	int kind;
	if (!tw_animation_parse_kind(argv[0], &kind)) {
		return cmd_results_new(CMD_INVALID, "Expected 'animation "
			"open|close|minimize|maximize|desktop [<style>] [enable|disable]'");
	}
	// "animation open zoom" picks a style and turns it on, "animation open zoom
	// disable" keeps the style for when it is turned on again
	static const char *const toggles[] = { "enable", "disable", "yes", "no", "on", "off",
		"true", "false", "toggle" };
	bool on = true;
	int style = config->tw_animation_style[kind];
	for (int i = 1; i < argc; i++) {
		bool toggle = false;
		for (size_t j = 0; j < sizeof(toggles) / sizeof(toggles[0]); j++) {
			toggle = toggle || strcasecmp(argv[i], toggles[j]) == 0;
		}
		if (toggle) {
			on = parse_boolean(argv[i], config->tw_animation_on[kind]);
			continue;
		}
		style = tw_animation_parse_style(kind, argv[i]);
		if (style < 0) {
			const char *const *names = tw_animation_styles(kind);
			char list[256] = "";
			for (int j = 0; names[j]; j++) {
				snprintf(list + strlen(list), sizeof(list) - strlen(list), "%s%s",
					j ? ", " : "", names[j]);
			}
			return cmd_results_new(CMD_INVALID, "Unknown %s animation '%s', expected %s, "
				"enable or disable", argv[0], argv[i], list);
		}
	}
	config->tw_animation_style[kind] = style;
	config->tw_animation_on[kind] = on;
	if (on && kind == TW_ANIM_CLOSE && strcmp(tw_animation_styles(kind)[style], "explode") == 0) {
		tw_explosion_prepare(); // the fire images are ready before a window closes
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_animation_speed(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "animation_speed", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *end = NULL;
	double speed = strtod(argv[0], &end);
	if (!end || *end || speed <= 0) {
		return cmd_results_new(CMD_INVALID,
			"animation_speed needs a factor above 0, e.g. 2 for twice as fast");
	}
	config->tw_animation_speed = speed;
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_expensive_calculations(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "expensive_calculations", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_animation_expensive =
		parse_boolean(argv[0], config->tw_animation_expensive);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_window_stick(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "window_stick", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_stick = parse_boolean(argv[0], config->tw_stick);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_window_gravity(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "window_gravity", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_gravity = parse_boolean(argv[0], config->tw_gravity);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* How quickly a window let go of comes to rest, and how much an edge gives back. */
static struct cmd_results *gravity_factor(int argc, char **argv, const char *name,
		float *out, double low, double high) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, name, EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *end = NULL;
	double value = strtod(argv[0], &end);
	if (!end || *end || value < low || value > high) {
		return cmd_results_new(CMD_INVALID, "%s needs a number between %g and %g", name,
			low, high);
	}
	*out = value;
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_window_gravity_drag(int argc, char **argv) {
	return gravity_factor(argc, argv, "window_gravity_drag", &config->tw_gravity_drag,
		0.2, 20);
}

struct cmd_results *cmd_window_gravity_bounce(int argc, char **argv) {
	return gravity_factor(argc, argv, "window_gravity_bounce", &config->tw_gravity_bounce,
		0, 1);
}

struct cmd_results *cmd_window_snap(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "window_snap", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_snap = parse_boolean(argv[0], config->tw_snap);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_battery_saver(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "battery_saver", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	// battery_saver off|<percent>: on battery at or below that level
	if (strcasecmp(argv[0], "off") == 0 || strcasecmp(argv[0], "never") == 0) {
		config->tw_battery_saver = 0;
	} else {
		char *end = NULL;
		long level = strtol(argv[0], &end, 10);
		if (!end || (*end && strcmp(end, "%") != 0) || level < 0 || level > 100) {
			return cmd_results_new(CMD_INVALID, "Expected 'battery_saver off|<percent>'");
		}
		config->tw_battery_saver = (int)level;
	}
	if (!config->reading) {
		tw_battery_saver_check();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_dark_schedule(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "dark_schedule", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	// dark_schedule off | <from> <to>: dark mode between the two, like 21:00 07:00
	int from = -1, to = -1;
	if (!(argc == 1 && strcasecmp(argv[0], "off") == 0) && (argc != 2 ||
			!tw_time_parse(argv[0], &from) || !tw_time_parse(argv[1], &to) || from == to)) {
		return cmd_results_new(CMD_INVALID, "Expected 'dark_schedule off|<from> <to>'");
	}
	config->tw_dark_from = from;
	config->tw_dark_to = to;
	if (!config->reading) {
		tw_dark_schedule_check();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_battery_warning(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "battery_warning", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	// battery_warning off|<percent>: says so at that level, and urgently at half of it
	if (strcasecmp(argv[0], "off") == 0 || strcasecmp(argv[0], "never") == 0) {
		config->tw_battery_warning = 0;
	} else {
		char *end = NULL;
		long level = strtol(argv[0], &end, 10);
		if (!end || (*end && strcmp(end, "%") != 0) || level < 1 || level > 100) {
			return cmd_results_new(CMD_INVALID, "Expected 'battery_warning off|<percent>'");
		}
		config->tw_battery_warning = (int)level;
	}
	if (!config->reading) {
		tw_battery_saver_check();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_keep_awake(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "keep_awake", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	// for now, not for good: a new session always starts without it
	if (config->reading) {
		return cmd_results_new(CMD_INVALID, "keep_awake cannot be set in the config file");
	}
	if (strcasecmp(argv[0], "toggle") != 0 && strcasecmp(argv[0], "on") != 0 &&
			strcasecmp(argv[0], "off") != 0) {
		return cmd_results_new(CMD_INVALID, "Expected 'keep_awake on|off|toggle'");
	}
	tw_keep_awake_set(parse_boolean(argv[0], tw_keep_awake()));
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_snap_layouts(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "snap_layouts", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_snap_layouts = parse_boolean(argv[0], config->tw_snap_layouts);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_polkit_agent(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "polkit_agent", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_polkit_agent = parse_boolean(argv[0], config->tw_polkit_agent);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_touch_edge_swipe(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "touch_edge_swipe", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_touch_edge_swipe = parse_boolean(argv[0], config->tw_touch_edge_swipe);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_window_stretch(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "window_stretch", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_stretch = parse_boolean(argv[0], config->tw_stretch);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_window_stretch_mode(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "window_stretch_mode", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "both") == 0) {
		config->tw_stretch_both = true;
	} else if (strcasecmp(argv[0], "side") == 0) {
		config->tw_stretch_both = false;
	} else {
		return cmd_results_new(CMD_INVALID, "Expected 'window_stretch_mode both|side'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_window_stick_distance(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "window_stick_distance", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *end = NULL;
	long distance = strtol(argv[0], &end, 10);
	if (!end || *end || distance < 0 || distance > 200) {
		return cmd_results_new(CMD_INVALID,
			"window_stick_distance needs a number of pixels from 0 to 200");
	}
	config->tw_stick_distance = distance;
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_double_click_time(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "double_click_time", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *end = NULL;
	long ms = strtol(argv[0], &end, 10);
	if (!end || *end || ms < 100 || ms > 2000) {
		return cmd_results_new(CMD_INVALID,
			"double_click_time needs a number of milliseconds from 100 to 2000");
	}
	config->tw_double_click_time = (int)ms;
	tw_double_click_time_changed();
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_always_on_top(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "always_on_top", EXPECTED_AT_MOST, 1))) {
		return error;
	}
	struct sway_container *con = target_window();
	if (!con) {
		return cmd_results_new(CMD_FAILURE, "No window to keep on top");
	}
	if (!container_is_floating(con)) {
		return cmd_results_new(CMD_FAILURE,
			"always_on_top only works on floating windows (window mode)");
	}
	bool enable = argc ? parse_boolean(argv[0], con->tw.above) : !con->tw.above;
	con->tw.above = enable;
	if (enable) {
		container_raise_floating(con);
	} else {
		tw_raise_above_windows(con->pending.workspace);
	}
	ipc_event_window(con, "above");
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_alttab_style(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "alttab_style", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "theme") == 0) {
		config->tw_alttab_style = -1;
	} else if (strcasecmp(argv[0], "icons") == 0) {
		config->tw_alttab_style = 0;
	} else if (strcasecmp(argv[0], "flip3d") == 0) {
		config->tw_alttab_style = 1;
	} else {
		return cmd_results_new(CMD_INVALID, "Expected 'alttab_style theme|icons|flip3d'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_pointer_locate(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "pointer_locate", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "theme") == 0) {
		config->tw_pointer_locate = -1;
	} else {
		config->tw_pointer_locate = parse_boolean(argv[0], true) ? 1 : 0;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* Shaking the mouse to find the pointer, like the big cursor of KDE. */
struct cmd_results *cmd_pointer_shake(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "pointer_shake", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_shake = parse_boolean(argv[0], config->tw_shake);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

static struct cmd_results *shake_number(int argc, char **argv, const char *name,
		int low, int high, int *target) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, name, EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *end = NULL;
	long value = strtol(argv[0], &end, 10);
	if (!end || *end || value < low || value > high) {
		return cmd_results_new(CMD_INVALID, "%s needs a number from %d to %d", name, low, high);
	}
	*target = (int)value;
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_pointer_shake_max(int argc, char **argv) {
	return shake_number(argc, argv, "pointer_shake_max", 100, TW_SHAKE_MAX_LIMIT,
		&config->tw_shake_max);
}

struct cmd_results *cmd_pointer_shake_rate(int argc, char **argv) {
	return shake_number(argc, argv, "pointer_shake_rate", 10, 5000, &config->tw_shake_rate);
}

struct cmd_results *cmd_pointer_shake_shakes(int argc, char **argv) {
	return shake_number(argc, argv, "pointer_shake_shakes", 2, 30, &config->tw_shake_shakes);
}

struct cmd_results *cmd_pointer_trail(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "pointer_trail", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *end = NULL;
	long ms = strtol(argv[0], &end, 10);
	if (!end || *end || ms < 0 || ms > 2000) {
		return cmd_results_new(CMD_INVALID,
			"pointer_trail needs a lifetime in milliseconds from 0 to 2000 "
			"(0 turns it off)");
	}
	config->tw_pointer_trail = (int)ms;
	tw_pointer_trail_changed();
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_window_group_modifier(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "window_group_modifier", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	uint32_t mask = 0;
	if (argc != 1 || strcasecmp(argv[0], "none") != 0) {
		// "Shift", "Ctrl+Alt" or "Ctrl Alt"
		for (int i = 0; i < argc; i++) {
			list_t *names = split_string(argv[i], "+");
			for (int j = 0; j < names->length; j++) {
				uint32_t mod = get_modifier_mask_by_name(names->items[j]);
				if (!mod) {
					list_free_items_and_destroy(names);
					return cmd_results_new(CMD_INVALID, "Unknown modifier '%s', expected "
						"none or Shift, Ctrl, Alt, Super (joined with +)", argv[i]);
				}
				mask |= mod;
			}
			list_free_items_and_destroy(names);
		}
	}
	config->tw_group_modifier = mask;
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_xdg_autostart(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "xdg_autostart", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_xdg_autostart = parse_boolean(argv[0], config->tw_xdg_autostart);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* main_output <name>|"<make model serial>"|auto */
struct cmd_results *cmd_main_output(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "main_output", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	free(config->tw_main_output);
	char *name = join_args(argv, argc);
	if (strcasecmp(name, "auto") == 0) {
		free(name);
		name = NULL;
	}
	config->tw_main_output = name;
	tw_main_output_changed();
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* "screensaver start|stop": now, as if the computer had been left alone, or no more. */
struct cmd_results *cmd_screensaver(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "screensaver", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (config->reading) {
		return cmd_results_new(CMD_INVALID, "'screensaver' only works at runtime");
	}
	if (strcasecmp(argv[0], "start") == 0) {
		tw_screensaver_start();
	} else if (strcasecmp(argv[0], "stop") == 0) {
		tw_screensaver_stop();
	} else {
		return cmd_results_new(CMD_INVALID, "Expected 'screensaver start|stop'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_screensaver_command(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "screensaver_command", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	free(config->tw_screensaver_command);
	config->tw_screensaver_command = join_args(argv, argc);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* The process of the focused window, 0 for none. */
static pid_t focused_pid(void) {
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_container *con = seat ? seat_get_focused_container(seat) : NULL;
	return con && con->view ? con->view->pid : 0;
}

void tw_priority_refresh(void) {
	tw_priority_focus(focused_pid(), config ? config->tw_focus_nice : 0);
}

/*
 * focus_priority off|raised|high|highest|<nice>: the process of the focused
 * window runs at that nice value (raised -5, high -10, highest -15), the one
 * focused before gets its own back.
 */
struct cmd_results *cmd_focus_priority(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "focus_priority", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	static const struct { const char *name; int nice; } levels[] = {
		{ "off", 0 }, { "normal", 0 }, { "raised", -5 }, { "high", -10 }, { "highest", -15 },
	};
	int nice = 1;
	for (size_t i = 0; i < sizeof(levels) / sizeof(levels[0]); i++) {
		if (strcasecmp(argv[0], levels[i].name) == 0) {
			nice = levels[i].nice;
		}
	}
	if (nice == 1) {
		char *end;
		long v = strtol(argv[0], &end, 10);
		if (*end || v > 0 || v < -20) {
			return cmd_results_new(CMD_INVALID, "Expected off, raised, high, highest or a "
				"nice value from -20 to 0");
		}
		nice = (int)v;
	}
	config->tw_focus_nice = nice;
	if (!config->reading) {
		tw_priority_refresh();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_screensaver_lock(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "screensaver_lock", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_screensaver_lock = parse_boolean(argv[0], config->tw_screensaver_lock);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_lock_command(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "lock_command", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	free(config->tw_lock_command);
	config->tw_lock_command = join_args(argv, argc);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* "end_task": kills the app of the window at once, as Windows' "End task". */
struct cmd_results *cmd_end_task(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "end_task", EXPECTED_EQUAL_TO, 0))) {
		return error;
	}
	struct sway_container *con = target_window();
	if (!con) {
		return cmd_results_new(CMD_FAILURE, "No window whose app to end");
	}
	char *err = NULL;
	if (!tw_end_task(con->view, &err)) {
		return result_from_error(err);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/*
 * "window_bar tilewin|app|toggle": the app of the window gets tileWin's title
 * bar instead of drawing its own, or its own again (windowbar.c).
 */
struct cmd_results *cmd_window_bar(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "window_bar", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	int want = strcasecmp(argv[0], "tilewin") == 0 ? 1 :
		strcasecmp(argv[0], "app") == 0 ? 0 :
		strcasecmp(argv[0], "toggle") == 0 ? -1 : -2;
	if (want == -2) {
		return cmd_results_new(CMD_INVALID, "Expected 'window_bar tilewin|app|toggle'");
	}
	struct sway_container *con = target_window();
	if (!con) {
		return cmd_results_new(CMD_FAILURE, "No window whose app to change");
	}
	char *err = NULL;
	if (!tw_windowbar_set(con->view, want, &err)) {
		return result_from_error(err);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* Decodes one UTF-8 character at *p, advancing it; 0 at the end or on a broken sequence. */
static uint32_t next_utf8(const char **p) {
	const unsigned char *s = (const unsigned char *)*p;
	if (!*s) {
		return 0;
	}
	int len = *s < 0x80 ? 1 : (*s & 0xe0) == 0xc0 ? 2 : (*s & 0xf0) == 0xe0 ? 3 :
		(*s & 0xf8) == 0xf0 ? 4 : 0;
	if (!len) {
		return 0;
	}
	uint32_t cp = len == 1 ? *s : *s & (0xff >> (len + 1));
	for (int i = 1; i < len; i++) {
		if ((s[i] & 0xc0) != 0x80) {
			return 0;
		}
		cp = (cp << 6) | (s[i] & 0x3f);
	}
	*p += len;
	return cp;
}

/*
 * The keyboard to type with: the seat's current one, else one of its keyboards
 * (the seat has none current after a virtual keyboard went away, until the next
 * real key press), else a stand-in with the default layout when the computer
 * has no keyboard at all. *standin tells the caller to take the stand-in off again.
 */
static struct wlr_keyboard *typing_keyboard(struct sway_seat *seat, bool *standin) {
	*standin = false;
	struct wlr_keyboard *kb = wlr_seat_get_keyboard(seat->wlr_seat);
	if (kb && kb->keymap) {
		return kb;
	}
	struct sway_seat_device *dev;
	wl_list_for_each(dev, &seat->devices, link) {
		if (dev->keyboard && dev->keyboard->wlr && dev->keyboard->wlr->keymap) {
			kb = dev->keyboard->wlr;
			if (kb->group) {
				kb = &kb->group->keyboard;
			}
			wlr_seat_set_keyboard(seat->wlr_seat, kb);
			return kb;
		}
	}
	static struct wlr_keyboard fallback;
	static bool ready;
	if (!ready) {
		static const struct wlr_keyboard_impl impl = { .name = "tilewin-type" };
		wlr_keyboard_init(&fallback, &impl, "tilewin-type");
		struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
		struct xkb_keymap *keymap = ctx ?
			xkb_keymap_new_from_names(ctx, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
		ready = keymap && wlr_keyboard_set_keymap(&fallback, keymap);
		xkb_keymap_unref(keymap);
		xkb_context_unref(ctx);
		if (!ready) {
			wlr_keyboard_finish(&fallback);
			return NULL;
		}
	}
	wlr_seat_set_keyboard(seat->wlr_seat, &fallback);
	*standin = true;
	return &fallback;
}

/*
 * Types keysyms into one window, with the keyboard layout in use, without
 * focusing it: the window gets the keyboard for exactly these keys and the
 * surface that had it (a window, or the lock screen) gets it back in the same
 * step, so no real key press can reach the window in between.
 */
static struct cmd_results *type_into(struct sway_container *con, const xkb_keysym_t *syms,
		size_t count) {
	struct sway_seat *seat = config->handler_context.seat ?
		config->handler_context.seat : input_manager_current_seat();
	struct wlr_seat *wlr_seat = seat ? seat->wlr_seat : NULL;
	struct wlr_surface *surface = con->view->surface;
	if (!surface) {
		return cmd_results_new(CMD_FAILURE, "The window has no surface to type into");
	}
	bool standin = false;
	struct wlr_keyboard *kb = wlr_seat ? typing_keyboard(seat, &standin) : NULL;
	if (!kb) {
		return cmd_results_new(CMD_FAILURE, "No keyboard to type with");
	}
	xkb_layout_index_t layout = kb->modifiers.group;
	struct tw_keystroke *keys = calloc(count ? count : 1, sizeof(*keys));
	if (!keys) {
		return cmd_results_new(CMD_FAILURE, "Out of memory");
	}
	for (size_t i = 0; i < count; i++) {
		if (!tw_keytype_find(kb->keymap, layout, syms[i], &keys[i])) {
			free(keys);
			if (standin) {
				wlr_seat_set_keyboard(wlr_seat, NULL);
			}
			char name[64];
			xkb_keysym_get_name(syms[i], name, sizeof(name));
			return cmd_results_new(CMD_FAILURE,
				"The keyboard layout in use has no key for '%s'", name);
		}
	}

	struct wlr_surface *prev = wlr_seat->keyboard_state.focused_surface;
	struct wlr_keyboard_modifiers none = { .group = layout };
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	uint32_t msec = (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
	if (prev != surface) {
		wlr_seat_keyboard_enter(wlr_seat, surface, NULL, 0, &none);
	}
	for (size_t i = 0; i < count; i++) {
		struct wlr_keyboard_modifiers mods = { .depressed = keys[i].mods, .group = layout };
		wlr_seat_keyboard_send_modifiers(wlr_seat, &mods);
		wlr_seat_keyboard_send_key(wlr_seat, msec, keys[i].keycode, WL_KEYBOARD_KEY_STATE_PRESSED);
		wlr_seat_keyboard_send_key(wlr_seat, msec, keys[i].keycode, WL_KEYBOARD_KEY_STATE_RELEASED);
	}
	wlr_seat_keyboard_send_modifiers(wlr_seat, &none);
	if (standin) {
		wlr_seat_set_keyboard(wlr_seat, NULL);
	}
	if (prev == surface) {
		wlr_seat_keyboard_send_modifiers(wlr_seat, standin ? &none : &kb->modifiers);
	} else if (prev) {
		if (standin) {
			wlr_seat_keyboard_enter(wlr_seat, prev, NULL, 0, &none);
		} else {
			wlr_seat_keyboard_enter(wlr_seat, prev, kb->keycodes, kb->num_keycodes, &kb->modifiers);
		}
	} else {
		wlr_seat_keyboard_clear_focus(wlr_seat);
	}
	free(keys);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_type_text(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "type_text", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	struct sway_container *con = target_window();
	if (!con) {
		return cmd_results_new(CMD_FAILURE, "No window to type into");
	}
	char *text = join_args(argv, argc);
	size_t cap = strlen(text) + 1, count = 0;
	xkb_keysym_t *syms = calloc(cap, sizeof(*syms));
	const char *p = text;
	uint32_t cp;
	while (syms && (cp = next_utf8(&p)) != 0) {
		syms[count++] = cp == '\n' ? XKB_KEY_Return : cp == '\t' ? XKB_KEY_Tab :
			xkb_utf32_to_keysym(cp);
	}
	bool broken = syms && *p;
	free(text);
	if (!syms || broken) {
		free(syms);
		return cmd_results_new(CMD_INVALID, "type_text: the text is not valid UTF-8");
	}
	struct cmd_results *res = type_into(con, syms, count);
	free(syms);
	return res;
}

struct cmd_results *cmd_type_key(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "type_key", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	struct sway_container *con = target_window();
	if (!con) {
		return cmd_results_new(CMD_FAILURE, "No window to type into");
	}
	xkb_keysym_t sym = xkb_keysym_from_name(argv[0], XKB_KEYSYM_CASE_INSENSITIVE);
	if (sym == XKB_KEY_NoSymbol) {
		return cmd_results_new(CMD_INVALID, "type_key: unknown key '%s'", argv[0]);
	}
	return type_into(con, &sym, 1);
}

struct cmd_results *cmd_not_responding(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "not_responding", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_not_responding = parse_boolean(argv[0], config->tw_not_responding);
	if (!config->reading) {
		tw_hung_config_changed();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* "30", "30s", "5m", "1h", or off / never / 0. */
static int parse_seconds(const char *text) {
	if (strcasecmp(text, "off") == 0 || strcasecmp(text, "never") == 0 ||
			strcasecmp(text, "disable") == 0 || strcasecmp(text, "no") == 0) {
		return 0;
	}
	char *end;
	long v = strtol(text, &end, 10);
	if (end == text || v < 0) {
		return -1;
	}
	if (strcasecmp(end, "m") == 0 || strcasecmp(end, "min") == 0) {
		v *= 60;
	} else if (strcasecmp(end, "h") == 0) {
		v *= 3600;
	} else if (*end && strcasecmp(end, "s") != 0) {
		return -1;
	}
	return v > 86400 ? 86400 : (int)v;
}

struct cmd_results *cmd_pause_minimized(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "pause_minimized", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	int seconds = parse_seconds(argv[0]);
	if (seconds < 0) {
		return cmd_results_new(CMD_INVALID, "Expected off or a time, e.g. 30, 30s, 5m");
	}
	config->tw_pause_minimized = seconds;
	if (!config->reading) {
		tw_pause_changed();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_pause_minimized_sound(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "pause_minimized_sound", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "keep") == 0 || strcasecmp(argv[0], "running") == 0) {
		config->tw_pause_keep_sound = true;
	} else if (strcasecmp(argv[0], "pause") == 0) {
		config->tw_pause_keep_sound = false;
	} else {
		return cmd_results_new(CMD_INVALID, "Expected 'pause_minimized_sound keep|pause'");
	}
	if (!config->reading) {
		tw_pause_changed();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* Adds apps to a list; "none" empties it (a config line per app is fine too). */
static void add_apps(list_t *list, int argc, char **argv) {
	for (int i = 0; i < argc; i++) {
		if (strcasecmp(argv[i], "none") == 0) {
			while (list->length) {
				free(list->items[list->length - 1]);
				list_del(list, list->length - 1);
			}
			continue;
		}
		list_add(list, strdup(argv[i]));
	}
}

struct cmd_results *cmd_pause_minimized_except(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "pause_minimized_except", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	add_apps(config->tw_pause_except, argc, argv);
	if (!config->reading) {
		tw_pause_changed();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_remember_windows(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "remember_windows", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->tw_remember_places = parse_boolean(argv[0], config->tw_remember_places);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_remember_windows_except(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "remember_windows_except", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	add_apps(config->tw_remember_except, argc, argv);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* "magnifier Alt": scrolling with that key held zooms the screen; off turns it off. */
struct cmd_results *cmd_magnifier(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "magnifier", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	uint32_t mask = 0;
	if (strcasecmp(argv[0], "off") != 0 && strcasecmp(argv[0], "none") != 0 &&
			strcasecmp(argv[0], "disable") != 0) {
		list_t *names = split_string(argv[0], "+");
		for (int j = 0; j < names->length; j++) {
			uint32_t mod = get_modifier_mask_by_name(names->items[j]);
			if (!mod) {
				list_free_items_and_destroy(names);
				return cmd_results_new(CMD_INVALID, "Unknown modifier '%s', expected off or "
					"Alt, Super, Ctrl, Shift (joined with +)", argv[0]);
			}
			mask |= mod;
		}
		list_free_items_and_destroy(names);
	}
	config->tw_magnifier_modifier = mask;
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/* "magnify in|out|off|<factor>": zooms the screen around the pointer. */
struct cmd_results *cmd_magnify(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "magnify", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *err = NULL;
	if (!tw_magnify_command(argv[0], &err)) {
		return result_from_error(err);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

static bool has_id(struct sway_container *con, void *data) {
	return con->node.id == *(size_t *)data;
}

/*
 * "peek <con_id>|desktop|off": for a moment only that window (or only the
 * desktop) is shown, the others as outlines of glass. The taskbar uses it
 * while the pointer rests on a window's preview or on "Show desktop".
 */
struct cmd_results *cmd_peek(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "peek", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "off") == 0) {
		tw_peek(NULL, false);
	} else if (strcasecmp(argv[0], "desktop") == 0) {
		tw_peek(NULL, true);
	} else {
		char *end;
		size_t id = strtoull(argv[0], &end, 10);
		struct sway_container *con = *end ? NULL : root_find_container(has_id, &id);
		if (!con || !con->view) {
			return cmd_results_new(CMD_INVALID, "Expected 'peek <window id>|desktop|off'");
		}
		tw_peek(con, false);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/*
 * "popup toggle <name>": the app popup of that name in popups.conf comes, or
 * goes when it has the focus (appopup.c).
 */
struct cmd_results *cmd_popup(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "popup", EXPECTED_EQUAL_TO, 2))) {
		return error;
	}
	if (strcasecmp(argv[0], "toggle") != 0) {
		return cmd_results_new(CMD_INVALID, "Expected 'popup toggle <name>'");
	}
	char *why = NULL;
	if (!tw_appopup_toggle(argv[1], &why)) {
		struct cmd_results *res = cmd_results_new(CMD_FAILURE, "%s", why ? why : "failed");
		free(why);
		return res;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
