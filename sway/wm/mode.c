#include <json.h>
#include <malloc.h>
#include <math.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_scene.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/desktop/transaction.h"
#include "sway/output.h"
#include "sway/ipc-server.h"
#include "sway/server.h"
#include "sway/tilewin.h"
#include "sway/tree/arrange.h"
#include "sway/tree/root.h"
#include "log.h"
#include "tw_accent.h"
#include "stringop.h"
#include "tw_desktop.h"
#include "tw_paths.h"
#include "tilewin-version.h"

enum tw_mode tw_mode = TW_MODE_WINDOW;
struct tw_theme *tw_theme = NULL;
int tw_theme_generation = 1;

static enum tw_mode pending_mode;
static struct tw_theme *pending_theme; // theme of the mode switched to
static int wallpaper_generation = 1;

const char *tw_mode_name(enum tw_mode mode) {
	return mode == TW_MODE_WINDOW ? "window" : "tile";
}

bool tw_parse_mode(const char *name, enum tw_mode *mode) {
	if (strcasecmp(name, "window") == 0 || strcasecmp(name, "windows") == 0) {
		*mode = TW_MODE_WINDOW;
		return true;
	}
	if (strcasecmp(name, "tile") == 0 || strcasecmp(name, "tiling") == 0) {
		*mode = TW_MODE_TILE;
		return true;
	}
	return false;
}

bool tw_is_window_mode(void) {
	return tw_mode == TW_MODE_WINDOW;
}

static char *mode_state_path(void) {
	char *dir = tw_state_dir();
	if (!dir) {
		return NULL;
	}
	char *path = format_str("%s/mode", dir);
	free(dir);
	return path;
}

static void save_mode(void) {
	char *path = mode_state_path();
	if (path) {
		char *content = format_str("%s\n", tw_mode_name(tw_mode));
		tw_write_string(path, content);
		free(content);
		free(path);
	}
}

static struct tw_theme *load_theme_or_fallback(const char *name) {
	char *error = NULL;
	struct tw_theme *theme = tw_theme_load(name, &error);
	if (!theme) {
		sway_log(SWAY_ERROR, "Failed to load theme '%s': %s", name,
			error ? error : "unknown error");
		free(error);
		error = NULL;
		if (strcmp(name, TW_DEFAULT_THEME) != 0) {
			theme = tw_theme_load(TW_DEFAULT_THEME, &error);
			free(error);
		}
	}
	if (!theme) {
		// built-in renderer defaults still work without any keys
		theme = calloc(1, sizeof(*theme));
		theme->kv = create_list();
		theme->name = strdup(TW_DEFAULT_THEME);
		theme->title = strdup("Windows 10 (built-in)");
		theme->style = strdup("win10");
	}
	return theme;
}

static void apply_app_color_scheme(bool dark);
static void apply_app_icons(void);

void tw_init(const char *mode_override) {
	enum tw_mode mode = TW_MODE_WINDOW;
	if (mode_override) {
		if (!tw_parse_mode(mode_override, &mode)) {
			sway_log(SWAY_ERROR, "Unknown mode '%s', using window mode", mode_override);
		}
	} else {
		char *path = mode_state_path();
		char *saved = path ? tw_read_first_line(path) : NULL;
		if (saved) {
			tw_parse_mode(saved, &mode);
		}
		free(saved);
		free(path);
	}
	tw_mode = mode;

	char *name = tw_theme_mode_name(tw_mode_name(tw_mode));
	tw_theme = load_theme_or_fallback(name);
	free(name);
	// the taskbar and tools read the active theme from current-theme
	tw_theme_save_current(tw_theme->name);
	char *icons = tw_theme_icon_dir(tw_theme);
	tw_icon_set_theme_dir(icons);
	free(icons);
	if (tw_color_scheme_is_set() || tw_theme_str(tw_theme, "scheme", NULL)) {
		// apps may have been changed by another desktop since the last session;
		// a theme of one scheme only (Windows XP dark) makes them follow it
		apply_app_color_scheme(tw_theme->dark);
	}
	apply_app_icons();
	sway_log(SWAY_INFO, "tileWin starting in %s mode with theme %s",
		tw_mode_name(tw_mode), tw_theme->name);
}

void tw_fini(void) {
	tw_power_fini();
	tw_pointer_fini(); // (done already before the scene went, nothing left)
	tw_animate_fini();
	tw_icon_cache_clear();
	tw_theme_free(tw_theme);
	tw_theme = NULL;
}

void tw_load_theme_tile_config(struct sway_config *cfg) {
	if (!tw_theme || !tw_theme->dir) {
		return;
	}
	char *path = tw_theme_file(tw_theme, "tile.conf");
	if (access(path, R_OK) == 0) {
		load_include_configs(path, cfg, &cfg->swaynag_config_errors);
	}
	free(path);
}

/*
 * The taskbar menu, Ctrl+Shift+Escape and the CPU flyout all open $taskmanager.
 * When it names a program nobody has installed, all three do nothing at all and
 * say nothing either, so a name that is not in PATH is swapped for the best one
 * that is: a task manager with a window of its own, or else one in a terminal.
 */
static char *first_word(const char *value) {
	if (!value) {
		return NULL;
	}
	while (*value == ' ' || *value == '\t') {
		value++;
	}
	size_t n = strcspn(value, " \t");
	return n ? strndup(value, n) : NULL;
}

static const char *first_in_path(const char *const *names, size_t count) {
	for (size_t i = 0; i < count; i++) {
		if (tw_in_path(names[i])) {
			return names[i];
		}
	}
	return NULL;
}

