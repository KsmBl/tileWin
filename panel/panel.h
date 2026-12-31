#ifndef _TILEWIN_PANEL_H
#define _TILEWIN_PANEL_H
#include <cairo.h>
#include <json.h>
#include <stdbool.h>
#include <stdint.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include "cursor-shape-v1-client-protocol.h"
#include "ext-data-control-v1-client-protocol.h"
#include "ext-foreign-toplevel-list-v1-client-protocol.h"
#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"
#include "list.h"
#include "loop.h"
#include "pool-buffer.h"
#include "tw_theme.h"
#include "twconf.h"
#include "viewporter-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "virtual-keyboard-unstable-v1-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "wlr-screencopy-unstable-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"

struct panel;
struct panel_output;
struct psurface;
struct widget;
struct popup;
struct tw_desktop_entry;

struct pbox {
	int x, y, width, height;
};

static inline bool pbox_contains(const struct pbox *b, double x, double y) {
	return x >= b->x && y >= b->y && x < b->x + b->width && y < b->y + b->height;
}

/* ---------- surfaces ---------- */

struct hotspot {
	struct pbox box;
	struct widget *widget;
	int kind;
	int64_t id;
	char *str;
	bool slider; // Left and Right change it, Enter does not click it
};

struct psurface_impl {
	void (*render)(struct psurface *s, cairo_t *cairo);
	void (*pointer_motion)(struct psurface *s, double x, double y);
	void (*pointer_leave)(struct psurface *s);
	void (*pointer_button)(struct psurface *s, double x, double y,
		uint32_t button, bool pressed);
	void (*pointer_axis)(struct psurface *s, double x, double y, int direction);
	// scrolled sideways (a touchpad, a tilting wheel): -1 to the left, 1 to the right
	void (*pointer_axis_h)(struct psurface *s, double x, double y, int direction);
	void (*key)(struct psurface *s, xkb_keysym_t sym, const char *utf8,
		uint32_t modifiers);
	void (*keyboard_leave)(struct psurface *s);
	void (*configured)(struct psurface *s);
	void (*closed)(struct psurface *s);
};

struct psurface {
	struct panel *panel;
	struct panel_output *output;
	const struct psurface_impl *impl;
	void *data;
	struct wl_surface *surface;
	struct zwlr_layer_surface_v1 *layer_surface;
	struct wp_viewport *viewport;
	struct wp_fractional_scale_v1 *fractional;
	int width, height; // logical size configured by the compositor
	int req_width, req_height;
	int scale;         // whole, for sizes of icons: the next whole number above the real one
	double exact;      // what the compositor prefers (1.5), 0 until it has said
	struct pool_buffer buffers[2];
	struct pool_buffer *shown; // the one last committed, to compare the next with
	bool configured, dirty, frame_pending, catcher;
	struct wl_callback *frame; // the frame asked for, until it is done
	bool touch_scroll; // a finger dragged up or down scrolls it (popups)
	struct pbox touch_drag; // where a finger drags instead, e.g. a scrollbar; empty for none
	list_t *hotspots; // struct hotspot *
	struct hotspot *hover;
	struct wl_list link; // panel::surfaces
};

struct psurface *psurface_create(struct panel *panel, struct panel_output *output,
	const struct psurface_impl *impl, void *data,
	enum zwlr_layer_shell_v1_layer layer, const char *name_space);
/* A transparent full-output surface that reports clicks outside popups. */
struct psurface *psurface_create_catcher(struct panel *panel,
	struct panel_output *output, const struct psurface_impl *impl, void *data);
void psurface_destroy(struct psurface *s);
void psurface_set_size(struct psurface *s, int width, int height);
void psurface_set_dirty(struct psurface *s);
void psurface_render(struct psurface *s);
void psurface_add_hotspot(struct psurface *s, int x, int y, int width, int height,
	struct widget *widget, int kind, int64_t id, const char *str);
struct hotspot *psurface_hotspot_at(struct psurface *s, double x, double y);
void psurface_clear_hotspots(struct psurface *s);
/* The hotspot added last is a slider. */
void psurface_hotspot_is_slider(struct psurface *s);

/* ---------- outputs and seats ---------- */

struct panel_output {
	struct panel *panel;
	struct wl_output *wl_output;
	struct zxdg_output_v1 *xdg_output;
	uint32_t wl_name;
	char *name;
	int scale;
	enum wl_output_subpixel subpixel;
	int x, y, width, height;
	bool ready;
	struct psurface *bar;
	struct psurface *desktop, *desktop_bg; // desktop icons and desktop input surface
	struct wl_list link; // panel::outputs
};

struct panel_seat {
	struct panel *panel;
	struct wl_seat *wl_seat;
	uint32_t wl_name;

	struct wl_pointer *pointer;
	struct psurface *pointer_focus;
	double px, py;
	uint32_t enter_serial;
	struct wl_surface *cursor_surface;
	struct wl_cursor_theme *cursor_theme;
	double axis_accum;
	double axis_h_accum; // the same, sideways

	// one finger on the touchscreen, turned into the clicks of a mouse
	struct wl_touch *touch;
	struct psurface *touch_focus;
	int32_t touch_id;
	bool touch_down;
	int touch_state;         // enum touch_state in wayland.c
	double touch_x0, touch_y0; // where the finger came down
	double touch_x, touch_y;
	double touch_scroll;     // finger travel not yet turned into scroll steps
	struct loop_timer *hold_timer;

	struct wl_keyboard *keyboard;
	struct psurface *keyboard_focus;
	struct xkb_context *xkb_context;
	struct xkb_keymap *xkb_keymap;
	struct xkb_state *xkb_state;
	int32_t repeat_rate, repeat_delay;
	struct loop_timer *repeat_timer;
	uint32_t repeat_key;

	struct wl_list link; // panel::seats
};

extern const struct wl_seat_listener panel_seat_listener;
void panel_seat_destroy(struct panel_seat *seat);
/* Ctrl (1) and Shift (2) of a seat whose keyboard is on one of our surfaces. */
uint32_t panel_modifiers(struct panel *panel);

