#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "log.h"
#include "panel.h"
#include "stringop.h"
#include "tw_paths.h"
#include "tw_widgets.h"

/*
 * Built-in taskbar layout used when ~/.config/tileWin/taskbar.conf is missing
 * or broken. Kept in sync with config/taskbar.conf.
 */
static const char default_config[] =
	"layout window {\n"
	"  position bottom\n"
	"  left start search taskbar\n"
	"  right tray keyboard volume network bluetooth battery updates clock notifications showdesktop\n"
	"}\n"
	"layout tile {\n"
	"  position top\n"
	"  height 26\n"
	"  left workspaces title\n"
	"  right tray cpu memory volume bluetooth battery updates clock modeswitch\n"
	"}\n"
	"menu taskbar {\n"
	"  item \"Cascade windows\" arrange cascade\n"
	"  item \"Show windows stacked\" arrange vertical\n"
	"  item \"Show windows side by side\" arrange horizontal\n"
	"  item \"Arrange windows optimally\" arrange optimal\n"
	"  separator\n"
	"  item \"Show the desktop\" showdesktop\n"
	"  separator\n"
	"  item \"Switch to tile mode\" wm_mode toggle\n"
	"  item \"Task Manager\" exec $taskmanager\n"
	"  item \"Taskbar settings\" exec tilewin-settings --page taskbar\n"
	"}\n";

char *panel_default_config_path(void) {
	char *dir = tw_config_dir();
	if (dir) {
		char *path = format_str("%s/taskbar.conf", dir);
		free(dir);
		if (access(path, R_OK) == 0) {
			return path;
		}
		free(path);
	}
	char *path = format_str("%s/config/taskbar.conf", tw_data_dir());
	if (access(path, R_OK) == 0) {
		return path;
	}
	free(path);
	return NULL;
}

struct menu_item *menu_item_new(const char *label, const char *command) {
	struct menu_item *item = calloc(1, sizeof(*item));
	item->label = label ? strdup(label) : NULL;
	item->command = command ? strdup(command) : NULL;
	return item;
}

struct menu_item *menu_item_separator(void) {
	struct menu_item *item = calloc(1, sizeof(*item));
	item->separator = true;
	return item;
}

void menu_items_free(list_t *items) {
	if (!items) {
		return;
	}
	for (int i = 0; i < items->length; i++) {
		struct menu_item *item = items->items[i];
		free(item->label);
		free(item->command);
		free(item->icon);
		menu_items_free(item->children);
		free(item);
	}
	list_free(items);
}

/*
 *   item "Label" [icon <name>] [disabled] [checked] [bold] <command...>
 *   separator
 *   submenu "Label" [icon <name>] { ... }
 */
static bool contains(const char *text, const char *word) {
	return text && strstr(text, word) != NULL;
}