void tw_fix_task_manager(struct sway_config *cfg) {
	if (!cfg || !cfg->symbols) {
		return;
	}
	struct sway_variable *task = NULL, *term = NULL;
	for (int i = 0; i < cfg->symbols->length; i++) {
		struct sway_variable *var = cfg->symbols->items[i];
		if (strcmp(var->name, "$taskmanager") == 0) {
			task = var;
		} else if (strcmp(var->name, "$term") == 0) {
			term = var;
		}
	}
	if (!task || !task->value) {
		return;
	}
	char *program = first_word(task->value);
	bool installed = program && tw_in_path(program);
	free(program);
	if (installed) {
		return;
	}

	static const char *const windowed[] = {
		"plasma-systemmonitor", "gnome-system-monitor", "xfce4-taskmanager",
		"mate-system-monitor", "lxqt-taskmanager", "lxtask",
	};
	static const char *const in_terminal[] = { "btop", "htop", "top" };
	const char *found = first_in_path(windowed, sizeof(windowed) / sizeof(windowed[0]));
	char *replacement = NULL;
	if (found) {
		replacement = strdup(found);
	} else {
		const char *monitor =
			first_in_path(in_terminal, sizeof(in_terminal) / sizeof(in_terminal[0]));
		char *terminal = term ? first_word(term->value) : NULL;
		if (monitor && terminal && tw_in_path(terminal)) {
			replacement = format_str("%s -e %s", term->value, monitor);
		}
		free(terminal);
	}
	if (!replacement) {
		return;
	}
	sway_log(SWAY_INFO, "$taskmanager '%s' is not installed: opening '%s' instead",
		task->value, replacement);
	// bindings had the old name put in when the config was read
	char *was = format_str("exec %s", task->value);
	char *now = format_str("exec %s", replacement);
	for (int m = 0; m < cfg->modes->length; m++) {
		struct sway_mode *mode = cfg->modes->items[m];
		for (int i = 0; i < mode->keysym_bindings->length; i++) {
			struct sway_binding *binding = mode->keysym_bindings->items[i];
			if (binding->command && strcmp(binding->command, was) == 0) {
				free(binding->command);
				binding->command = strdup(now);
			}
		}
	}
	free(was);
	free(now);
	free(task->value);
	task->value = replacement;
}

/* An Exec line as a command: its field codes (%U, %f, ...) left out. */
static char *exec_command(const char *exec) {
	char *out = calloc(1, strlen(exec) + 1);
	char *o = out;
	for (const char *p = exec; *p; p++) {
		if (p[0] == '%' && p[1]) {
			if (p[1] == '%') {
				*o++ = '%';
			}
			p++;
			continue;
		}
		*o++ = *p;
	}
	while (o > out && (o[-1] == ' ' || o[-1] == '\t')) {
		*--o = '\0';
	}
	return out;
}

void tw_fix_file_manager(struct sway_config *cfg) {
	if (!cfg || !cfg->symbols) {
		return;
	}
	struct sway_variable *files = NULL;
	for (int i = 0; i < cfg->symbols->length; i++) {
		struct sway_variable *var = cfg->symbols->items[i];
		if (strcmp(var->name, "$filemanager") == 0) {
			files = var;
		}
	}
	if (!files || !files->value) {
		return;
	}
	char *program = first_word(files->value);
	bool installed = program && tw_in_path(program);
	free(program);
	if (installed) {
		return;
	}
	// the one chosen for folders, else one of the usual ones that is there
	char *replacement = NULL;
	char *exec = tw_folder_default_exec();
	if (exec) {
		char *command = exec_command(exec);
		char *first = first_word(command);
		if (first && tw_in_path(first)) {
			replacement = command;
			command = NULL;
		}
		free(first);
		free(command);
		free(exec);
	}
	static const char *const known[] = {
		"nautilus", "dolphin", "nemo", "caja", "pcmanfm-qt", "pcmanfm", "thunar",
		"failbrauwser", "spacefm", "konqueror",
	};
	const char *found = replacement ? NULL : first_in_path(known, sizeof(known) / sizeof(known[0]));
	if (found) {
		replacement = strdup(found);
	}
	if (!replacement) {
		return;
	}
	sway_log(SWAY_INFO, "$filemanager '%s' is not installed: opening '%s' instead",
		files->value, replacement);
	char *was = format_str("exec %s", files->value);
	char *now = format_str("exec %s", replacement);
	for (int m = 0; m < cfg->modes->length; m++) {
		struct sway_mode *mode = cfg->modes->items[m];
		for (int i = 0; i < mode->keysym_bindings->length; i++) {
			struct sway_binding *binding = mode->keysym_bindings->items[i];
			if (binding->command && strcmp(binding->command, was) == 0) {
				free(binding->command);
				binding->command = strdup(now);
			}
		}
	}
	free(was);
	free(now);
	free(files->value);
	files->value = replacement;
}