/* ---------- compositor state ---------- */

struct pwindow {
	int64_t id;
	char *app_id;
	char *title;
	char *workspace;
	char *output;
	char *identifier; // foreign toplevel identifier
	int pid;
	bool focused, urgent, minimized, maximized, floating, above, fullscreen;
	bool own_frame;   // the app asked to draw its own title bar (client-side decorations)
	bool tilewin_bar; // ...and gets tileWin's instead (window_bar, windowbar.c)
	int order; // creation order
	int64_t parent; // the window it is a dialog of, 0 for none
	int x, y, width, height; // its frame, title bar included, on its output
	int title_height;        // the title bar at the top of it
	int output_x, output_y;  // where its output is in the layout
};

struct pworkspace {
	char *name;
	int num;
	char *output;
	bool focused, visible, urgent;
};

struct panel_state {
	list_t *windows;    // struct pwindow *
	list_t *workspaces; // struct pworkspace *
	char *mode;         // "tile" or "window"
	char *focused_output;
	char *main_output; // the main display: desktop icons, "outputs main" taskbar
	char *focused_workspace;
	char *keyboard_layout;
	int64_t focused_window;
	int double_click_ms; // "double_click_time" of the compositor
	bool battery_saver; // on battery and low: the charts stop reading in the background
	bool keep_awake;    // the switch of the power flyout: nothing saves power for now
	bool locked;        // the session lock screen covers the desktop
};

/* ---------- config ---------- */

enum layout_index {
	LAYOUT_TILE = 0,
	LAYOUT_WINDOW = 1,
};

struct layout_config {
	bool bottom;
	int height; // 0 = theme default
	list_t *left, *center, *right; // struct widget *
};

struct menu_item {
	char *label;
	char *command;
	char *icon;
	list_t *children; // struct menu_item *, submenu if non-NULL
	bool separator, disabled, checked, bold;
	bool themes; // a submenu of the installed themes, filled each time it opens
};

struct panel_config {
	struct twconf_node *root;
	char *font;
	list_t *outputs; // char *, NULL for all
	char *terminal;
	struct layout_config layouts[2];
	list_t *widgets; // struct widget * (all instances)
	list_t *desk_widgets; // struct deskwidget *, the widgets on the desktop
	struct twconf_node *startmenu;
	int tooltip_delay;
	// the sched_ext scheduler while a window fills a screen (scheduler.c)
	char *fullscreen_scheduler, *fullscreen_scheduler_mode;
	char *alignment;    // left, center, or NULL for the theme's
	bool desktop_icons;
	// the desktop grid: the picture, the cell it sits in and the outer margin
	int desktop_icon_size, desktop_cell_width, desktop_cell_height, desktop_margin;
};

/* ---------- widgets ---------- */

struct render_ctx {
	struct panel *panel;
	struct psurface *surface;
	struct panel_output *output;
	cairo_t *cairo;
	int height;
	enum pstyle_value {
		PSV_CLASSIC,
		PSV_LUNA,
		PSV_AERO,
		PSV_FLAT,
		PSV_FLUENT,
	} style;
	bool bottom;
	bool centered;      // measuring for a centered group
	bool pointer_inside;
	bool pressed;
	double px, py;
};

/* bar.c render helpers */
const char *bar_font(struct panel *panel);
const char *bar_bold_font(struct panel *panel);
uint32_t bar_fg(struct panel *panel);
/* Text color of a widget type: theme key "<type>.fg", else the panel color. */
uint32_t widget_fg(struct panel *panel, const char *type);
bool render_hover(struct render_ctx *ctx, struct pbox box);
bool render_pressed(struct render_ctx *ctx, struct pbox box);
int render_text_width(struct render_ctx *ctx, const char *font, const char *text);
/* Background of a clickable item in the current style. */
void render_item_bg(struct render_ctx *ctx, struct pbox box, bool active,
	bool hover, bool pressed);
list_t *panel_named_menu(struct panel *panel, const char *name);
list_t *taskbar_window_menu(struct panel *panel, struct pwindow *win);
bool taskbar_activate_index(struct panel *panel, int index);
list_t *start_default_menu(struct panel *panel);

#define WIDGET_HISTORY 32

/* What a widget measures right now, drawn by the desktop styles (gadgets.c). */
struct widget_sample {
	int percent;                 // 0 to 100, -1 when it measures nothing that has a scale
	int history[WIDGET_HISTORY]; // the last percentages, oldest first
	bool has_history;
	char value[48];              // the reading, e.g. "37%" or "12.4 W"
	char detail[96];             // more of it, e.g. "5.9 of 16 GiB"; may be empty
	bool warning, critical;      // over the levels the widget warns at
	// instead of the percentages: up to two series of real values, oldest
	// first (the network: bytes per second down and up), which the chart
	// draws as lines of their own on a scale it labels
	int series_count;
	double series[2][WIDGET_HISTORY];
	char series_name[2][16];
	bool series_rate; // bytes per second, labelled B/s, kB/s, MB/s
};

struct gadget_ctx;
struct gadget_palette;