char *menu_default_icon(const char *label, const char *command) {
	if (!command) {
		// submenus
		if (contains(label, "Theme") || contains(label, "theme")) {
			return strdup("preferences-desktop-theme");
		}
		if (contains(label, "desktop")) {
			return strdup("user-desktop");
		}
		if (contains(label, "Shut down") || contains(label, "shut down")) {
			return strdup("system-shutdown");
		}
		return NULL;
	}
	if (command[0] == '[') {
		// skip criteria such as [con_id={id}]
		const char *end = strchr(command, ']');
		command = end ? end + 1 : command;
		while (*command == ' ') {
			command++;
		}
	}
	static const struct {
		const char *prefix;
		const char *icon;
	} commands[] = {
		{ "panel desktop widget remove", "list-remove" },
		{ "arrange cascade", "window-cascade" },
		{ "arrange vertical", "window-stack" },
		{ "arrange horizontal", "window-side-by-side" },
		{ "arrange optimal", "window-arrange" },
		{ "showdesktop", "user-desktop" },
		{ "wm_mode", "tilewin-mode" },
		{ "floating toggle", "tilewin-mode" },
		{ "restart panel", "view-refresh" },
		{ "restart", "system-reboot" },
		{ "panel run", "system-run" },
		{ "panel shutdown", "system-shutdown" },
		{ "exit", "system-log-out" },
		{ "maximize disable", "window-restore" },
		{ "minimize disable", "window-restore" },
		{ "maximize", "window-maximize" },
		{ "minimize", "window-minimize" },
		{ "kill", "window-close" },
		{ "end_task", "process-stop" },
	};
	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (strncmp(command, commands[i].prefix, strlen(commands[i].prefix)) == 0) {
			return strdup(commands[i].icon);
		}
	}
	if (strncmp(command, "exec ", 5) != 0) {
		return NULL;
	}
	const char *program = command + 5;
	while (*program == ' ') {
		program++;
	}
	if (strncmp(program, "--", 2) == 0) {
		program += strcspn(program, " ");
		while (*program == ' ') {
			program++;
		}
	}
	static const struct {
		const char *word;
		const char *icon;
	} programs[] = {
		{ "tilewin-theme", NULL },
		{ "tilewin-settings", "preferences-system" },
		{ "poweroff", "system-shutdown" },
		{ "reboot", "system-reboot" },
		{ "lock", "system-lock-screen" },
		{ "btop", "utilities-system-monitor" },
		{ "htop", "utilities-system-monitor" },
		{ "taskmanager", "utilities-system-monitor" },
		{ "system-monitor", "utilities-system-monitor" },
		{ "xdg-open", "folder" },
	};
	for (size_t i = 0; i < sizeof(programs) / sizeof(programs[0]); i++) {
		if (contains(program, programs[i].word)) {
			return programs[i].icon ? strdup(programs[i].icon) : NULL;
		}
	}
	// the program itself, e.g. "exec thunar" (themes alias common apps)
	size_t len = strcspn(program, " ");
	for (size_t i = len; i > 0; i--) {
		if (program[i - 1] == '/') {
			program += i;
			len -= i;
			break;
		}
	}
	return len > 0 ? strndup(program, len) : NULL;
}

void menu_items_default_icons(list_t *items) {
	for (int i = 0; items && i < items->length; i++) {
		struct menu_item *item = items->items[i];
		if (!item->separator && !item->icon) {
			item->icon = menu_default_icon(item->label, item->command);
		}
	}
}

/*
 * A submenu of the installed themes: one with a "themes" line, or one that is
 * only a list of "tilewin-theme set" entries (the default before themes were
 * listed by themselves), so themes added later show up there as well.
 */
static bool themes_submenu(list_t *children, struct twconf_node *node) {
	for (int i = 0; i < twconf_count(node); i++) {
		if (strcmp(twconf_at(node, i)->name, "themes") == 0) {
			return true;
		}
	}
	if (children->length == 0) {
		return false;
	}
	for (int i = 0; i < children->length; i++) {
		struct menu_item *item = children->items[i];
		if (!item->command || !strstr(item->command, "tilewin-theme set ")) {
			return false;
		}
	}
	return true;
}