void tw_add_default_bindings(struct sway_config *cfg) {
	static const char *defaults[][2] = {
		{ "XF86AudioRaiseVolume", "volume-up" },
		{ "XF86AudioLowerVolume", "volume-down" },
		{ "XF86AudioMute", "mute" },
		{ "XF86AudioMicMute", "mic-mute" },
		{ "XF86MonBrightnessUp", "brightness-up" },
		{ "XF86MonBrightnessDown", "brightness-down" },
		{ "XF86AudioPlay", "play-pause" },
		{ "XF86AudioPause", "play-pause" },
		{ "XF86AudioNext", "next" },
		{ "XF86AudioPrev", "previous" },
		{ "XF86AudioStop", "stop" },
	};
	if (!cfg->modes || cfg->modes->length == 0) {
		return;
	}
	struct sway_mode *mode = cfg->modes->items[0]; // "default"
	for (int j = 0; j < mode->keysym_bindings->length; j++) {
		struct sway_binding *binding = mode->keysym_bindings->items[j];
		// configs from before the task view bound Win+Tab to Alt+Tab
		if (binding->modifiers == WLR_MODIFIER_LOGO && binding->keys->length == 1 &&
				*(xkb_keysym_t *)binding->keys->items[0] == XKB_KEY_Tab &&
				binding->command && strcmp(binding->command, "alttab next") == 0) {
			free(binding->command);
			binding->command = strdup("taskview");
		}
		// and the lock screen to swaylock, which may not be installed
		if (binding->command && strncmp(binding->command, "exec swaylock", 13) == 0 &&
				!tw_in_path("swaylock")) {
			free(binding->command);
			binding->command = strdup("exec tilewin-lock -f");
		}
		// and Ctrl+Alt+Delete to a tilewin-nag log out question
		if (binding->modifiers == (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT) &&
				binding->command && strstr(binding->command, "Log out of tileWin?")) {
			free(binding->command);
			binding->command = strdup("panel shutdown");
		}
	}
	struct sway_mode *current = cfg->current_mode;
	cfg->current_mode = mode;
	for (size_t i = 0; i < sizeof(defaults) / sizeof(defaults[0]); i++) {
		xkb_keysym_t sym = xkb_keysym_from_name(defaults[i][0], XKB_KEYSYM_NO_FLAGS);
		bool bound = false;
		for (int j = 0; j < mode->keysym_bindings->length && !bound; j++) {
			struct sway_binding *binding = mode->keysym_bindings->items[j];
			bound = binding->modifiers == 0 && binding->keys->length == 1 &&
				*(xkb_keysym_t *)binding->keys->items[0] == sym;
		}
		if (bound) {
			continue;
		}
		char *cmd = format_str("bindsym --locked --no-warn %s exec tilewin-media %s",
			defaults[i][0], defaults[i][1]);
		struct cmd_results *result = config_command(cmd, NULL);
		if (result && result->status != CMD_SUCCESS) {
			sway_log(SWAY_ERROR, "Default binding '%s' failed: %s", cmd,
				result->error ? result->error : "?");
		}
		free_cmd_results(result);
		free(cmd);
	}
	// Ctrl+Alt+Delete: the shut down dialog of the theme
	bool del_bound = false;
	for (int j = 0; j < mode->keysym_bindings->length && !del_bound; j++) {
		struct sway_binding *binding = mode->keysym_bindings->items[j];
		del_bound = binding->modifiers == (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT) &&
			binding->keys->length == 1 &&
			*(xkb_keysym_t *)binding->keys->items[0] == XKB_KEY_Delete;
	}
	if (!del_bound) {
		struct cmd_results *result =
			config_command("bindsym --no-warn Control+Mod1+Delete panel shutdown", NULL);
		free_cmd_results(result);
	}
	// Win+Page Up maximizes and Win+Page Down minimizes in window mode
	static const char *window_keys[][2] = {
		{ "Prior", "maximize enable" },
		{ "Next", "minimize enable" },
		{ "n", "panel notifications" },
		{ "a", "panel quicksettings" },
		{ "v", "panel clipboard" },
		{ "period", "panel emoji" },
		{ "semicolon", "panel emoji" },
	};
	for (size_t i = 0; tw_mode == TW_MODE_WINDOW && i < sizeof(window_keys) / sizeof(window_keys[0]); i++) {
		xkb_keysym_t sym = xkb_keysym_from_name(window_keys[i][0], XKB_KEYSYM_NO_FLAGS);
		bool bound = false;
		for (int j = 0; j < mode->keysym_bindings->length && !bound; j++) {
			struct sway_binding *binding = mode->keysym_bindings->items[j];
			bound = binding->modifiers == WLR_MODIFIER_LOGO && binding->keys->length == 1 &&
				*(xkb_keysym_t *)binding->keys->items[0] == sym;
		}
		if (!bound) {
			char *cmd = format_str("bindsym --no-warn Mod4+%s %s", window_keys[i][0],
				window_keys[i][1]);
			free_cmd_results(config_command(cmd, NULL));
			free(cmd);
		}
	}
	// Win+Shift+Up/Down: the window to the screen above or below, as Left and
	// Right of windowmode.conf take it beside; configs older than these keys
	// get them too
	static const char *const output_keys[][2] = {
		{ "Up", "move output up" },
		{ "Down", "move output down" },
	};
	for (size_t i = 0; tw_mode == TW_MODE_WINDOW && i < sizeof(output_keys) / sizeof(output_keys[0]); i++) {
		xkb_keysym_t sym = xkb_keysym_from_name(output_keys[i][0], XKB_KEYSYM_NO_FLAGS);
		bool bound = false;
		for (int j = 0; j < mode->keysym_bindings->length && !bound; j++) {
			struct sway_binding *binding = mode->keysym_bindings->items[j];
			bound = binding->modifiers == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT) &&
				binding->keys->length == 1 &&
				*(xkb_keysym_t *)binding->keys->items[0] == sym;
		}
		if (!bound) {
			char *cmd = format_str("bindsym --no-warn Mod4+Shift+%s %s", output_keys[i][0],
				output_keys[i][1]);
			free_cmd_results(config_command(cmd, NULL));
			free(cmd);
		}
	}
	// Win+Shift+S: the snipping toolbar
	bool snip_bound = false;
	for (int j = 0; j < mode->keysym_bindings->length && !snip_bound; j++) {
		struct sway_binding *binding = mode->keysym_bindings->items[j];
		xkb_keysym_t key = binding->keys->length == 1 ?
			*(xkb_keysym_t *)binding->keys->items[0] : XKB_KEY_NoSymbol;
		snip_bound = binding->modifiers == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT) &&
			(key == XKB_KEY_s || key == XKB_KEY_S);
	}
	if (tw_mode == TW_MODE_WINDOW && !snip_bound) {
		free_cmd_results(config_command("bindsym --no-warn Mod4+Shift+s panel snip", NULL));
	}
	// the list of keyboard shortcuts, in both modes
	static const char *const list_keys[] = { "slash", "F1" };
	for (size_t i = 0; i < sizeof(list_keys) / sizeof(list_keys[0]); i++) {
		xkb_keysym_t sym = xkb_keysym_from_name(list_keys[i], XKB_KEYSYM_NO_FLAGS);
		bool bound = false;
		for (int j = 0; j < mode->keysym_bindings->length && !bound; j++) {
			struct sway_binding *binding = mode->keysym_bindings->items[j];
			bound = binding->modifiers == WLR_MODIFIER_LOGO && binding->keys->length == 1 &&
				*(xkb_keysym_t *)binding->keys->items[0] == sym;
		}
		if (!bound) {
			char *cmd = format_str("bindsym --no-warn Mod4+%s panel shortcuts", list_keys[i]);
			free_cmd_results(config_command(cmd, NULL));
			free(cmd);
		}
	}
	// three finger touchpad swipes, unless the config binds one itself
	bool swipe_bound = false;
	for (int j = 0; j < mode->gesture_bindings->length && !swipe_bound; j++) {
		struct sway_gesture_binding *binding = mode->gesture_bindings->items[j];
		swipe_bound = binding->gesture.type == GESTURE_TYPE_SWIPE &&
			(binding->gesture.fingers == 3 || binding->gesture.fingers == GESTURE_FINGERS_ANY);
	}
	static const char *swipes[][2] = {
		{ "up", "taskview" },
		{ "left", "workspace next_on_output" },
		{ "right", "workspace prev_on_output" },
		{ "down", "showdesktop" },
	};
	size_t swipe_count = sizeof(swipes) / sizeof(swipes[0]) - (tw_mode == TW_MODE_WINDOW ? 0 : 1);
	for (size_t i = 0; !swipe_bound && i < swipe_count; i++) {
		char *cmd = format_str("bindgesture --no-warn swipe:3:%s %s", swipes[i][0], swipes[i][1]);
		free_cmd_results(config_command(cmd, NULL));
		free(cmd);
	}
	cfg->current_mode = current;
}