struct widget_impl {
	const char *type;
	void (*init)(struct widget *w);
	void (*destroy)(struct widget *w);
	/* Width for this output; return -1 to take all remaining space. */
	int (*measure)(struct widget *w, struct render_ctx *ctx);
	void (*render)(struct widget *w, struct render_ctx *ctx, struct pbox box);
	/* Returns true when the click was consumed. */
	bool (*click)(struct widget *w, struct psurface *s, struct hotspot *hs,
		uint32_t button, double x, double y);
	bool (*scroll)(struct widget *w, struct psurface *s, struct hotspot *hs,
		int direction);
	char *(*tooltip)(struct widget *w, struct hotspot *hs);
	void (*set_active)(struct widget *w, bool active);
	void (*state_changed)(struct widget *w);
	/* What it measures, for the desktop styles that draw it their own way. */
	bool (*sample)(struct widget *w, struct widget_sample *sample);
	/* A desktop style of its own (ctx->style); false leaves it to the common ones. */
	bool (*draw_gadget)(struct widget *w, struct gadget_ctx *ctx,
		const struct gadget_palette *pal);
	/*
	 * Dragging on the taskbar: a press of the left button on the widget (true when
	 * it may drag from there), the pointer moving while the button is held, and
	 * the button let go (true when it was a drag, which then is no click).
	 */
	bool (*press)(struct widget *w, struct psurface *s, struct hotspot *hs, double x, double y);
	void (*drag)(struct widget *w, struct psurface *s, double x, double y);
	bool (*drop)(struct widget *w, struct psurface *s, double x, double y);
	/*
	 * Entries of its own for the top of its right-click menu, struct menu_item *;
	 * NULL for none. The caller frees them.
	 */
	list_t *(*menu_items)(struct widget *w);
};

struct widget {
	const struct widget_impl *impl;
	struct panel *panel;
	char *name;
	struct twconf_node *conf; // may be NULL
	struct twconf_node *desk; // its entry in desktop_widgets, whose words win; NULL on the taskbar
	void *data;
	bool active;
	char *on_click, *on_middle_click, *on_right_click;
	char *on_scroll_up, *on_scroll_down;
	list_t *menu; // struct menu_item *, NULL if none
	// the status icons widget this one is drawn in (an icon of it), else NULL
	struct widget *parent;
};

const struct widget_impl *widget_impl_find(const char *type);
/* The "widget <name>" block of the taskbar config being loaded, or NULL. */
struct twconf_node *widget_block(struct panel *panel, const char *name);
/* Sets the config widget_block looks in while widgets are made, NULL after. */
void widget_block_root(struct twconf_node *root);
struct widget *widget_create(struct panel *panel, const char *name,
	struct twconf_node *conf);
/* A widget whose own settings (desk, e.g. its desktop_widgets entry) come before conf. */
struct widget *widget_create_with(struct panel *panel, const char *name,
	struct twconf_node *conf, struct twconf_node *desk);
/*
 * What a click or the wheel on a widget does, wherever it sits: the on_click
 * and similar commands, else the widget's own handling. False when nothing
 * took it, so the host can show its menu.
 */
bool widget_handle_button(struct panel *panel, struct psurface *s, struct hotspot *hs,
	uint32_t button, double x, double y);
void widget_handle_scroll(struct panel *panel, struct psurface *s, struct hotspot *hs,
	int direction);
void widget_destroy(struct widget *w);
/* bar.c: a widget that goes is no longer dragged from. */
void bar_widget_gone(struct widget *w);
/*
 * The command that opens the settings of this widget where it is: its dialog
 * over the Taskbar page, or for a widget on the desktop over the Desktop page.
 */
char *widget_settings_command(struct widget *w);
const char *widget_conf(struct widget *w, const char *key, const char *fallback);
int widget_conf_int(struct widget *w, const char *key, int fallback);
bool widget_conf_bool(struct widget *w, const char *key, bool fallback);
uint32_t widget_conf_color(struct widget *w, const char *key, uint32_t fallback);

extern const struct widget_impl widget_start;
extern const struct widget_impl widget_taskbar;
extern const struct widget_impl widget_quicklaunch;
extern const struct widget_impl widget_workspaces;
extern const struct widget_impl widget_title;
extern const struct widget_impl widget_tray;
extern const struct widget_impl widget_clock;
extern const struct widget_impl widget_status;
extern const struct widget_impl widget_volume;
extern const struct widget_impl widget_battery;
extern const struct widget_impl widget_network;
extern const struct widget_impl widget_bluetooth;
extern const struct widget_impl widget_cpu;
extern const struct widget_impl widget_memory;
extern const struct widget_impl widget_disk;
extern const struct widget_impl widget_gpu;
extern const struct widget_impl widget_net;
extern const struct widget_impl widget_storage;
extern const struct widget_impl widget_power;
extern const struct widget_impl widget_brightness;
extern const struct widget_impl widget_keyboard;
extern const struct widget_impl widget_modeswitch;
extern const struct widget_impl widget_showdesktop;
extern const struct widget_impl widget_search;
extern const struct widget_impl widget_separator;
extern const struct widget_impl widget_spacer;
extern const struct widget_impl widget_notifications;
extern const struct widget_impl widget_git;
extern const struct widget_impl widget_claude;
extern const struct widget_impl widget_codex;
extern const struct widget_impl widget_agents;
extern const struct widget_impl widget_kernel;
extern const struct widget_impl widget_ports;
extern const struct widget_impl widget_updates;
extern const struct widget_impl widget_wifiradar;
extern const struct widget_impl widget_code;
/* widgets/code.c: widgets written in C in ~/.config/tileWin/widgets, compiled as they change */
void code_widgets_init(struct panel *panel);
/* "panel codewidget <widget> menu <id> [which]": an entry of its own menu was chosen. */
void code_widget_command(struct panel *panel, int argc, char **argv);
/* The widget's own entries, a separator and then items, in one list for menu_open. */
list_t *widget_menu_with_own(struct widget *w, list_t *items);

/* ---------- panel ---------- */

struct panel {
	bool running;
	struct loop *loop;
	struct wl_display *display;
	struct wl_compositor *compositor;
	struct wl_shm *shm;
	struct zwlr_layer_shell_v1 *layer_shell;
	struct zxdg_output_manager_v1 *xdg_output_manager;
	struct wp_cursor_shape_manager_v1 *cursor_shape_manager;
	struct wp_viewporter *viewporter;
	struct wp_fractional_scale_manager_v1 *fractional_scale;
	struct zwp_virtual_keyboard_manager_v1 *virtual_keyboard_manager;
	struct ext_foreign_toplevel_list_v1 *toplevel_list;
	struct ext_foreign_toplevel_image_capture_source_manager_v1 *toplevel_capture;
	struct ext_image_copy_capture_manager_v1 *copy_capture;
	struct zwlr_screencopy_manager_v1 *screencopy;
	uint32_t screencopy_version;
	struct wl_list outputs;  // panel_output::link
	struct wl_list seats;    // panel_seat::link
	struct wl_list surfaces; // psurface::link