list_t *menu_items_parse(struct twconf_node *node) {
	list_t *items = create_list();
	for (int i = 0; i < twconf_count(node); i++) {
		struct twconf_node *child = twconf_at(node, i);
		if (strcmp(child->name, "separator") == 0) {
			list_add(items, menu_item_separator());
			continue;
		}
		if (strcmp(child->name, "themes") == 0) {
			continue; // makes its submenu the list of themes
		}
		bool submenu = strcmp(child->name, "submenu") == 0;
		if (!submenu && strcmp(child->name, "item") != 0) {
			sway_log(SWAY_ERROR, "Unknown menu entry '%s' (line %d)",
				child->name, child->line);
			continue;
		}
		if (child->argc < 1) {
			continue;
		}
		struct menu_item *item = menu_item_new(child->argv[0], NULL);
		bool explicit_icon = false;
		int arg = 1;
		while (arg < child->argc) {
			if (strcmp(child->argv[arg], "icon") == 0 && arg + 1 < child->argc) {
				free(item->icon);
				// "icon none": no icon, not even one from the command
				item->icon = strdup(child->argv[arg + 1]);
				explicit_icon = true;
				arg += 2;
			} else if (strcmp(child->argv[arg], "disabled") == 0) {
				item->disabled = true;
				arg++;
			} else if (strcmp(child->argv[arg], "checked") == 0) {
				item->checked = true;
				arg++;
			} else if (strcmp(child->argv[arg], "bold") == 0) {
				item->bold = true;
				arg++;
			} else {
				break;
			}
		}
		if (submenu) {
			item->children = child->children ? menu_items_parse(child) : create_list();
			item->themes = themes_submenu(item->children, child);
		} else if (arg < child->argc) {
			item->command = twconf_join(child, arg);
			// configs copied from older defaults opened the file in an editor
			if (strcmp(item->command, "exec xdg-open ~/.config/tileWin/taskbar.conf") == 0) {
				free(item->command);
				item->command = strdup("exec tilewin-settings --page taskbar");
			}
		}
		if (explicit_icon && item->icon && strcmp(item->icon, "none") == 0) {
			free(item->icon);
			item->icon = NULL;
		} else if (!explicit_icon) {
			item->icon = menu_default_icon(item->label, item->command);
		}
		list_add(items, item);
	}
	// theme menus copied from before the Windows 8 theme: add it after Windows 7
	int win7 = -1;
	bool win8 = false;
	for (int i = 0; i < items->length; i++) {
		struct menu_item *item = items->items[i];
		if (item->command && strcmp(item->command, "exec tilewin-theme set win7") == 0) {
			win7 = i;
		} else if (item->command && strstr(item->command, "tilewin-theme set win8")) {
			win8 = true;
		}
	}
	if (win7 >= 0 && !win8) {
		list_insert(items, win7 + 1, menu_item_new("Windows 8", "exec tilewin-theme set win8"));
	}
	return items;
}

// whether a section of the layout has the widget of that name already
static bool layout_has(struct layout_config *layout, const char *name) {
	list_t *sections[] = { layout->left, layout->center, layout->right };
	for (size_t s = 0; s < sizeof(sections) / sizeof(sections[0]); s++) {
		for (int i = 0; i < sections[s]->length; i++) {
			struct widget *w = sections[s]->items[i];
			if (strcmp(w->name, name) == 0) {
				return true;
			}
		}
	}
	return false;
}

// the config whose widgets are being made: the panel's own is the one before
static struct twconf_node *loading_root;

void widget_block_root(struct twconf_node *root) {
	loading_root = root;
}

struct twconf_node *widget_block(struct panel *panel, const char *name) {
	struct twconf_node *root = loading_root ? loading_root :
		panel->config ? panel->config->root : NULL;
	struct twconf_node *def = NULL;
	for (int j = 0; root && j < twconf_count(root); j++) {
		struct twconf_node *child = twconf_at(root, j);
		if (strcmp(child->name, "widget") == 0 && child->argc >= 1 &&
				strcmp(child->argv[0], name) == 0) {
			def = child;
		}
	}
	return def;
}

/* The widget of that name, made with its "widget" block the first time. */
static struct widget *widget_for_name(struct panel *panel, struct panel_config *config,
		const char *name) {
	for (int j = 0; j < config->widgets->length; j++) {
		struct widget *w = config->widgets->items[j];
		if (strcmp(w->name, name) == 0) {
			return w;
		}
	}
	struct twconf_node *def = NULL;
	for (int j = 0; j < twconf_count(config->root); j++) {
		struct twconf_node *child = twconf_at(config->root, j);
		if (strcmp(child->name, "widget") == 0 && child->argc >= 1 &&
				strcmp(child->argv[0], name) == 0) {
			def = child;
		}
	}
	loading_root = config->root;
	struct widget *found = widget_create(panel, name, def);
	loading_root = NULL;
	if (!found) {
		sway_log(SWAY_ERROR, "Unknown widget '%s' in taskbar config", name);
		return NULL;
	}
	list_add(config->widgets, found);
	return found;
}