json_object *tw_describe_state(void) {
	json_object *obj = json_object_new_object();
	json_object_object_add(obj, "mode", json_object_new_string(tw_mode_name(tw_mode)));
	json_object_object_add(obj, "magnify", json_object_new_double(tw_magnify_level()));
	json_object_object_add(obj, "peek", json_object_new_boolean(tw_peek_active()));
	json_object_object_add(obj, "theme",
		json_object_new_string(tw_theme ? tw_theme->name : ""));
	for (int i = 0; i < 2; i++) {
		const char *mode = i == 0 ? "window" : "tile";
		char *name = tw_theme_mode_name(mode);
		char *key = format_str("theme_%s", mode);
		json_object_object_add(obj, key, json_object_new_string(name));
		free(key);
		free(name);
	}
	json_object_object_add(obj, "theme_title",
		json_object_new_string(tw_theme && tw_theme->title ? tw_theme->title : ""));
	json_object_object_add(obj, "battery_saver",
		json_object_new_boolean(tw_battery_saver_active()));
	json_object_object_add(obj, "keep_awake", json_object_new_boolean(tw_keep_awake()));
	json_object_object_add(obj, "locked", json_object_new_boolean(server.session_lock.lock != NULL));
	json_object_object_add(obj, "color_scheme",
		json_object_new_string(tw_theme && tw_theme->dark ? "dark" : "light"));
	json_object_object_add(obj, "theme_style",
		json_object_new_string(tw_theme && tw_theme->style ? tw_theme->style : ""));
	json_object_object_add(obj, "theme_dir",
		tw_theme && tw_theme->dir ? json_object_new_string(tw_theme->dir) : NULL);
	json_object_object_add(obj, "data_dir", json_object_new_string(tw_data_dir()));
	json_object_object_add(obj, "version", json_object_new_string(SWAY_VERSION));
	json_object_object_add(obj, "panel_pid", json_object_new_int(tw_panel_pid()));
	struct sway_output *main_output = root ? tw_main_output() : NULL;
	json_object_object_add(obj, "main_output",
		json_object_new_string(main_output ? main_output->wlr_output->name : ""));
	json_object_object_add(obj, "double_click_time",
		json_object_new_int(config ? config->tw_double_click_time : 400));
	return obj;
}

static void emit_state_event(const char *change) {
	ipc_event_tilewin(change, tw_describe_state());
}

/* The taskbar opens desktop icons with a double-click too, so it is told. */
void tw_double_click_time_changed(void) {
	if (config && config->active && !config->reading) {
		emit_state_event("settings");
	}
}

void tw_after_reload(void) {
	tw_wallpaper_invalidate();
	tw_panel_config_reloaded();
	apply_app_icons();
	tw_power_config_changed();
	tw_main_output_changed();
	tw_priority_refresh(); // (a setting taken out of the config is off now)
	tw_hung_config_changed();
	tw_pause_changed();
}

static void mark_container_dirty(struct sway_container *con, void *data);

/* Makes theme the active theme; the config has to be reloaded afterwards. */
static void apply_theme(struct tw_theme *theme) {
	struct tw_theme *old = tw_theme;
	tw_theme = theme;
	if (old && old != theme && old->dark != theme->dark) {
		// to or from a theme of one scheme only: apps follow it
		apply_app_color_scheme(theme->dark);
	}
	if (old != theme) {
		tw_theme_free(old);
	}
	tw_theme_generation++;
	char *icons = tw_theme_icon_dir(theme);
	tw_icon_set_theme_dir(icons);
	free(icons);
	tw_icon_cache_clear();
	tw_theme_save_current(theme->name);
}