	char *socket_path;
	int ipc_cmd_fd;
	int ipc_event_fd;
	struct panel_state state;
	struct loop_timer *tree_timer;

	char *config_path;

	bool config_path_given; // -c: no looking for the file again
	struct panel_config *config;
	struct tw_theme *theme;
	enum layout_index layout;
	int inotify_fd;
	int config_watch, theme_watch, desktop_watch;
	struct loop_timer *reload_timer;

	// a desktop widget is being measured or drawn: the colors of the desktop
	// cards, not of the taskbar
	bool desktop_pass;
	bool desktop_card; // and it sits on a card of its own

	struct popup *popup;
	struct psurface *tooltip;
	struct loop_timer *tooltip_timer;
	struct psurface *tooltip_source;
	struct hotspot tooltip_hotspot;
	bool tooltip_pending;
};

/* panel style derived from the theme */
enum pstyle {
	PS_CLASSIC,
	PS_LUNA,
	PS_AERO,
	PS_FLAT,
	PS_FLUENT,
};
enum pstyle panel_style(struct panel *panel);
/*
 * The Atari ST theme: the classic look (PS_CLASSIC) with flat black outlines,
 * which some parts draw in GEM's own way (the menu bar, its menus, alerts).
 */
bool panel_atari(struct panel *panel);
/*
 * The Starship Console theme: the flat look (PS_FLAT) on black, its buttons and
 * menus drawn as blocks of colour with round ends; panel_console_color gives
 * the colours of its palette (palette.colors) in turn.
 */
bool panel_console(struct panel *panel);
uint32_t panel_console_color(struct panel *panel, int index);
/* Whether the start button and the windows sit in the middle of the taskbar
 * (Windows 11), as taskbar.conf's alignment or the theme has it. */
bool panel_centered(struct panel *panel);

/* main.c */
void panel_set_dirty(struct panel *panel);
/* Draws again only what shows that widget: the taskbars, or its desktop cards. */
void widget_set_dirty(struct widget *w);
void panel_request_reload(struct panel *panel);
struct panel_output *panel_focused_output(struct panel *panel);
/* The main display, where the Start menu opens from the keyboard (as on Windows). */
struct panel_output *panel_main_output(struct panel *panel);
struct panel_seat *panel_first_seat(struct panel *panel);

/* wayland.c */
bool panel_wayland_init(struct panel *panel);
void panel_wayland_fini(struct panel *panel);
void panel_outputs_update_bars(struct panel *panel);

/* bar.c */
void bar_create(struct panel_output *output);
void bar_destroy(struct panel_output *output);
int bar_height(struct panel *panel);
void bar_run_command(struct panel *panel, const char *command, const char *context_id);
void bar_handle_panel_command(struct panel *panel, const char *args);
void bar_hide_tooltip(struct panel *panel);

/* ipc.c */
bool ipc_panel_init(struct panel *panel);
void ipc_panel_fini(struct panel *panel);
void ipc_panel_readable(struct panel *panel);
bool ipc_panel_command(struct panel *panel, const char *command);
/* A request answered at once; the answer is the caller's, NULL without one. */
struct json_object *ipc_request(struct panel *panel, uint32_t type, const char *payload);
bool ipc_panel_commandf(struct panel *panel, const char *fmt, ...);
void ipc_panel_refresh_tree(struct panel *panel);
void ipc_panel_refresh_workspaces(struct panel *panel);
void ipc_panel_refresh_inputs(struct panel *panel);
/* The parsed reply of a request without a payload, e.g. IPC_GET_INPUTS. */
json_object *ipc_panel_request(struct panel *panel, uint32_t type);
struct pwindow *panel_find_window(struct panel *panel, int64_t id);

/* config.c */
struct panel_config *panel_config_load(struct panel *panel, const char *path);
void panel_config_free(struct panel_config *config);
char *panel_default_config_path(void);
list_t *menu_items_parse(struct twconf_node *node);
void menu_items_free(list_t *items);
struct menu_item *menu_item_new(const char *label, const char *command);
struct menu_item *menu_item_separator(void);
/* Icon for a menu entry without one, from its command or submenu label; NULL if none. */
char *menu_default_icon(const char *label, const char *command);
/* Gives the entries of a menu (not its submenus) their default icons. */
void menu_items_default_icons(list_t *items);

/* popup.c */
enum popup_kind {
	POPUP_MENU,
	POPUP_STARTMENU,
	POPUP_RUN,
	POPUP_CALENDAR,
	POPUP_LAUNCHER,
	POPUP_NETWORK,
	POPUP_VOLUME,
	POPUP_POWER,
	POPUP_CPU,
	POPUP_MEMORY,
	POPUP_DIALOG,
	POPUP_SHUTDOWN,
	POPUP_NOTIFICATIONS,
	POPUP_QUICKSETTINGS,
	POPUP_BLUETOOTH,
	POPUP_SNIP,
	POPUP_CLIPBOARD,
	POPUP_EMOJI,
	POPUP_INFO,
	POPUP_HUNG,
	POPUP_SNAPLAYOUTS,
	POPUP_SHORTCUTS,
	POPUP_QUICKWEB,
};
struct popup_anchor {
	struct panel_output *output;
	int x, y;         // output-local position of the anchor point
	bool above;       // open above the anchor (bottom bar)
	bool right_align; // align the right edge to x
};
void popup_close_all(struct panel *panel);
bool popup_is_open(struct panel *panel, enum popup_kind kind);
void menu_open(struct panel *panel, list_t *items, bool owns_items,
	struct popup_anchor anchor, const char *context_id);