static void add_widget_names(struct panel *panel, struct panel_config *config,
		struct layout_config *layout, list_t *target, struct twconf_node *node) {
	if (!node) {
		return;
	}
	for (int i = 0; i < node->argc; i++) {
		const char *name = node->argv[i];
		// the Claude Code and Codex widget of an older config are the AI agent
		// usage widget now, which shows all accounts: one of it in a layout
		if (tw_widget_replaced_by_agents(name)) {
			name = "agents";
		}
		if (strcmp(name, "agents") == 0 && layout_has(layout, name)) {
			continue;
		}
		struct widget *found = widget_for_name(panel, config, name);
		if (found) {
			list_add(target, found);
		}
	}
}

/*
 * Adds a widget that taskbar.conf files from older versions don't have, right
 * after another one (or at the end of the right section).
 */
static void add_missing_widget(struct panel *panel, struct panel_config *config,
		struct layout_config *layout, const char *type, const char *after) {
	for (int i = 0; i < config->widgets->length; i++) {
		struct widget *w = config->widgets->items[i];
		if (strcmp(w->impl->type, type) == 0) {
			return;
		}
	}
	list_t *sections[] = { layout->left, layout->center, layout->right };
	list_t *target = layout->right;
	int index = layout->right->length;
	for (size_t s = 0; s < sizeof(sections) / sizeof(sections[0]); s++) {
		for (int i = 0; i < sections[s]->length; i++) {
			struct widget *w = sections[s]->items[i];
			if (strcmp(w->impl->type, after) == 0) {
				target = sections[s];
				index = i + 1;
			}
		}
	}
	struct widget *w = widget_create(panel, type, NULL);
	if (w) {
		list_add(config->widgets, w);
		list_insert(target, index, w);
	}
}

static void parse_layout(struct panel *panel, struct panel_config *config,
		struct layout_config *layout, struct twconf_node *node, bool default_bottom) {
	layout->left = create_list();
	layout->center = create_list();
	layout->right = create_list();
	layout->bottom = default_bottom;
	if (!node) {
		return;
	}
	const char *position = twconf_value(node, "position");
	if (position) {
		layout->bottom = strcasecmp(position, "top") != 0;
	}
	const char *height = twconf_value(node, "height");
	if (height) {
		layout->height = atoi(height);
	}
	add_widget_names(panel, config, layout, layout->left, twconf_child(node, "left"));
	add_widget_names(panel, config, layout, layout->center, twconf_child(node, "center"));
	add_widget_names(panel, config, layout, layout->right, twconf_child(node, "right"));
}

/* Where the widget of that name is in the layout: its section and place. */
static bool layout_find(struct layout_config *layout, const char *name, list_t **section,
		int *index) {
	list_t *sections[] = { layout->left, layout->center, layout->right };
	for (size_t s = 0; s < sizeof(sections) / sizeof(sections[0]); s++) {
		for (int i = 0; i < sections[s]->length; i++) {
			struct widget *w = sections[s]->items[i];
			if (strcmp(w->name, name) == 0) {
				*section = sections[s];
				*index = i;
				return true;
			}
		}
	}
	return false;
}

static const char *layout_name(const char *name) {
	return tw_widget_replaced_by_agents(name) ? "agents" : name;
}

static bool status_icon_name(const char *name) {
	for (size_t i = 0; i < tw_status_item_count; i++) {
		if (strcmp(tw_status_items[i].id, name) == 0) {
			return true;
		}
	}
	return false;
}

/*
 * Whether the layout shows these icons already another way: the status icons
 * hold the network, volume and battery icons of an older layout, and a theme
 * with icons of its own has no room for the status icons as well.
 */
static bool same_icons(struct layout_config *layout, const char *name) {
	if (status_icon_name(name)) {
		return layout_has(layout, "status");
	}
	if (strcmp(name, "status") == 0) {
		for (size_t i = 0; i < tw_status_item_count; i++) {
			if (layout_has(layout, tw_status_items[i].id)) {
				return true;
			}
		}
	}
	return false;
}