static void do_mode_switch(void *data) {
	enum tw_mode mode = pending_mode;
	struct tw_theme *theme = pending_theme;
	pending_theme = NULL;
	if (mode == tw_mode) {
		tw_theme_free(theme);
		return;
	}
	tw_mode = mode;
	save_mode();
	if (theme) {
		apply_theme(theme);
	}
	reload_config_now();
	if (mode == TW_MODE_WINDOW) {
		tw_convert_to_window_mode();
	} else {
		tw_convert_to_tile_mode();
	}
	tw_reset_borders();
	if (theme) {
		root_for_each_container(mark_container_dirty, NULL);
	}
	arrange_root();
	transaction_commit_dirty();
	emit_state_event("mode");
	if (theme) {
		emit_state_event("theme");
	}
}

bool tw_request_mode(enum tw_mode mode, char **error) {
	if (mode == tw_mode) {
		return true;
	}
	// every mode switches to the theme it used last
	char *name = tw_theme_mode_name(tw_mode_name(mode));
	struct tw_theme *theme = NULL;
	if (!tw_theme || strcmp(name, tw_theme->name) != 0) {
		char *theme_error = NULL;
		theme = tw_theme_load(name, &theme_error);
		if (!theme) {
			sway_log(SWAY_ERROR, "Keeping the theme, cannot load '%s': %s", name,
				theme_error ? theme_error : "unknown error");
		}
		free(theme_error);
	}
	free(name);

	const char *path = config->user_config_path ? config->current_config_path : NULL;
	enum tw_mode old = tw_mode;
	struct tw_theme *old_theme = tw_theme;
	tw_mode = mode;
	if (theme) {
		tw_theme = theme;
	}
	bool valid = load_main_config(path, true, true);
	if (!valid && theme) {
		// the mode's config may have errors with that theme: keep the current one
		tw_theme = old_theme;
		tw_theme_free(theme);
		theme = NULL;
		valid = load_main_config(path, true, true);
	}
	tw_mode = old;
	tw_theme = old_theme;
	if (!valid) {
		tw_theme_free(theme);
		*error = format_str("The %s mode config has errors, not switching",
			tw_mode_name(mode));
		return false;
	}
	tw_theme_free(pending_theme);
	pending_theme = theme;
	pending_mode = mode;
	wl_event_loop_add_idle(server.wl_event_loop, do_mode_switch, NULL);
	return true;
}

static void mark_container_dirty(struct sway_container *con, void *data) {
	con->tw.frame_cache.valid = false;
	node_set_dirty(&con->node);
}

static void do_theme_switch(void *data) {
	reload_config_now();
	root_for_each_container(mark_container_dirty, NULL);
	arrange_root();
	transaction_commit_dirty();
	emit_state_event("theme");
}

/* Runs tilewin-color-scheme so GTK, GNOME and KDE apps follow the scheme. */
static void apply_app_color_scheme(bool dark) {
	pid_t pid = fork();
	if (pid == 0) {
		setsid();
		if (fork() == 0) {
			execlp("tilewin-color-scheme", "tilewin-color-scheme", dark ? "dark" : "light",
				(char *)NULL);
			_exit(127);
		}
		_exit(0);
	} else if (pid > 0) {
		waitpid(pid, NULL, 0);
	}
}

/*
 * Runs tilewin-app-icons so file managers and other apps use the theme's
 * icons (or the icon theme it names), unless turned off.
 */
static void apply_app_icons(void) {
	if (!tw_theme || getenv("TILEWIN_NO_APP_TWEAKS")) {
		return;
	}
	char *dir = tw_theme_icon_dir(tw_theme);
	const char *set = tw_theme_str(tw_theme, "icons.set", tw_theme->name);
	const char *fallback = tw_theme_str(tw_theme, "icons.theme", NULL);
	if (!fallback || strcmp(fallback, "hicolor") == 0) {
		fallback = "-";
	}
	const char *title = tw_theme->title ? tw_theme->title : tw_theme->name;
	pid_t pid = fork();
	if (pid == 0) {
		setsid();
		if (fork() == 0) {
			execlp("tilewin-app-icons", "tilewin-app-icons", "apply", set, dir ? dir : "-",
				fallback, title, (char *)NULL);
			_exit(127);
		}
		_exit(0);
	} else if (pid > 0) {
		waitpid(pid, NULL, 0);
	}
	free(dir);
}

bool tw_set_color_scheme(bool dark, char **error) {
	if (!tw_color_scheme_save(dark)) {
		*error = strdup("Cannot save the color scheme");
		return false;
	}
	if (!tw_theme || !tw_theme_str(tw_theme, "scheme", NULL)) {
		apply_app_color_scheme(dark); // a theme of one scheme only keeps it
	}
	return tw_request_theme(tw_theme ? tw_theme->name : TW_DEFAULT_THEME, error);
}

bool tw_request_theme(const char *name, char **error) {
	struct tw_theme *theme = tw_theme_load(name, error);
	if (!theme) {
		return false;
	}
	struct tw_theme *old = tw_theme;
	tw_theme = theme;
	const char *path = config->user_config_path ? config->current_config_path : NULL;
	if (!load_main_config(path, true, true)) {
		tw_theme = old;
		tw_theme_free(theme);
		*error = strdup("Config has errors with this theme, not switching");
		return false;
	}
	tw_theme = old;
	// save for the mode before current-theme changes, the other mode keeps its theme
	tw_theme_save_mode(tw_mode_name(tw_mode), theme->name);
	apply_theme(theme);
	wl_event_loop_add_idle(server.wl_event_loop, do_theme_switch, NULL);
	return true;
}

