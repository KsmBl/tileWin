#ifndef _TW_SETTINGS_H
#define _TW_SETTINGS_H
#include <gtk/gtk.h>
#include <stdbool.h>
#include <stdint.h>
#include "confdoc.h"
#include "list.h"

struct tw_desktop_entry;
struct theme_page;
struct wallpaper_page;
struct taskbar_page;
struct menus_page;
struct launcher_page;
struct keyboard_page;
struct mouse_page;
struct screen_page;
struct sound_page;
struct bluetooth_page;
struct apps_page;
struct account_page;
struct animations_page;
struct window_page;
struct datetime_page;
struct desktop_page;
struct screensaver_page;
struct appwin_page;
struct dns_page;
struct network_page;

struct settings {
	GtkApplication *app;
	GtkWindow *window;
	GtkStack *stack;
	GtkLabel *status;
	GtkWidget *problem, *problem_label, *problem_action;
	void (*problem_callback)(gpointer data);
	gpointer problem_data;
	struct confdoc *common;  // ~/.config/tileWin/common.conf (sway syntax)
	struct confdoc *taskbar; // ~/.config/tileWin/taskbar.conf
	struct confdoc *windowmode, *tilemode; // key bindings
	guint common_timer, taskbar_timer, modes_timer;
	bool reload_after_save;
	GFileMonitor *monitor;
	struct theme_page *theme_page;
	struct wallpaper_page *wallpaper_page;
	struct taskbar_page *taskbar_page;
	struct menus_page *menus_page;
	struct about_page *about_page;
	struct launcher_page *launcher_page;
	struct keyboard_page *keyboard_page;
	struct mouse_page *mouse_page;
	struct screen_page *screen_page;
	struct sound_page *sound_page;
	struct bluetooth_page *bluetooth_page;
	struct apps_page *apps_page;
	struct account_page *account_page;
	struct animations_page *animations_page;
	struct window_page *window_page;
	struct datetime_page *datetime_page;
	struct desktop_page *desktop_page;
	struct screensaver_page *screensaver_page;
	struct appwin_page *appwin_page;
	struct dns_page *dns_page;
	struct network_page *network_page;
	GtkWidget *sidebar, *search, *results, *results_scroll;
};

/* ipc.c: talks to the running tileWin, if any */
char *tw_ipc_request(uint32_t type, const char *payload);
bool tw_ipc_available(void);
/* Whether the running tileWin may lower nice values (CAP_SYS_NICE): 1, 0, -1 not known. */
int tw_ipc_can_nice(void);
bool tw_ipc_command(const char *command, char **error);
/* A field of the get_tilewin reply. Newly allocated, NULL if not running. */
char *tw_ipc_state(const char *key);
/* Calls changed each time tileWin sends one of events (a JSON list, e.g.
 * "[\"output\"]"), for as long as it runs; the source id, 0 when it could not
 * subscribe. */
guint tw_ipc_watch(const char *events, void (*changed)(gpointer data), gpointer data);

/* A screen in use, for settings that can differ from screen to screen. */
struct tw_screen {
	char *name;  // connector, e.g. DP-1
	char *id;    // what the config calls it: "make model serial", or the name
	char *label; // "1: DELL U2415 (DP-1)"
};
/* The screens in use, in the order tileWin lists them. */
GPtrArray *tw_ipc_screens(void);
/* A window that is open now, for picking its app. */
struct tw_open_app {
	char *id;    // Wayland app id, or X11 class
	char *title;
	bool x11;
};
/* One per app that has a window open, by title. */
GPtrArray *tw_ipc_open_apps(void);

/* main.c */
/*
 * Something went wrong: a banner over the page says what, until the page changes
 * or it is closed. With an action its button offers the next step, usually
 * "Try again".
 */
void settings_problem(struct settings *s, const char *text, const char *action,
	void (*callback)(gpointer data), gpointer data);
void settings_problem_clear(struct settings *s);
/*
 * Pages are built and read in the background: is this one, by a widget of it, the
 * one on view? What goes wrong on any other is not for the banner, it would be
 * said over a page it has nothing to do with.
 */