void startmenu_toggle(struct panel *panel, struct panel_output *output, bool search);
/* commandcenter.c: the Command Center of modernCC (startmenu.layout command) */
void command_center_toggle(struct panel *panel, struct panel_output *output);
/* shutdown.c: the shut down dialog of the theme */
void shutdown_dialog_open(struct panel *panel, struct panel_output *output, bool logoff);
void rundialog_open(struct panel *panel, struct panel_output *output);
/* "<title> is not responding": end the app or wait for it (Windows' dialog). */
void hungdialog_open(struct panel *panel, int64_t con_id, const char *title, const char *app_id);
/* The app answers again (or is gone): its dialog closes. */
void hungdialog_close(struct panel *panel, int64_t con_id);
/* The same with the box already filled, e.g. with a file that was browsed to. */
void rundialog_open_with(struct panel *panel, struct panel_output *output,
		const char *prefill);
/* flyouts.c: the clock and calendar flyout of the clock widget */
void calendar_toggle(struct panel *panel, struct popup_anchor anchor, const char *settings);
void launcher_toggle(struct panel *panel, struct panel_output *output);
/* quickweb.c: a web address typed a word a key ("panel quickweb", quickweb.conf) */
void quickweb_toggle(struct panel *panel, struct panel_output *output);
struct popup_anchor popup_anchor_for_bar(struct psurface *bar, int x, int width);
/* A menu entry of a tray icon was clicked ("panel tray_event <service> <path> <id>"). */
void tray_handle_event_command(struct panel *panel, const char *service,
	const char *path, int id);

/* desktop.c */
char *desktop_directory(void);
void desktop_create(struct panel_output *output);
void desktop_destroy(struct panel_output *output);
/* The icons move to the new main display. */
void desktop_main_output_changed(struct panel *panel);
void desktop_dir_changed(struct panel *panel);
void desktop_handle_command(struct panel *panel, int argc, char **argv);
/* deskprops.c: the Properties dialog of a desktop icon */
void deskprops_open(struct panel *panel, struct panel_output *output, const char *path,
	const char *label, char *const *icons);
/* The file or folder an icon opens (a link's target), NULL for programs and remote places. */
char *deskprops_local_target(const char *path);
char *deskprops_content_type(const char *path);
/* Opens what an icon opens with the program of that desktop id. */
void deskprops_open_with(struct panel *panel, const char *path, const char *app_id);

/* deskwidgets.c: widgets on the desktop */
void deskwidgets_load(struct panel *panel, struct panel_config *config);
void deskwidgets_free(struct panel_config *config);
/* Creates and removes their surfaces for the screens there are. */
void deskwidgets_update(struct panel *panel);
void deskwidgets_output_gone(struct panel_output *output);
void deskwidgets_set_dirty(struct panel *panel);
void deskwidgets_widget_dirty(struct widget *w);
/* The windows, desktops or mode changed: the widgets on the desktop hear it too. */
void deskwidgets_state_changed(struct panel *panel);
void deskwidgets_handle_command(struct panel *panel, int argc, char **argv);
/*
 * Where a box a desktop widget drew in lies on its screen; false when s is
 * not a desktop widget.
 */
bool deskwidget_place(struct psurface *s, struct pbox box, struct pbox *out);
/* Whether a widget on the desktop of that screen covers the cell. */
bool deskwidgets_cover(struct panel_output *output, int col, int row);
/* The grid changed (its size, or a screen): the widgets move along. */
void deskwidgets_grid_changed(struct panel *panel);

/* desktop.c: the grid the icons and the widgets on the desktop sit in */
struct desk_grid {
	int margin, cell_w, cell_h;
	int columns, rows; // that fit on the screen, below or above the taskbar
};
void desktop_grid(struct panel_output *output, struct desk_grid *grid);
/* The widgets on the desktop moved: the icons make room. */
void desktop_widgets_moved(struct panel *panel);

/* gadgets.c: the desktop styles of the widgets */
struct gadget_ctx {
	struct panel *panel;
	struct widget *widget;
	const char *style;
	cairo_t *cairo;
	double width, height; // of the card, in surface pixels
	double scale;         // how big the text is drawn, 1 for a cell of 100 pixels
	bool card;            // draws the background of the card
	bool hover, pressed;
	bool pointer;         // the pointer is over the card, at px, py
	double px, py;
	// the card's surface: hotspots of parts of the card (added over the whole card's)
	struct psurface *surface;
};
/* The colors the desktop styles are drawn in, from the theme and its scheme. */
struct gadget_palette {
	enum gadget_look {
		GADGET_CLASSIC, // Windows 95: grey, raised edges
		GADGET_LUNA,    // XP: soft blue gradient
		GADGET_AERO,    // 7: glass with a glossy top
		GADGET_METRO,   // 8: flat tiles in a strong color
		GADGET_FLAT,    // 10: flat, translucent
		GADGET_FLUENT,  // 11: rounded, mica
	} look;
	bool dark;
	uint32_t bg, bg2, fg, dim, accent, accent2, border, track, grid, face;
	uint32_t warning, critical;
	double radius;
	bool shadow;       // text gets a shadow: glass, or no card behind it
	bool mono;         // the Atari ST: the paper and the ink alone, no greys or red
	char family[160]; // font family, without a size
};
/* w picks the color of a Windows 8 tile and may be NULL. */
void gadget_palette(struct panel *panel, struct widget *w, bool card,
	struct gadget_palette *pal);
/* Draws the card of a desktop widget: its background in the look of the theme. */
void gadget_draw_card(struct gadget_ctx *ctx, const struct gadget_palette *pal);
/* Draws a widget in one of its own desktop styles; false for "compact" and "tile". */
bool gadget_draw(struct gadget_ctx *ctx);
/* Draws the name of the widget under a tile, returns the height it took. */
double gadget_draw_caption(struct gadget_ctx *ctx, const struct gadget_palette *pal,
	const char *text);