bool tw_set_mode_theme(enum tw_mode mode, const char *name, char **error) {
	if (mode == tw_mode) {
		return tw_request_theme(name, error);
	}
	struct tw_theme *theme = tw_theme_load(name, error);
	if (!theme) {
		return false;
	}
	bool ok = tw_theme_save_mode(tw_mode_name(mode), theme->name);
	tw_theme_free(theme);
	if (!ok) {
		*error = strdup("Cannot save the theme");
		return false;
	}
	emit_state_event("theme");
	return true;
}

/* ---------- wallpaper ---------- */

enum wallpaper_type {
	WALLPAPER_NONE,
	WALLPAPER_SOLID,
	WALLPAPER_GRADIENT,
	WALLPAPER_IMAGE,
};

struct wallpaper_spec {
	enum wallpaper_type type;
	uint32_t color1, color2;
	bool vertical;
	char *image;
	char *mode; // fill, fit, stretch, center, tile
};

static void wallpaper_spec_finish(struct wallpaper_spec *spec) {
	free(spec->image);
	free(spec->mode);
}

static enum wallpaper_type parse_type(const char *s) {
	if (!s || strcasecmp(s, "none") == 0) {
		return WALLPAPER_NONE;
	}
	if (strcasecmp(s, "solid") == 0 || strcasecmp(s, "color") == 0) {
		return WALLPAPER_SOLID;
	}
	if (strcasecmp(s, "gradient") == 0) {
		return WALLPAPER_GRADIENT;
	}
	if (strcasecmp(s, "image") == 0) {
		return WALLPAPER_IMAGE;
	}
	return WALLPAPER_NONE;
}

/* The wallpaper a screen has of its own, else the one of every screen. */
static const char *wallpaper_of(struct sway_output *output) {
	if (!config) {
		return NULL;
	}
	char id[256];
	output_get_identifier(id, sizeof(id), output);
	for (int i = 0; config->tw_output_wallpapers && i < config->tw_output_wallpapers->length; i++) {
		struct tw_output_wallpaper *ow = config->tw_output_wallpapers->items[i];
		if (strcmp(ow->output, output->wlr_output->name) == 0 || strcmp(ow->output, id) == 0) {
			return ow->wallpaper;
		}
	}
	return config->tw_wallpaper;
}

static void wallpaper_spec_get(struct wallpaper_spec *spec, struct sway_output *output) {
	memset(spec, 0, sizeof(*spec));
	spec->color1 = 0x000000ff;
	const char *override = wallpaper_of(output);
	if (override && strcasecmp(override, "theme") != 0) {
		int argc = 0;
		char **argv = split_args(override, &argc);
		spec->type = argc > 0 ? parse_type(argv[0]) : WALLPAPER_NONE;
		if (spec->type == WALLPAPER_SOLID || spec->type == WALLPAPER_GRADIENT) {
			if (argc > 1) {
				tw_parse_color(argv[1], &spec->color1);
			}
			spec->color2 = spec->color1;
			if (argc > 2) {
				tw_parse_color(argv[2], &spec->color2);
			}
			spec->vertical = !(argc > 3 && strcasecmp(argv[3], "horizontal") == 0);
		} else if (spec->type == WALLPAPER_IMAGE && argc > 1) {
			spec->image = tw_expand_home(argv[1]);
			spec->mode = strdup(argc > 2 ? argv[2] : "fill");
			if (argc > 3) {
				tw_parse_color(argv[3], &spec->color1);
			}
		}
		free_argv(argc, argv);
		return;
	}
	// ~/.config/tileWin/wallpapers/<theme>.<ext> replaces the theme's wallpaper
	char *config_dir = tw_config_dir();
	static const char *exts[] = { "jpg", "jpeg", "png", "webp", "svg" };
	for (size_t i = 0; config_dir && tw_theme && i < sizeof(exts) / sizeof(exts[0]); i++) {
		char *path = format_str("%s/wallpapers/%s.%s", config_dir, tw_theme->name, exts[i]);
		if (access(path, R_OK) == 0) {
			spec->type = WALLPAPER_IMAGE;
			spec->image = path;
			spec->mode = strdup("fill");
			spec->color1 = tw_theme_color(tw_theme, "wallpaper.color", 0x000000ff);
			free(config_dir);
			return;
		}
		free(path);
	}
	free(config_dir);
	spec->type = parse_type(tw_theme_str(tw_theme, "wallpaper.type", "solid"));
	spec->color1 = tw_theme_color(tw_theme, "wallpaper.color", 0x3a6ea5ff);
	spec->color2 = tw_theme_color(tw_theme, "wallpaper.color2", spec->color1);
	spec->vertical = strcasecmp(tw_theme_str(tw_theme, "wallpaper.direction", "vertical"),
		"horizontal") != 0;
	const char *image = tw_theme_str(tw_theme, "wallpaper.image", NULL);
	if (image) {
		if (image[0] == '/' || image[0] == '~' || !tw_theme->dir) {
			spec->image = tw_expand_home(image);
		} else {
			spec->image = tw_theme_file(tw_theme, image);
		}
	}
	spec->mode = strdup(tw_theme_str(tw_theme, "wallpaper.mode", "fill"));
}

/*
 * Renders a wallpaper at the output's pixel size. The result is cached as a
 * PNG in ~/.cache/tileWin so SVG wallpapers are only rendered once per size.
 */