bool settings_page_on_view(struct settings *s, GtkWidget *widget);
/* The same with a text that is made up as it is said, without an action. */
void problem_text(struct settings *s, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
void settings_status(struct settings *s, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
/* Runs a compositor command if tileWin is running and reports failures. */
bool settings_command(struct settings *s, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
/* Schedule saving the documents; reload also reloads the compositor config. */
void settings_common_changed(struct settings *s, bool reload);
void settings_taskbar_changed(struct settings *s);
/* A mode config (windowmode.conf or tilemode.conf) changed: save and reload. */
void settings_mode_changed(struct settings *s, struct confdoc *doc);
void settings_refresh(struct settings *s);
char *settings_current_theme(void);
char *settings_current_mode(void);
/* Makes the settings window itself light or dark. */
void settings_apply_color_scheme(bool dark);
/* themecss.c: the window in the look of the theme that is on, made again when that changes */
struct tw_theme;
char *settings_theme_css(const struct tw_theme *theme);
void settings_apply_theme(void);
/* Whether the theme that is on is drawn flat with bevels, as Windows 95 (the last one applied). */
bool settings_theme_classic(void);
/* Whether it is the Atari ST theme: black and white, no colours of states. */
bool settings_theme_atari(void);

/* ui.c */
/* A setting found by the search of the settings window. */
struct ui_search_entry {
	char *page, *page_title, *group, *title, *subtitle, *keywords;
	GtkWidget *widget; // the row or group, NULL for the page itself or once it is gone
	int score;
};
/* Rows and groups created from now on belong to this page (NULL stops indexing). */
void ui_index_page(const char *name, const char *title, const char *keywords);
/* Something found that is not a row of a page (a widget of the catalog): it leads to page. */
void ui_index_entry(const char *page, const char *place, const char *title,
	const char *subtitle, const char *keywords);
/* Entries matching every word of the query, best first. Borrowed, free the array. */
GPtrArray *ui_search(const char *query);
/* The tileWin group of the Updates page: its newest release or source. */
GtkWidget *updates_group_new(struct settings *s, GtkWidget *content);
/* The first-run window (tilewin-settings --welcome). */
void welcome_show(struct settings *s);
/* A card of a theme for a GtkFlowBox: data "theme" and "title" say which. */
GtkWidget *theme_card_new(const char *name, const char *title);
GtkWidget *ui_page(const char *title, const char *description, GtkWidget **content);
/* A heading and a framed list; returns the list. Its parent is the group box. */
GtkWidget *ui_group(GtkWidget *content, const char *title, const char *description);
GtkWidget *ui_row(GtkWidget *group, const char *title, const char *subtitle,
		GtkWidget *control);
GtkWidget *ui_row_box(GtkWidget *row);
/* The handle a row is dragged by: two columns of three dots; the caller adds the drag. */
GtkWidget *ui_grip(const char *tooltip);
/* A row that says there is nothing here yet, and what to do about it. */
GtkWidget *ui_empty_row(GtkWidget *group, const char *icon, const char *title,
	const char *detail);
/*
 * Gives a dropdown these strings, in its own string list where it has one:
 * replacing the model of a dropdown whose list is open (or just closing)
 * crashes GTK. Returns whether anything changed.
 */
bool ui_drop_down_set_strings(GtkDropDown *dd, GtkStringList *strings);
/*
 * A switch or a number at the top level of taskbar.conf, added to keys; the
 * default is written as nothing at all. ui_taskbar_keys_refresh reads them in.
 */
void ui_taskbar_key(struct settings *s, GPtrArray *keys, GtkWidget *group, const char *key,
	const char *title, const char *hint, bool is_switch, int low, int high, int fallback);
void ui_taskbar_keys_refresh(GPtrArray *keys);
/*
 * presets.c: choosing instead of typing. Each wraps the entry a page saves
 * from and hides it; only "Custom…" of a presets dropdown shows it.
 * ui_presets takes over both arrays (of char *).
 */
GtkWidget *ui_presets(GtkWidget *entry, GPtrArray *values, GPtrArray *labels);
GtkWidget *ui_presets_static(GtkWidget *entry, const char *const *values,
	const char *const *labels);
GtkWidget *ui_color_field(GtkWidget *entry);
GtkWidget *ui_font_field(GtkWidget *entry);
GtkWidget *ui_folder_field(GtkWidget *entry, const char *title);
GPtrArray *ui_strings(void);
/* Installed apps with any of the categories (";" separated, NULL for all): their
 * commands ("exec ..." with exec_prefix, terminal ones in $term) and names. */
void ui_list_apps(const char *categories, bool exec_prefix, GPtrArray *values,
	GPtrArray *labels);
/* Presets of the installed screen lockers, screenshot tools, or apps of the
 * categories (their commands without "exec"). */
GtkWidget *ui_presets_lockers(GtkWidget *entry);
GtkWidget *ui_presets_screenshots(GtkWidget *entry);
GtkWidget *ui_presets_apps(GtkWidget *entry, const char *categories);
/* Presets of the installed terminals, each with its flag to run a command. */
GtkWidget *ui_presets_terminals(GtkWidget *entry);
/*
 * A dropdown of numbers for the spin button, which only "Custom…" shows: the
 * numbers ending with -1, or NULL for all of a narrow range or round ones of
 * a wide one. Each is labelled with format (NULL: "%d"), 0 with zero_label.
 */
GtkWidget *ui_spin_choice(GtkWidget *spin, const int *numbers, const char *format,
	const char *zero_label);
/* The app ids (or X11 classes) and names of the installed apps. */
void ui_list_app_ids(GPtrArray *ids, GPtrArray *names);
void ui_list_net_devices(GPtrArray *values, GPtrArray *labels);
void ui_list_batteries(GPtrArray *values, GPtrArray *labels);
void ui_list_gpus(GPtrArray *values, GPtrArray *labels);
/* The numbers (ending with -1) as values, each labelled with label_format. */
/* "Default" for the value not set, then each number as label_format shows it. */
void ui_list_numbers(GPtrArray *values, GPtrArray *labels, const char *label_format,
	const int *numbers);
/* The same as a choice: values[0] (labels[0]) is the default, written as nothing. */
void ui_taskbar_choice(struct settings *s, GPtrArray *keys, GtkWidget *group, const char *key,
	const char *title, const char *hint, const char *const *values, const char *const *labels);
/* The same with the choices in an order of their own: values[def] is the default. */
void ui_taskbar_choice_at(struct settings *s, GPtrArray *keys, GtkWidget *group,
	const char *key, const char *title, const char *hint, const char *const *values,
	const char *const *labels, guint def);
/*
 * A flat button with an icon. data is the button's own: it is freed (g_free)
 * with the button, so it must be allocated for this button alone.
 */
GtkWidget *ui_icon_button(const char *icon, const char *tooltip, bool sensitive,
		GCallback callback, gpointer data);
void ui_closure_free(gpointer data, GClosure *closure);
GtkWidget *ui_app_icon(const char *icon, int size);
/*
 * A button that started something slow: a spinner and text in it at once, not
 * clickable, until ui_button_ready (or after seconds, 30 for 0).
 */
void ui_button_busy(GtkWidget *button, const char *text, guint seconds);
void ui_button_ready(GtkWidget *button);
/* Every installed app that is meant to be shown, cached. Borrowed. */
list_t *ui_all_apps(void);
const struct tw_desktop_entry *ui_find_app(const char *id);
GtkWidget *ui_app_picker(const char *label, void (*callback)(const char *id, gpointer data),
		gpointer data);
/*
 * A small window to pick an icon: a name of the icon theme or an image file,
 * with a preview. clear_label adds a button that reports no icon (NULL for
 * none). apply is called with the chosen icon, or NULL when it was cleared.
 */
/* Asks for a program: a command to type, or an executable picked from disk. */
void ui_command_dialog(GtkWindow *parent, const char *title, const char *description,
	const char *current, void (*apply)(const char *command, gpointer data),
	gpointer data);

void ui_icon_dialog(GtkWindow *parent, const char *title, const char *description,
		const char *current, const char *fallback, const char *clear_label,
		void (*apply)(const char *icon, gpointer data), gpointer data);
char *ui_display_value(const char *value);
char *ui_input_value(const char *text);

struct app_list {
	GtkWidget *list;
	GPtrArray *ids; // char *
	void (*changed)(struct app_list *list, gpointer data);
	gpointer data;
	guint rebuild_id;
	/* Optional button on every row, e.g. to change an entry's icon. */
	const char *extra_icon, *extra_tooltip;
	void (*extra)(struct app_list *list, guint index, gpointer data);
	/* Optional icon shown for a row instead of the app's own one. */
	const char *(*row_icon)(struct app_list *list, guint index, gpointer data);
	/* Optional second button beside "Add app…", e.g. to add a command. */
	const char *add_other_label;
	void (*add_other)(struct app_list *list, gpointer data);
	/* Entries that are no desktop id are commands to run, not missing apps. */
	bool commands;
};
struct app_list *ui_app_list_new(GtkWidget *content, const char *title,
		const char *description, void (*changed)(struct app_list *, gpointer), gpointer data);
void ui_app_list_set(struct app_list *list, GPtrArray *ids);
/* Redraws the rows, e.g. after an entry's icon changed. */
void ui_app_list_refresh(struct app_list *list);
/* Adds an entry (unless it is there already), as picking it would. */
void ui_app_list_add(struct app_list *list, const char *id);

/* ~/.config/tileWin/wallpapers/<basename>.<ext>, NULL if there is none. */
char *ui_wallpaper_dropin(const char *basename);
void ui_wallpaper_remove_dropins(const char *basename);
/* Renders a `wallpaper` value, or the theme's wallpaper if it is NULL or "theme". */
/* Below the redraw, so a window that is waiting to be painted is painted first;
 * the pages that are not on screen yet come after the pictures of the one that
 * is. */
#define UI_PRIORITY_WALLPAPER (G_PRIORITY_DEFAULT_IDLE)
#define UI_PRIORITY_LAZY_PAGE (G_PRIORITY_DEFAULT_IDLE + 10)

/* Puts the wallpaper of a theme into an empty picture once the window is up. */
void ui_wallpaper_picture_fill(GtkWidget *picture, const char *wallpaper, const char *theme,
	int width, int height);
/* Lets the queue above run: called after the window has been painted once. */
void ui_wallpaper_fills_start(void);

GdkTexture *ui_wallpaper_texture(const char *wallpaper, const char *theme, int width,
		int height);

/* pages */
GtkWidget *theme_page_new(struct settings *s);
void theme_page_refresh(struct settings *s);
GtkWidget *wallpaper_page_new(struct settings *s);
void wallpaper_page_refresh(struct settings *s);
GtkWidget *taskbar_page_new(struct settings *s);
/* Whether a widget is on the taskbar of the mode in use (the welcome window). */
bool taskbar_has_widget(struct settings *s, const char *name);
/* Puts a widget at the start of the notification area, or takes it off the taskbar. */
void taskbar_set_widget(struct settings *s, const char *name, bool on);
void taskbar_page_refresh(struct settings *s);
GtkWidget *screensaver_page_new(struct settings *s);
void screensaver_page_refresh(struct settings *s);
GtkWidget *desktop_page_new(struct settings *s);
void desktop_page_refresh(struct settings *s);

/* widgets.c: the settings window of a widget, for the taskbar and the desktop */
char *widget_type_of(const char *name);
/* "CPU usage", "Clock (analog)"; description may be NULL. */
char *widget_title(const char *name, const char **description);
/* codewidgets.c: widgets written in C in ~/.config/tileWin/widgets */
char *code_widgets_dir(void);
/* The folder, made the first time with the guide and the examples. */
char *code_widgets_dir_made(void);
/* The names of its C files, without .c, sorted. */
GPtrArray *code_widgets_list(void);
/* The title of code:<name> from its source's @title, and its @description. */
char *code_widget_title(const char *widget, const char **description);
/* The Code widgets group of the Taskbar page: the folder, the widgets and whether they compiled. */
GtkWidget *code_widgets_group(struct settings *s, GtkWidget *content);
void code_widgets_refresh(GtkWidget *group);
/* The folder of the code widgets in the file manager, made with the examples first. */
void code_widgets_open_folder(struct settings *s);

/* addmenu.c: the popover of Add widget, with a search field and Open widgets folder */
GtkWidget *add_menu_entry(const char *title, const char *description);
/* The entry of a widget by its name: its title, its description; custom widgets marked. */
GtkWidget *add_menu_widget_entry(const char *name);
/* The Add widget button; build makes its entries (GtkWidget * of add_menu_entry) each
 * time it opens, which are sorted by title; free_data frees data with the button. */
GtkWidget *add_menu_new(struct settings *s, GPtrArray *(*build)(gpointer data), gpointer data,
	GDestroyNotify free_data);
/*
 * The Claude Code and Codex widget of older configs (claude, codex:2) are the
 * AI agent usage widget now, one for all accounts: in each layout of the
 * taskbar they become "agents", once; on the desktop the entry of "agents"
 * stays, else the first of theirs becomes it; their widget blocks go. True when
 * taskbar.conf changed.
 */
bool widgets_replace_old(struct confdoc *taskbar);
/* The entry of a widget in desktop_widgets, NULL if it has none. */
struct cstmt *widget_desktop_entry(struct settings *s, const char *widget);
/* desktop: also the options of its place on the desktop. */
void widget_dialog_open(struct settings *s, const char *name, bool desktop);
/* The right-click menus of the taskbar, put at the end of the Taskbar page. */
void menus_section_attach(struct settings *s, GtkWidget *content);
GtkWidget *startmenu_page_new(struct settings *s);
GtkWidget *about_page_new(struct settings *s);
/* page_cpu.c: the Processor page, limits on the clock of the cores */
GtkWidget *cpu_page_new(struct settings *s);
/* page_fingerprint.c: the fingers that unlock the lock screen */
GtkWidget *fingerprint_page_new(struct settings *s);
GtkWidget *login_page_new(struct settings *s);
void menus_page_refresh(struct settings *s);
GtkWidget *launcher_page_new(struct settings *s);
void launcher_page_refresh(struct settings *s);
GtkWidget *keyboard_page_new(struct settings *s);
void keyboard_page_refresh(struct settings *s);
GtkWidget *mouse_page_new(struct settings *s);
void mouse_page_refresh(struct settings *s);
GtkWidget *screen_page_new(struct settings *s);
void screen_page_refresh(struct settings *s);
GtkWidget *sound_page_new(struct settings *s);
void sound_page_refresh(struct settings *s);
GtkWidget *bluetooth_page_new(struct settings *s);
void bluetooth_page_refresh(struct settings *s);
GtkWidget *apps_page_new(struct settings *s);
void apps_page_refresh(struct settings *s);
GtkWidget *account_page_new(struct settings *s);
GtkWidget *backup_page_new(struct settings *s);
/* page_clipboard.c: the clipboard history, as Windows 11's System > Clipboard */
GtkWidget *clipboard_page_new(struct settings *s);
/* page_popups.c: apps that come and go with a shortcut (popups.conf) */
GtkWidget *popups_page_new(struct settings *s);
/* page_quickweb.c: the words of the keys of Quick web, and its shortcut */
GtkWidget *quickweb_page_new(struct settings *s);
/* page_keyboard.c, for other pages: recording keys and showing them */
void keyboard_record_keys(GtkWindow *parent, void (*done)(const char *keys, gpointer data),
	gpointer data);
char *keyboard_display_keys(const char *keys);
char *keyboard_normalize_keys(const char *keys);
void clipboard_page_refresh(struct settings *s);
/* page_updates.c: the system updates, and when they happen by themselves */
GtkWidget *updates_page_new(struct settings *s);
void updates_page_refresh(struct settings *s);
/* snaplayouts.c: the list of Snap layouts, on the Window behavior page */
void snaplayouts_section_attach(struct settings *s, GtkWidget *content);
void snaplayouts_section_refresh(struct settings *s);
/* backup.c: all settings as one .tar.gz. A restore keeps the settings it
 * replaces in tw_backup_auto_dir() first (saved_as: that copy). */
bool tw_backup_save(const char *file, char **error);
bool tw_backup_restore(const char *file, char **saved_as, char **error);
char *tw_backup_auto_dir(void);
/* Saves at once whatever is still waiting to be saved. */
void settings_flush(struct settings *s);
void account_page_refresh(struct settings *s);
GtkWidget *animations_page_new(struct settings *s);
void animations_page_refresh(struct settings *s);
GtkWidget *window_page_new(struct settings *s);
GtkWidget *datetime_page_new(struct settings *s);
void datetime_page_refresh(struct settings *s);
void window_page_refresh(struct settings *s);
GtkWidget *appwin_page_new(struct settings *s);
/* page_dns.c: the DNS service of tileWin (dns/), and what the Network page shares */
struct dns_preset {
	const char *value, *name;
};
/* Well-known DNS servers: address and provider, ending with NULL. */
extern const struct dns_preset dns_server_presets[];
/* The name of a value of presets (NULL: the servers), NULL if it is not one. */
const char *dns_preset_name(const struct dns_preset *presets, const char *value);
bool dns_valid_name(const char *text);
bool dns_service_installed(void);
/* Whether the DNS of the computer goes through the service. */
bool dns_service_enabled(void);
/* NetworkManager's own servers for all networks, with their files; "" if none. */
char *dns_networkmanager_global(void);
GtkWidget *dns_page_new(struct settings *s);
GtkWidget *kernel_page_new(struct settings *s);
GtkWidget *devices_page_new(struct settings *s);
void dns_page_refresh(struct settings *s);
/* page_network.c: IP address and Wi-Fi password of each network; and the DNS
 * servers of single networks, a section of the DNS page */
GtkWidget *network_page_new(struct settings *s);
void network_dns_section_attach(struct settings *s, GtkWidget *content);
void network_page_refresh(struct settings *s);
void appwin_page_refresh(struct settings *s);

#endif