/*
 * A theme's layout brings its shape (where the taskbar is, the start button,
 * the search box or none), but the widgets the user put on the taskbar stay:
 * each status widget of the user's layout that the theme's lacks goes in
 * before the next of the user's widgets the theme's has (or after the one
 * before it, or at the right end).
 */
static void keep_user_widgets(struct panel *panel, struct panel_config *config,
		struct layout_config *layout, struct twconf_node *user) {
	static const char *const keys[] = { "left", "center", "right" };
	for (size_t k = 0; user && k < sizeof(keys) / sizeof(keys[0]); k++) {
		struct twconf_node *node = twconf_child(user, keys[k]);
		for (int i = 0; node && i < node->argc; i++) {
			const char *name = layout_name(node->argv[i]);
			const struct tw_widget_info *info = tw_widget_find(name);
			if (!info || !(info->flags & TW_WIDGET_STATUS) || layout_has(layout, name) ||
					same_icons(layout, name)) {
				continue;
			}
			list_t *target = NULL;
			int index = 0;
			for (int j = i + 1; j < node->argc && !target; j++) {
				layout_find(layout, layout_name(node->argv[j]), &target, &index);
			}
			for (int j = i - 1; j >= 0 && !target; j--) {
				if (layout_find(layout, layout_name(node->argv[j]), &target, &index)) {
					index++;
				}
			}
			if (!target) {
				target = layout->right;
				index = target->length;
			}
			struct widget *w = widget_for_name(panel, config, name);
			if (w) {
				list_insert(target, index, w);
			}
		}
	}
}

/*
 * Layout of a mode from the theme, e.g. "layout { tile { left workspaces; center
 * clock } }". Returns a parsed root with one layout node, or NULL.
 */
static struct twconf_node *theme_layout(struct panel *panel, const char *mode) {
	if (!panel->theme) {
		return NULL;
	}
	static const char *keys[] = { "position", "height", "left", "center", "right" };
	char *body = strdup("");
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		char key[64];
		snprintf(key, sizeof(key), "layout.%s.%s", mode, keys[i]);
		const char *value = tw_theme_str(panel->theme, key, NULL);
		if (value) {
			char *next = format_str("%s\t%s %s\n", body, keys[i], value);
			free(body);
			body = next;
		}
	}
	struct twconf_node *root = NULL;
	if (*body) {
		char *text = format_str("layout %s {\n%s}\n", mode, body);
		char *error = NULL;
		root = twconf_parse_string(text, "<theme layout>", &error);
		if (!root) {
			sway_log(SWAY_ERROR, "Theme layout error: %s", error ? error : "?");
		}
		free(error);
		free(text);
	}
	free(body);
	return root;
}

struct panel_config *panel_config_load(struct panel *panel, const char *path) {
	char *error = NULL;
	struct twconf_node *root = path ? twconf_parse_file(path, &error) :
		twconf_parse_string(default_config, "<built-in>", &error);
	if (!root) {
		sway_log(SWAY_ERROR, "Taskbar config error: %s", error ? error : "?");
		free(error);
		return NULL;
	}