static cairo_surface_t *wallpaper_render_cached(const char *path, int width, int height) {
	// very large outputs are upscaled from at most 3840 pixels wide
	if (width > 3840) {
		height = height * 3840 / width;
		width = 3840;
	}
	struct stat st;
	if (stat(path, &st) != 0) {
		return NULL;
	}
	unsigned long hash = 5381;
	for (const char *p = path; *p; p++) {
		hash = hash * 33 + (unsigned char)*p;
	}
	hash = hash * 33 + (unsigned long)st.st_mtime;
	hash = hash * 33 + (unsigned long)st.st_size;

	char *cache_dir = tw_cache_dir();
	char *cache = cache_dir ? format_str("%s/wallpapers/%lx-%dx%d.png", cache_dir, hash,
		width, height) : NULL;
	free(cache_dir);
	if (cache && access(cache, R_OK) == 0) {
		cairo_surface_t *surface = cairo_image_surface_create_from_png(cache);
		if (cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS &&
				cairo_image_surface_get_width(surface) == width) {
			free(cache);
			return surface;
		}
		cairo_surface_destroy(surface);
	}
	struct timespec t0, t1;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	cairo_surface_t *surface = tw_image_render_cover(path, width, height);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	sway_log(SWAY_DEBUG, "Rendered wallpaper %s at %dx%d in %ld ms", path, width, height,
		(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
	// image decoders and SVG filters leave large freed heap blocks behind
	malloc_trim(0);
	if (surface && cache) {
		char *slash = strrchr(cache, '/');
		*slash = '\0';
		tw_mkdir_p(cache);
		*slash = '/';
		cairo_surface_write_to_png(surface, cache);
	}
	free(cache);
	return surface;
}

static void set_rect_color(struct wlr_scene_rect *rect, uint32_t c) {
	float color[4] = {
		(c >> 24 & 0xff) / 255.0f, (c >> 16 & 0xff) / 255.0f,
		(c >> 8 & 0xff) / 255.0f, 1.0f,
	};
	wlr_scene_rect_set_color(rect, color);
}

/*
 * The accent color of the wallpaper of the first screen. When it changes and
 * the accent follows the wallpaper, the theme is applied again (once things
 * are quiet), so the taskbar and the window frames take the new color.
 */
static void reapply_theme(void *data) {
	char *error = NULL;
	if (tw_theme && !tw_request_theme(tw_theme->name, &error)) {
		sway_log(SWAY_ERROR, "Accent color: %s", error ? error : "theme not applied");
	}
	free(error);
}

static void accent_seen(struct sway_output *output, uint32_t color) {
	if (!root || root->outputs->length == 0 || root->outputs->items[0] != output) {
		return;
	}
	if (tw_accent_store(color) && tw_accent_from_wallpaper()) {
		wl_event_loop_add_idle(server.wl_event_loop, reapply_theme, NULL);
	}
}

static void accent_of_surface(struct sway_output *output, cairo_surface_t *surface) {
	uint32_t color;
	if (surface && cairo_image_surface_get_format(surface) == CAIRO_FORMAT_ARGB32) {
		cairo_surface_flush(surface);
		if (tw_accent_pick(cairo_image_surface_get_data(surface),
				cairo_image_surface_get_width(surface), cairo_image_surface_get_height(surface),
				cairo_image_surface_get_stride(surface), &color)) {
			accent_seen(output, color);
		}
	}
}

static void accent_of_colors(struct sway_output *output, uint32_t a, uint32_t b) {
	// premultiplied ARGB, as tw_accent_pick reads a picture
	uint32_t pixels[2] = { 0xff000000 | (a >> 8), 0xff000000 | (b >> 8) };
	uint32_t color;
	if (tw_accent_pick((const unsigned char *)pixels, 2, 1, 8, &color)) {
		accent_seen(output, color);
	}
}

bool tw_set_accent_from_wallpaper(bool enable, char **error) {
	if (!tw_accent_set_from_wallpaper(enable)) {
		*error = strdup("Cannot save the accent color setting");
		return false;
	}
	wallpaper_generation++; // the wallpaper is looked at again for its color
	return tw_request_theme(tw_theme ? tw_theme->name : TW_DEFAULT_THEME, error);
}

void tw_wallpaper_update(struct sway_output *output) {
	if (!output || !output->wlr_output || !output->layers.shell_background) {
		return;
	}
	int w = output->width, h = output->height;
	float scale = output->wlr_output->scale;
	if (output->tw_wallpaper_generation == wallpaper_generation &&
			output->tw_wallpaper_width == w && output->tw_wallpaper_height == h &&
			output->tw_wallpaper_scale == scale) {
		return;
	}
	output->tw_wallpaper_generation = wallpaper_generation;
	output->tw_wallpaper_width = w;
	output->tw_wallpaper_height = h;
	output->tw_wallpaper_scale = scale;

	if (output->tw_wallpaper) {
		wlr_scene_node_destroy(&output->tw_wallpaper->node);
		output->tw_wallpaper = NULL;
	}
	if (w <= 0 || h <= 0) {
		return;
	}

	struct wallpaper_spec spec;
	wallpaper_spec_get(&spec, output);
	if (spec.type == WALLPAPER_NONE) {
		wallpaper_spec_finish(&spec);
		return;
	}

	struct wlr_scene_tree *tree = wlr_scene_tree_create(output->layers.shell_background);
	if (!tree) {
		wallpaper_spec_finish(&spec);
		return;
	}
	output->tw_wallpaper = tree;
	wlr_scene_node_lower_to_bottom(&tree->node);

	struct wlr_scene_rect *base = wlr_scene_rect_create(tree, w, h,
		(float[4]){ 0, 0, 0, 1 });
	if (base) {
		set_rect_color(base, spec.color1);
	}
	if (spec.type != WALLPAPER_IMAGE || !spec.image) {
		accent_of_colors(output, spec.color1, spec.type == WALLPAPER_GRADIENT ?
			spec.color2 : spec.color1);
	}

	if (spec.type == WALLPAPER_GRADIENT) {
		// a tiny gradient strip scaled up by the renderer
		int len = 256;
		cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
			spec.vertical ? 1 : len, spec.vertical ? len : 1);
		cairo_t *cr = cairo_create(surface);
		cairo_pattern_t *p = spec.vertical ?
			cairo_pattern_create_linear(0, 0, 0, len) :
			cairo_pattern_create_linear(0, 0, len, 0);
		uint32_t a = spec.color1, b = spec.color2;
		cairo_pattern_add_color_stop_rgb(p, 0, (a >> 24 & 0xff) / 255.0,
			(a >> 16 & 0xff) / 255.0, (a >> 8 & 0xff) / 255.0);
		cairo_pattern_add_color_stop_rgb(p, 1, (b >> 24 & 0xff) / 255.0,
			(b >> 16 & 0xff) / 255.0, (b >> 8 & 0xff) / 255.0);
		cairo_set_source(cr, p);
		cairo_paint(cr);
		cairo_pattern_destroy(p);
		cairo_destroy(cr);
		struct wlr_scene_buffer *buffer = wlr_scene_buffer_create(tree, NULL);
		if (buffer) {
			tw_scene_buffer_set_surface(buffer, surface, w, h);
			wlr_scene_buffer_set_filter_mode(buffer, WLR_SCALE_FILTER_BILINEAR);
		} else {
			cairo_surface_destroy(surface);
		}
	} else if (spec.type == WALLPAPER_IMAGE && spec.image &&
			(!spec.mode || strcasecmp(spec.mode, "fill") == 0)) {
		cairo_surface_t *image = wallpaper_render_cached(spec.image,
			(int)ceil(w * scale), (int)ceil(h * scale));
		accent_of_surface(output, image);
		struct wlr_scene_buffer *buffer = image ? wlr_scene_buffer_create(tree, NULL) : NULL;
		if (buffer) {
			tw_scene_buffer_set_surface(buffer, image, w, h);
		} else if (image) {
			cairo_surface_destroy(image);
		} else {
			sway_log(SWAY_ERROR, "Unable to load wallpaper %s", spec.image);
		}
	} else if (spec.type == WALLPAPER_IMAGE && spec.image) {
		cairo_surface_t *image = tw_image_load(spec.image);
		if (!image) {
			sway_log(SWAY_ERROR, "Unable to load wallpaper %s", spec.image);
		} else {
			int iw = cairo_image_surface_get_width(image);
			int ih = cairo_image_surface_get_height(image);
			accent_of_surface(output, image);
			struct wlr_scene_buffer *buffer = wlr_scene_buffer_create(tree, NULL);
			if (!buffer || iw <= 0 || ih <= 0) {
				cairo_surface_destroy(image);
			} else {
				const char *mode = spec.mode ? spec.mode : "fill";
				struct wlr_fbox src = { 0, 0, iw, ih };
				int dw = w, dh = h, dx = 0, dy = 0;
				if (strcasecmp(mode, "fill") == 0) {
					double s = fmax((double)w / iw, (double)h / ih);
					src.width = w / s;
					src.height = h / s;
					src.x = (iw - src.width) / 2;
					src.y = (ih - src.height) / 2;
				} else if (strcasecmp(mode, "fit") == 0) {
					double s = fmin((double)w / iw, (double)h / ih);
					dw = iw * s;
					dh = ih * s;
					dx = (w - dw) / 2;
					dy = (h - dh) / 2;
				} else if (strcasecmp(mode, "center") == 0) {
					dw = iw;
					dh = ih;
					dx = (w - iw) / 2;
					dy = (h - ih) / 2;
				} else if (strcasecmp(mode, "tile") == 0) {
					// the picture repeated over the whole screen, as Windows 3 did
					cairo_surface_t *tiled = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
					cairo_t *tcr = cairo_create(tiled);
					cairo_set_source_surface(tcr, image, 0, 0);
					cairo_pattern_set_extend(cairo_get_source(tcr), CAIRO_EXTEND_REPEAT);
					cairo_paint(tcr);
					cairo_destroy(tcr);
					cairo_surface_destroy(image);
					image = tiled;
				}
				tw_scene_buffer_set_surface(buffer, image, dw, dh);
				if (strcasecmp(mode, "fill") == 0) {
					wlr_scene_buffer_set_source_box(buffer, &src);
				}
				wlr_scene_node_set_position(&buffer->node, dx, dy);
			}
		}
	}
	wallpaper_spec_finish(&spec);
}

/*
 * The wallpaper of a screen as data, for the IPC: its type, colours as
 * #rrggbb, and for an image the file and how it is placed. Clients drawing the
 * desktop themselves (the screen savers) draw the same one from it.
 */
json_object *tw_wallpaper_describe(struct sway_output *output) {
	struct wallpaper_spec spec;
	wallpaper_spec_get(&spec, output);
	static const char *const types[] = { "none", "solid", "gradient", "image" };
	json_object *o = json_object_new_object();
	json_object_object_add(o, "type", json_object_new_string(types[spec.type]));
	char color[16];
	snprintf(color, sizeof(color), "#%06x", spec.color1 >> 8);
	json_object_object_add(o, "color", json_object_new_string(color));
	snprintf(color, sizeof(color), "#%06x", spec.color2 >> 8);
	json_object_object_add(o, "color2", json_object_new_string(color));
	json_object_object_add(o, "vertical", json_object_new_boolean(spec.vertical));
	if (spec.image) {
		json_object_object_add(o, "image", json_object_new_string(spec.image));
		json_object_object_add(o, "mode", json_object_new_string(spec.mode ? spec.mode : "fill"));
	}
	wallpaper_spec_finish(&spec);
	return o;
}

void tw_wallpaper_invalidate(void) {
	wallpaper_generation++;
	if (!root) {
		return;
	}
	for (int i = 0; i < root->outputs->length; i++) {
		tw_wallpaper_update(root->outputs->items[i]);
	}
	// the taskbar draws a moving wallpaper over the theme's, and only over it
	ipc_event_tilewin("wallpaper", NULL);
}