/* flyouts.c */
#define TW_DATETIME_SETTINGS "exec tilewin-settings --page datetime"
#define TW_NETWORK_SETTINGS "exec tilewin-settings --page network"
/* Anchor at the tray end of the taskbar on an output. */
struct popup_anchor flyout_anchor(struct panel *panel, struct panel_output *output);
void flyout_network_toggle(struct panel *panel, struct popup_anchor anchor, const char *settings);
/*
 * The network flyout with that network open, scrolled to it; with password,
 * its field for the password (a new network, or a saved one whose password
 * was turned down).
 */
void flyout_network_open_for(struct panel *panel, struct popup_anchor anchor, const char *ssid,
	bool password);
/* The network the flyout connects to now, NULL for none. */
const char *flyout_network_connecting(void);
void flyout_volume_toggle(struct panel *panel, struct popup_anchor anchor, const char *mixer);
void flyout_power_toggle(struct panel *panel, struct popup_anchor anchor, const char *settings);
/* Takes down the charge of the battery for the chart of the power flyout, for
 * the whole session. */
void battery_history_init(struct panel *panel);
void battery_history_fini(void);
/* task_manager: command of the footer link, NULL for btop/htop/top in the terminal */
void flyout_cpu_toggle(struct panel *panel, struct popup_anchor anchor, const char *task_manager);
void flyout_memory_toggle(struct panel *panel, struct popup_anchor anchor,
		const char *task_manager);
/*
 * infoflyouts.c: what a click on a widget without a flyout of its own opens
 * (disk, gpu, net, storage, power, keyboard, title and git widgets).
 */
void info_flyout_toggle(struct widget *w, struct popup_anchor anchor);
/* Keeps reading the figures of a widget's flyout while it is closed, for its chart. */
void info_flyout_record(struct widget *w);
void info_flyout_forget(struct widget *w);
/* The last minute of CPU and memory use, kept while their widgets are on the taskbar. */
/* pulse.c: one "pactl subscribe" for all that listen. started: the sound
 * server is there (again), read what it has; lost: it went away. */
void pulse_listen(struct panel *panel, void (*event)(void *data, const char *line),
	void (*started)(void *data), void (*lost)(void *data), void *data);
void pulse_unlisten(void *data);
void flyout_history_hold(struct panel *panel);
void flyout_history_release(void);
/* git.c, for its flyout */
const char *git_widget_repo(struct widget *w);
struct tw_claude_usage;
struct tw_usage_tool;
/*
 * widgets/agents.c: one account of the AI agent usage widget, as its flyout
 * shows it (the widgets agents, and claude and codex of older configs).
 */
struct agents_view {
	const char *name;                    // "Claude Code", "Antigravity Gemini"
	int agent;                           // enum tw_agent
	const char *group;                   // Antigravity: its group of models, else NULL
	const struct tw_usage_tool *tool;    // Claude Code and Codex, else NULL
	const struct tw_claude_usage *usage; // NULL when nothing is known yet
	bool connect;                        // Claude Code that does not show its limits yet
	int running;                         // sessions of it running on this computer
	const char *models;                  // what they run with, "" for nothing known
	// the usage rose while nothing of it ran here: used elsewhere, by this much
	bool elsewhere;
	double elsewhere_share;
	time_t elsewhere_at;
	const char *allowance;               // Copilot: the name of its allowance, else NULL
	bool checks;                         // the accounts are asked (account_checks)
	// Antigravity: the readings of its limit used most, for the charts (no history file)
	const struct tw_claude_point *points;
	int point_count;
	const struct tw_claude_usage *chart_usage; // and the windows its charts draw
	// auto-resume after a critical usage window resets (agentresume.c)
	bool resume_enabled;
	bool resume_scheduled;
	bool resume_deferred;
	time_t resume_fire_at;
	int resume_delay;
	int resume_terminals;
};
/* agentresume.c: automatic resume of interactive agent terminal sessions after reset */
void agent_resume_init(struct panel *panel);
/* updates_auto.c: the automatic checks for system updates, with or without the widget */
void updates_auto_init(struct panel *panel);
void agent_resume_fini(void);
void agent_resume_lock_changed(struct panel *panel);
/* How many accounts it shows, their values read again now; 0 for another widget. */
int agents_widget_accounts(struct widget *w);
/* Account i; false when there is none. */
bool agents_widget_view(struct widget *w, int i, struct agents_view *out);
/* The account its flyout shows, and choosing another. */
int agents_widget_current(struct widget *w);
void agents_widget_pick(struct widget *w, int i);
/* Whether the flyout is of one account alone (opened from its part of a desktop card). */
bool agents_widget_alone(struct widget *w);
struct tw_kernel_auto;
struct tw_kernel_auto_summary;
/* widgets/kernel.c: the state of the kernel updates, read again now; NULL for another widget. */
const struct tw_kernel_auto *kernel_widget_state(struct widget *w,
	struct tw_kernel_auto_summary *sum);
struct tw_ports;
/* widgets/ports.c: the ports, read again now with their programs; NULL for another widget. */
const struct tw_ports *ports_widget_state(struct widget *w);
/* widgets/updates.c: the system updates, as tilewin-updates wrote them last. */
enum updates_kind {
	UPDATES_UNKNOWN,
	UPDATES_IDLE,
	UPDATES_CHECKING,
	UPDATES_INSTALLING,
	UPDATES_CLEANING,
	UPDATES_ERROR,
};
struct updates_item {
	char *name, *old, *new; // old is "" where the package manager does not tell it
};
struct updates_view {
	enum updates_kind state;
	int count;            // updates there are
	int done, total;      // how far an installation is
	bool downloading;     // still downloading them
	bool restart;         // installed something that wants a restart, not restarted yet
	long long checked, installed; // when, 0 for never
	long long cache;      // bytes in the package cache, below 0 when not known
	int weekly;           // the weekly clean-up: 1 on, -1 off, 0 none to have
	bool auto_install;    // installed by themselves after each check (the settings)
	char manager[16];     // pacman, apt, dnf, none
	char current[96];     // the package being installed
	char message[256];    // why it failed, or what was not done
	char restart_for[160]; // the packages that want the restart, by commas
	struct updates_item *list;
	int count_listed;
};
/* The state, read again now; NULL for another widget. */
const struct updates_view *updates_widget_state(struct widget *w);
/* The headline and the line below it, for the tooltip and the flyout. */
void updates_widget_words(const struct updates_view *v, char *title, size_t title_size,
	char *sub, size_t sub_size);