	struct panel_config *config = calloc(1, sizeof(*config));
	config->root = root;
	config->widgets = create_list();
	config->tooltip_delay = 600;
	const char *font = twconf_value(root, "font");
	config->font = font ? strdup(font) : NULL;
	const char *terminal = twconf_value(root, "terminal");
	config->terminal = strdup(terminal ? terminal : "xfce4-terminal -x");
	config->desktop_icons = twconf_parse_bool(twconf_value(root, "desktop_icons"), true);
	const char *align = twconf_value(root, "alignment");
	config->alignment = align && (strcmp(align, "left") == 0 || strcmp(align, "center") == 0) ?
		strdup(align) : NULL;
	const char *sched = twconf_value(root, "fullscreen_scheduler");
	config->fullscreen_scheduler = sched && *sched ? strdup(sched) : NULL;
	const char *sched_mode = twconf_value(root, "fullscreen_scheduler_mode");
	config->fullscreen_scheduler_mode = sched_mode ? strdup(sched_mode) : NULL;
	static const struct {
		const char *key;
		size_t offset;
		int fallback, low, high;
	} sizes[] = {
		{ "desktop_icon_size", offsetof(struct panel_config, desktop_icon_size), 48, 16, 256 },
		{ "desktop_icon_width", offsetof(struct panel_config, desktop_cell_width), 100, 48, 400 },
		{ "desktop_icon_height", offsetof(struct panel_config, desktop_cell_height), 100, 48, 400 },
		{ "desktop_margin", offsetof(struct panel_config, desktop_margin), 10, 0, 200 },
	};
	for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		const char *value = twconf_value(root, sizes[i].key);
		int number = value ? atoi(value) : sizes[i].fallback;
		if (number < sizes[i].low || number > sizes[i].high) {
			number = sizes[i].fallback;
		}
		*(int *)((char *)config + sizes[i].offset) = number;
	}
	const char *delay = twconf_value(root, "tooltip_delay");
	if (delay) {
		config->tooltip_delay = atoi(delay);
	}
	struct twconf_node *outputs = twconf_child(root, "outputs");
	if (outputs && outputs->argc > 0) {
		config->outputs = create_list();
		for (int i = 0; i < outputs->argc; i++) {
			list_add(config->outputs, strdup(outputs->argv[i]));
		}
	}

	struct twconf_node *tile = NULL, *window = NULL;
	for (int i = 0; i < twconf_count(root); i++) {
		struct twconf_node *child = twconf_at(root, i);
		if (strcmp(child->name, "layout") == 0 && child->argc >= 1) {
			if (strcmp(child->argv[0], "tile") == 0) {
				tile = child;
			} else if (strcmp(child->argv[0], "window") == 0) {
				window = child;
			}
		}
	}
	if (!window && !tile) {
		// fall back to the built-in layouts but keep the user's widgets/menus
		struct twconf_node *builtin = twconf_parse_string(default_config, "<built-in>", NULL);
		for (int i = 0; builtin && i < twconf_count(builtin); i++) {
			struct twconf_node *child = twconf_at(builtin, i);
			if (strcmp(child->name, "layout") == 0 || (strcmp(child->name, "menu") == 0 &&
					!twconf_child(root, "menu"))) {
				list_add(root->children, child);
				builtin->children->items[i] = NULL;
				if (strcmp(child->argv[0], "tile") == 0) {
					tile = child;
				} else if (strcmp(child->argv[0], "window") == 0) {
					window = child;
				}
			}
		}
		if (builtin) {
			for (int i = 0; i < builtin->children->length; i++) {
				twconf_free(builtin->children->items[i]);
			}
			builtin->children->length = 0;
			twconf_free(builtin);
		}
	}
	// a theme may bring its own layouts unless taskbar.conf says "theme_layout no"
	struct twconf_node *theme_window = NULL, *theme_tile = NULL;
	if (twconf_parse_bool(twconf_value(root, "theme_layout"), true)) {
		theme_window = theme_layout(panel, "window");
		theme_tile = theme_layout(panel, "tile");
	}
	parse_layout(panel, config, &config->layouts[LAYOUT_WINDOW],
		theme_window ? twconf_at(theme_window, 0) : window ? window : tile, true);
	parse_layout(panel, config, &config->layouts[LAYOUT_TILE],
		theme_tile ? twconf_at(theme_tile, 0) : tile ? tile : window, false);
	if (theme_window) {
		keep_user_widgets(panel, config, &config->layouts[LAYOUT_WINDOW], window ? window : tile);
	}
	if (theme_tile) {
		keep_user_widgets(panel, config, &config->layouts[LAYOUT_TILE], tile ? tile : window);
	}
	// the Action Center button came later: add it next to the clock
	if (path && !theme_window &&
			twconf_parse_bool(twconf_value(root, "notifications_button"), true)) {
		add_missing_widget(panel, config, &config->layouts[LAYOUT_WINDOW], "notifications",
			"clock");
	}
	twconf_free(theme_window);
	twconf_free(theme_tile);
	config->startmenu = twconf_child(root, "startmenu");
	deskwidgets_load(panel, config);
	return config;
}