/* Called when PulseAudio reports a change, refreshes an open volume flyout. */
void flyout_volume_changed(struct panel *panel);

/* notify.c: the notification service, pop-ups and the Action Center */
void notify_init(struct panel *panel);
/*
 * livewall.c: the moving wallpaper of a theme that has one, on the screens that
 * show the theme's own wallpaper; the desktop hands it the pointer, and a click
 * it took goes no further.
 */
void livewall_update(struct panel *panel);
void livewall_output_gone(struct panel_output *output);
void livewall_fini(void);
bool livewall_pointer(struct panel_output *output, double x, double y);
bool livewall_click(struct panel_output *output, double x, double y);
/* whatsnew.c: once after an update, a notification of what the release brought */
void whatsnew_check(struct panel *panel);
void notify_fini(struct panel *panel);
void notify_theme_changed(struct panel *panel);
/* "notifications [toggle|open|close|clear]" and "dnd [toggle|on|off]" */
/* A notification of the taskbar itself (not over D-Bus). */
void notify_local(struct panel *panel, const char *app_name, const char *icon,
	const char *summary, const char *body);
/*
 * One with what a click does and buttons: labels and commands (bar_run_command)
 * NULL-terminated, the first for the click on the notification, the rest buttons.
 */
void notify_local_with_actions(struct panel *panel, const char *app_name, const char *icon,
	const char *summary, const char *body, const char *const *labels,
	const char *const *commands);
/* The same that also comes through do not disturb. */
void notify_local_urgent(struct panel *panel, const char *app_name, const char *icon,
	const char *summary, const char *body);
void notify_handle_command(struct panel *panel, int argc, char **argv);
bool notify_dnd(void);
void notify_set_dnd(struct panel *panel, bool on);
/* The bell of the notifications button, crossed out for do not disturb. */
void notify_draw_bell(cairo_t *cr, double x, double y, double size, uint32_t color,
	bool crossed);

/* thumbnails.c: window previews above taskbar buttons */
void thumbnails_list_bound(struct panel *panel);
/* Shows previews instead of a tooltip; false if the hotspot has none. */
bool thumbnails_show(struct panel *panel, struct psurface *bar, struct hotspot *hs);
void thumbnails_hide_later(struct panel *panel);
/* A media player changed: the buttons under the previews show it. */
void thumbnails_media_changed(void);
/* identify.c: "panel identify <output>=<number>...", big numbers on the screens */
void identify_screens(struct panel *panel, int argc, char **argv);
/*
 * Peek (thumbnails.c): only one window, "<con_id>", or the "desktop" shown,
 * the other windows as outlines, after delay_ms; NULL ends it at once.
 */
void panel_peek(struct panel *panel, const char *what, int delay_ms);
/* What is peeked at now ("" for nothing). */
const char *panel_peeking(void);
bool thumbnails_visible(void);
void thumbnails_fini(struct panel *panel);

/* clipboard.c: clipboard history (Win+V) */
void clipboard_init(struct panel *panel);
void clipboard_fini(struct panel *panel);
void clipboard_toggle(struct panel *panel, struct panel_output *output);
/* Puts text on the clipboard. */
void clipboard_copy_text(struct panel *panel, const char *text);
/* Types text into the focused window by way of the clipboard, which keeps what it had. */
void clipboard_paste_text(struct panel *panel, const char *text);

/* snip.c: the snipping toolbar (Win+Shift+S) */
void snip_toolbar_toggle(struct panel *panel, struct panel_output *output);

/* quicksettings.c: Wi-Fi, Bluetooth, sound, brightness and more in one flyout */
void quicksettings_toggle(struct panel *panel, struct popup_anchor anchor);
/* The sound changed: reads the state again. */
void quicksettings_changed(struct panel *panel);
/* Bluetooth or do not disturb changed: only draws again. */
void quicksettings_redraw(struct panel *panel);

/* bluetooth.c: BlueZ on the system bus */
struct bt_device {
	char *path, *name, *address, *icon;
	bool paired, connected, trusted;
	bool has_rssi;
	int rssi;
	bool busy; // connecting or pairing
};
void bt_init(struct panel *panel);

/* scheduler.c: the sched_ext scheduler for windows that fill a screen */
void scheduler_init(struct panel *panel);
void scheduler_update(struct panel *panel);
void scheduler_fini(void);
void bt_fini(void);
bool bt_available(void); // bluetoothd runs and there is an adapter
bool bt_powered(void);
bool bt_discovering(void);
list_t *bt_devices(void); // struct bt_device *, may be NULL
/* The last error or pairing code to show, NULL if none. */
const char *bt_status(void);
void bt_set_powered(bool on);
void bt_set_discovery(bool on);
void bt_connect(const char *path, bool connect);
void bt_pair(const char *path);
void bt_remove(const char *path);
/* flyouts.c */
void flyout_bluetooth_toggle(struct panel *panel, struct popup_anchor anchor);
void flyout_bluetooth_changed(struct panel *panel);

/* tooltip.c */
void tooltip_schedule(struct panel *panel, struct psurface *s, struct hotspot *hs);
void tooltip_cancel(struct panel *panel);

/* proc.c */
struct proc;
typedef void (*proc_line_fn)(void *data, const char *line);
typedef void (*proc_done_fn)(void *data, const char *output);
struct proc *proc_run(struct panel *panel, const char *command, bool listen,
	proc_line_fn on_line, proc_done_fn on_done, void *data);
void proc_cancel(struct proc *proc);
void proc_spawn(const char *command);
void proc_child_signals(void);

/* apps.c */
list_t *apps_get(void);         // struct tw_desktop_entry *, cached
void apps_launch(struct panel *panel, const struct tw_desktop_entry *entry);
/* The app popup that opens this app wherever it is started (popups.conf, everywhere yes). */
const char *apps_popup_for(const struct tw_desktop_entry *entry);
struct tw_desktop_entry *apps_find(const char *id_or_app_id);
cairo_surface_t *apps_icon_for_window(struct panel *panel, struct pwindow *win, int size);
cairo_surface_t *apps_icon(struct panel *panel, const char *name, int size);
/* osd.c: volume, brightness and media popup ("panel osd volume 45 0") */
void osd_handle_command(struct panel *panel, int argc, char **argv);

/* trayicons.c: the theme's notification area icons, or drawn glyphs */
void ti_speaker(struct panel *panel, cairo_t *cr, double x, double y, double size,
	int volume, bool muted, uint32_t color);
void ti_network(struct panel *panel, cairo_t *cr, double x, double y, double size,
	int bars, bool wireless, bool connected, uint32_t color);
void ti_bluetooth(struct panel *panel, cairo_t *cr, double x, double y, double size,
	bool powered, bool connected, uint32_t color);
void ti_battery(struct panel *panel, cairo_t *cr, double x, double y, double size,
	int percent, bool charging, uint32_t color);
void ti_brightness(struct panel *panel, cairo_t *cr, double x, double y, double size,
	uint32_t color);
void ti_disk(struct panel *panel, cairo_t *cr, double x, double y, double size,
	bool active, uint32_t color);
/* Forgets loaded icons, e.g. after a theme switch. */
void apps_icon_cache_clear(void);

/* badges.c: progress and counts apps show on their taskbar buttons */
struct app_badge {
	double progress; // 0-1, below 0 for none
	int64_t count;   // 0 for none
	bool urgent;
};
void badges_init(struct panel *panel);
/* What the app of that app id shows, filled into out; NULL for nothing. */
const struct app_badge *badges_for_app(const char *app_id, struct app_badge *out);

/* media.c: the media players there are, for the buttons under window previews */
struct media_player {
	const char *name; // org.mpris.MediaPlayer2.<name>
	int pid;
	char *desktop_entry, *identity;
	bool playing, can_play, can_pause, can_previous, can_next;
};
void media_init(struct panel *panel);
/* The player of the window, NULL for none. */
const struct media_player *media_for_window(struct panel *panel, struct pwindow *win);
/* Calls Previous, PlayPause or Next of the player, without waiting. */
void media_send(const struct media_player *player, const char *method);

/* appsound.c: windows playing sound, for the speaker on their taskbar buttons */
struct app_sound {
	bool muted;
	int volume; // percent
};
void appsound_init(struct panel *panel);
/* Whether the window (or with group, any window of its app) plays sound. */
bool appsound_for_window(struct panel *panel, struct pwindow *win, bool group,
	struct app_sound *out);
void appsound_toggle_mute(struct panel *panel, struct pwindow *win, bool group);
void appsound_change_volume(struct panel *panel, struct pwindow *win, bool group, int step);

/* jumplist.c: recent files and tasks of an app, ahead of its window menu */
struct tw_desktop_entry;
void jumplist_add(const struct tw_desktop_entry *entry, list_t *items);
/* An Exec line with %f %F %u %U filled in by the file or URI, the rest dropped. */
char *jumplist_exec_with(const char *exec, const char *path, const char *uri);

/* snaplayouts.c: the layouts offered on the maximize button (Windows 11) */
void snaplayouts_open(struct panel *panel, struct panel_output *output, int64_t con_id,
	int x, int y, int button_width);
void snaplayouts_leave(struct panel *panel, int64_t con_id);
/* emojipicker.c: the emoji picker (Win+.) */
void emojipicker_toggle(struct panel *panel, struct panel_output *output);
/* notes.c: Sticky Notes on the desktop */
void notes_init(struct panel *panel);
void notes_command(struct panel *panel, int argc, char **argv);
void notes_outputs_changed(struct panel *panel);
void notes_output_removed(struct panel_output *output);
void notes_theme_changed(void);
void notes_fini(void);
/* A button of that window was pressed: the layouts close at once. */
void snaplayouts_close(struct panel *panel, int64_t con_id);

/*
 * searchextras.c: what a search finds besides apps. Built with desktop entries
 * so every style of start menu draws them as it draws apps. "top" comes before
 * the apps (the value of a sum), "below" after them (settings pages, then
 * files, which a shell looks for in the background; on_update says when they
 * came in).
 */
struct search_extras;
struct search_extras *search_extras_new(struct panel *panel, void (*on_update)(void *data),
	void *data);
void search_extras_set_listener(struct search_extras *x, void (*on_update)(void *data),
	void *data);
void search_extras_free(struct search_extras *x);
void search_extras_set_query(struct search_extras *x, const char *query);
const list_t *search_extras_top(struct search_extras *x);
const list_t *search_extras_below(struct search_extras *x);
/* The n-th of top and below together, and the n of an entry, or -1. */
struct tw_desktop_entry *search_extras_at(struct search_extras *x, int n);
int search_extras_index(struct search_extras *x, const struct tw_desktop_entry *e);

/* shortcuts.c: the list of keyboard shortcuts, and the word after a switch of the mode */
void shortcuts_toggle(struct panel *panel, struct panel_output *output);
void shortcuts_mode_hint(struct panel *panel, const char *mode);

/* minicons.c: minimized windows as icons on the desktop (Windows 3) */
void minicons_update(struct panel *panel);
void minicons_output_removed(struct panel_output *output);
const char *apps_display_name(const char *app_id);
/* 0 = no match, higher is better. */
int apps_match_score(const struct tw_desktop_entry *entry, const char *query);

#endif