void panel_config_free(struct panel_config *config) {
	if (!config) {
		return;
	}
	deskwidgets_free(config);
	for (int i = 0; i < 2; i++) {
		list_free(config->layouts[i].left);
		list_free(config->layouts[i].center);
		list_free(config->layouts[i].right);
	}
	for (int i = 0; i < config->widgets->length; i++) {
		widget_destroy(config->widgets->items[i]);
	}
	list_free(config->widgets);
	if (config->outputs) {
		list_free_items_and_destroy(config->outputs);
	}
	free(config->font);
	free(config->terminal);
	free(config->fullscreen_scheduler);
	free(config->alignment);
	free(config->fullscreen_scheduler_mode);
	twconf_free(config->root);
	free(config);
}

/* ---------- widget registry ---------- */

static const struct widget_impl *impls[] = {
	&widget_start, &widget_taskbar, &widget_quicklaunch, &widget_workspaces,
	&widget_title, &widget_tray, &widget_clock, &widget_status, &widget_volume, &widget_battery,
	&widget_network, &widget_bluetooth, &widget_cpu, &widget_memory, &widget_disk, &widget_gpu,
	&widget_net, &widget_storage, &widget_power, &widget_brightness,
	&widget_keyboard, &widget_modeswitch, &widget_showdesktop, &widget_search,
	&widget_separator, &widget_spacer, &widget_notifications,
	&widget_git,
	&widget_claude,
	&widget_codex,
	&widget_agents,
	&widget_kernel,
	&widget_ports,
	&widget_updates,
	&widget_wifiradar,
	&widget_code,
};

const struct widget_impl *widget_impl_find(const char *type) {
	for (size_t i = 0; i < sizeof(impls) / sizeof(impls[0]); i++) {
		if (strcmp(impls[i]->type, type) == 0) {
			return impls[i];
		}
	}
	return NULL;
}

static struct twconf_node *find_menu(struct twconf_node *root, const char *name) {
	for (int i = 0; i < twconf_count(root); i++) {
		struct twconf_node *child = twconf_at(root, i);
		if (strcmp(child->name, "menu") == 0 && child->argc >= 1 &&
				strcmp(child->argv[0], name) == 0) {
			return child;
		}
	}
	return NULL;
}

struct widget *widget_create(struct panel *panel, const char *name,
		struct twconf_node *conf) {
	return widget_create_with(panel, name, conf, NULL);
}

struct widget *widget_create_with(struct panel *panel, const char *name,
		struct twconf_node *conf, struct twconf_node *desk) {
	const char *type = conf ? twconf_value(conf, "type") : NULL;
	char *type_buf = NULL;
	if (!type) {
		const char *colon = strchr(name, ':');
		type_buf = colon ? strndup(name, colon - name) : strdup(name);
		type = type_buf;
	}
	const struct widget_impl *impl = widget_impl_find(type);
	free(type_buf);
	if (!impl) {
		return NULL;
	}
	struct widget *w = calloc(1, sizeof(*w));
	w->impl = impl;
	w->panel = panel;
	w->name = strdup(name);
	w->conf = conf;
	w->desk = desk;
	const char *v;
	if ((v = widget_conf(w, "on_click", NULL))) {
		w->on_click = strdup(v);
	}
	if ((v = widget_conf(w, "on_middle_click", NULL))) {
		w->on_middle_click = strdup(v);
	}
	if ((v = widget_conf(w, "on_right_click", NULL))) {
		w->on_right_click = strdup(v);
	}
	if ((v = widget_conf(w, "on_scroll_up", NULL))) {
		w->on_scroll_up = strdup(v);
	}
	if ((v = widget_conf(w, "on_scroll_down", NULL))) {
		w->on_scroll_down = strdup(v);
	}
	struct twconf_node *menu = desk ? twconf_child(desk, "menu") : NULL;
	if (!menu && conf) {
		menu = twconf_child(conf, "menu");
	}
	if (!menu && panel->config) {
		menu = NULL;
	}
	if (menu && menu->children) {
		w->menu = menu_items_parse(menu);
	}
	if (impl->init) {
		impl->init(w);
	}
	return w;
}

/* Menus declared at the top level ("menu taskbar { ... }") by name. */
list_t *panel_named_menu(struct panel *panel, const char *name);
list_t *panel_named_menu(struct panel *panel, const char *name) {
	if (!panel->config) {
		return NULL;
	}
	struct twconf_node *node = find_menu(panel->config->root, name);
	return node && node->children ? menu_items_parse(node) : NULL;
}

void widget_destroy(struct widget *w) {
	if (!w) {
		return;
	}
	bar_widget_gone(w);
	if (w->impl->destroy) {
		w->impl->destroy(w);
	}
	free(w->name);
	free(w->on_click);
	free(w->on_middle_click);
	free(w->on_right_click);
	free(w->on_scroll_up);
	free(w->on_scroll_down);
	menu_items_free(w->menu);
	free(w);
}

static const char *widget_conf_own(struct widget *w, const char *key, const char *fallback);

static bool theme_widget_key(const char *key) {
	// and which status icons, in what order, and their popup: status { show ...; popup one }
	return strncmp(key, "format", 6) == 0 || strcmp(key, "icons") == 0 ||
		strcmp(key, "show") == 0 || strcmp(key, "popup") == 0;
}

char *widget_settings_command(struct widget *w) {
	char *name = g_shell_quote(w && w->name ? w->name : "");
	char *command = format_str("exec tilewin-settings --widget %s%s", name,
		w && w->desk ? " --desktop" : "");
	g_free(name);
	return command;
}

const char *widget_conf(struct widget *w, const char *key, const char *fallback) {
	// a theme can give widgets formats and icons, e.g. cpu { format "CPU {usage}%" }
	const char *themed = NULL;
	if (theme_widget_key(key) && w->panel && w->panel->theme) {
		char theme_key[96];
		snprintf(theme_key, sizeof(theme_key), "%s.%s", w->impl->type, key);
		themed = tw_theme_str(w->panel->theme, theme_key, NULL);
		// themes that restyle all widgets win over taskbar.conf
		if (themed && tw_theme_bool(w->panel->theme, "panel.theme_formats", false)) {
			return themed;
		}
	}
	const char *value = widget_conf_own(w, key, NULL);
	if (value) {
		return value;
	}
	return themed ? themed : fallback;
}

static const char *widget_conf_own(struct widget *w, const char *key, const char *fallback) {
	// what the desktop entry says comes first, then the widget's block
	struct twconf_node *node = w->desk ? twconf_child(w->desk, key) : NULL;
	if (!node || node->argc == 0) {
		node = w->conf ? twconf_child(w->conf, key) : NULL;
	}
	if (!node || node->argc == 0) {
		return fallback;
	}
	// commands and formats may consist of several words
	if (node->argc > 1) {
		static char *joined = NULL;
		free(joined);
		joined = twconf_join(node, 0);
		return joined;
	}
	return node->argv[0];
}

int widget_conf_int(struct widget *w, const char *key, int fallback) {
	const char *v = widget_conf(w, key, NULL);
	return v ? atoi(v) : fallback;
}

bool widget_conf_bool(struct widget *w, const char *key, bool fallback) {
	return twconf_parse_bool(widget_conf(w, key, NULL), fallback);
}

uint32_t widget_conf_color(struct widget *w, const char *key, uint32_t fallback) {
	uint32_t color;
	const char *value = widget_conf(w, key, NULL);
	return value && tw_parse_color(value, &color) ? color : fallback;
}
