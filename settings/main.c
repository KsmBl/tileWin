#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "devices.h"
#include "settings.h"
#include "tw_widgets.h"
#include "tw_search.h"
#include "tw_paths.h"
#include "tw_theme.h"

static void on_window_up(GtkWidget *window, gpointer data);

static const char css[] =
	".tw-title { font-size: 1.8em; font-weight: 800; }\n"
	".tw-heading { font-weight: bold; }\n"
	"row.tw-warning label { color: #c42b1c; }\n"
	".tw-problem { background-color: #c42b1c; color: #ffffff; padding: 8px 12px; }\n"
	".tw-problem button { color: #ffffff; background: rgba(255,255,255,0.18); border: none; }\n"
	".tw-caption { font-size: 0.9em; }\n"
	"list.tw-group { border: 1px solid alpha(currentColor, 0.15); border-radius: 8px; }\n"
	"list.tw-group > row:first-child { border-top-left-radius: 8px; border-top-right-radius: 8px; }\n"
	"list.tw-group > row:last-child { border-bottom-left-radius: 8px; border-bottom-right-radius: 8px; }\n"
	".tw-thumb { border-radius: 6px; }\n"
	"flowboxchild.tw-card { padding: 8px; border-radius: 10px; }\n"
	"flowboxchild.tw-card:selected { background: alpha(@theme_selected_bg_color, 0.3); }\n"
	".tw-status { padding: 6px 12px; }\n"
	"image.tw-avatar { border-radius: 9999px; }\n"
	".tw-found { background-color: alpha(@theme_selected_bg_color, 0.28); }\n"
	".tw-dragged { opacity: 0.4; }\n"
	"row.tw-drop-above { box-shadow: inset 0 2px @theme_selected_bg_color; }\n"
	"row.tw-drop-below { box-shadow: inset 0 -2px @theme_selected_bg_color; }\n"
	".tw-logo { font-size: 0.8em; line-height: 0.95; color: @theme_selected_bg_color; }\n";

static struct settings settings;

void settings_status(struct settings *s, const char *fmt, ...) {
	va_list args;
	va_start(args, fmt);
	char *msg = g_strdup_vprintf(fmt, args);
	va_end(args);
	if (s->status) {
		gtk_label_set_text(s->status, msg);
	} else {
		g_printerr("%s\n", msg);
	}
	g_free(msg);
}

bool settings_page_on_view(struct settings *s, GtkWidget *widget) {
	GtkWidget *page = gtk_stack_get_visible_child(s->stack);
	return page && gtk_widget_is_ancestor(widget, page);
}

void settings_problem_clear(struct settings *s) {
	if (s->problem) {
		gtk_widget_set_visible(s->problem, FALSE);
	}
	s->problem_callback = NULL;
}

void settings_problem(struct settings *s, const char *text, const char *action,
		void (*callback)(gpointer data), gpointer data) {
	if (!s->problem) {
		g_printerr("%s\n", text);
		return;
	}
	gtk_label_set_text(GTK_LABEL(s->problem_label), text);
	gtk_widget_set_visible(s->problem_action, action != NULL);
	if (action) {
		gtk_button_set_label(GTK_BUTTON(s->problem_action), action);
	}
	s->problem_callback = callback;
	s->problem_data = data;
	gtk_widget_set_visible(s->problem, TRUE);
}

void problem_text(struct settings *s, const char *fmt, ...) {
	va_list args;
	va_start(args, fmt);
	char *text = g_strdup_vprintf(fmt, args);
	va_end(args);
	settings_problem(s, text, NULL, NULL, NULL);
	g_free(text);
}

static void on_problem_action(GtkButton *button, gpointer data) {
	struct settings *s = data;
	void (*callback)(gpointer) = s->problem_callback;
	gpointer arg = s->problem_data;
	settings_problem_clear(s);
	if (callback) {
		callback(arg);
	}
}

static void on_problem_close(GtkButton *button, gpointer data) {
	settings_problem_clear(data);
}

static GtkWidget *problem_banner(struct settings *s) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_add_css_class(box, "tw-problem");
	s->problem_label = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(s->problem_label), 0);
	gtk_label_set_wrap(GTK_LABEL(s->problem_label), TRUE);
	gtk_widget_set_hexpand(s->problem_label, TRUE);
	gtk_box_append(GTK_BOX(box), s->problem_label);
	s->problem_action = gtk_button_new_with_label("Try again");
	g_signal_connect(s->problem_action, "clicked", G_CALLBACK(on_problem_action), s);
	gtk_box_append(GTK_BOX(box), s->problem_action);
	GtkWidget *close = gtk_button_new_from_icon_name("window-close-symbolic");
	gtk_widget_set_tooltip_text(close, "Close");
	g_signal_connect(close, "clicked", G_CALLBACK(on_problem_close), s);
	gtk_box_append(GTK_BOX(box), close);
	gtk_widget_set_visible(box, FALSE);
	s->problem = box;
	return box;
}

static void restart_new_tilewin(gpointer data) {
	char *error = NULL;
	tw_ipc_command("restart relaunch-apps", &error);
	g_free(error);
}

bool settings_command(struct settings *s, const char *fmt, ...) {
	va_list args;
	va_start(args, fmt);
	char *command = g_strdup_vprintf(fmt, args);
	va_end(args);
	char *error = NULL;
	bool ok = tw_ipc_command(command, &error);
	if (!ok && tw_ipc_available() && error && strstr(error, "Unknown/invalid command")) {
		// installed, but the tileWin that runs is the one from before: a restart in
		// place keeps it, the new one starts with the next login
		char *word = g_strndup(command, strcspn(command, " "));
		char *text = g_strdup_printf("The tileWin that runs is older than these settings and "
			"does not know \"%s\" yet. The new one starts with your next login, or now with "
			"Restart (your apps open again).", word);
		settings_problem(s, text, "Restart", restart_new_tilewin, NULL);
		g_free(text);
		g_free(word);
	} else if (!ok && tw_ipc_available()) {
		char *text = g_strdup_printf("tileWin rejected \"%s\": %s", command,
			error ? error : "unknown error");
		settings_problem(s, text, NULL, NULL, NULL);
		g_free(text);
	}
	g_free(error);
	g_free(command);
	return ok;
}

char *settings_current_theme(void) {
	char *name = tw_ipc_state("theme");
	if (name && *name) {
		return name;
	}
	g_free(name);
	char *saved = tw_theme_current_name();
	name = g_strdup(saved ? saved : TW_DEFAULT_THEME);
	free(saved);
	return name;
}

char *settings_current_mode(void) {
	char *mode = tw_ipc_state("mode");
	if (mode && *mode) {
		return mode;
	}
	g_free(mode);
	char *dir = tw_state_dir();
	char *path = dir ? g_build_filename(dir, "mode", NULL) : NULL;
	free(dir);
	char *line = path ? tw_read_first_line(path) : NULL;
	g_free(path);
	mode = g_strdup(line && strcmp(line, "tile") == 0 ? "tile" : "window");
	free(line);
	return mode;
}

void settings_apply_color_scheme(bool dark) {
	GtkSettings *gtk = gtk_settings_get_default();
	if (!gtk) {
		return;
	}
#if GTK_CHECK_VERSION(4, 20, 0)
	g_object_set(gtk, "gtk-interface-color-scheme",
		dark ? GTK_INTERFACE_COLOR_SCHEME_DARK : GTK_INTERFACE_COLOR_SCHEME_LIGHT, NULL);
#endif
	g_object_set(gtk, "gtk-application-prefer-dark-theme", dark, NULL);
}

static void copy_default_if_missing(const char *filename) {
	char *dir = tw_config_dir();
	char *path = g_build_filename(dir, filename, NULL);
	free(dir);
	if (!g_file_test(path, G_FILE_TEST_EXISTS)) {
		char *source = g_build_filename(tw_data_dir(), "config", filename, NULL);
		char *contents = NULL;
		if (g_file_get_contents(source, &contents, NULL, NULL)) {
			tw_write_string(path, contents);
		}
		g_free(contents);
		g_free(source);
	}
	g_free(path);
}

static gboolean save_common(gpointer data) {
	struct settings *s = data;
	s->common_timer = 0;
	// the installed mode configs include the installed common.conf, so the
	// user's common.conf is only used together with the user's mode configs
	copy_default_if_missing("tilemode.conf");
	copy_default_if_missing("windowmode.conf");
	char *error = NULL;
	if (!confdoc_save(s->common, &error)) {
		settings_status(s, "%s", error);
		g_free(error);
		return G_SOURCE_REMOVE;
	}
	settings_status(s, "Saved %s", s->common->path);
	if (s->reload_after_save) {
		s->reload_after_save = false;
		if (settings_command(s, "reload")) {
			settings_status(s, "Saved %s and reloaded tileWin", s->common->path);
		}
	}
	return G_SOURCE_REMOVE;
}

static gboolean save_taskbar(gpointer data) {
	struct settings *s = data;
	s->taskbar_timer = 0;
	char *error = NULL;
	if (!confdoc_save(s->taskbar, &error)) {
		settings_status(s, "%s", error);
		g_free(error);
	} else {
		settings_status(s, "Saved %s", s->taskbar->path);
	}
	return G_SOURCE_REMOVE;
}

void settings_common_changed(struct settings *s, bool reload) {
	if (reload) {
		s->reload_after_save = true;
	}
	if (s->common_timer) {
		g_source_remove(s->common_timer);
	}
	s->common_timer = g_timeout_add(400, save_common, s);
}

static gboolean save_modes(gpointer data) {
	struct settings *s = data;
	s->modes_timer = 0;
	char *error = NULL;
	struct confdoc *docs[] = { s->windowmode, s->tilemode };
	for (size_t i = 0; i < G_N_ELEMENTS(docs); i++) {
		if (docs[i]->dirty && !confdoc_save(docs[i], &error)) {
			settings_status(s, "%s", error);
			g_free(error);
			return G_SOURCE_REMOVE;
		}
		docs[i]->dirty = false;
	}
	copy_default_if_missing("common.conf");
	if (settings_command(s, "reload")) {
		settings_status(s, "Saved and reloaded tileWin");
	} else {
		settings_status(s, "Saved");
	}
	return G_SOURCE_REMOVE;
}

void settings_mode_changed(struct settings *s, struct confdoc *doc) {
	doc->dirty = true;
	if (s->modes_timer) {
		g_source_remove(s->modes_timer);
	}
	s->modes_timer = g_timeout_add(900, save_modes, s);
}

void settings_taskbar_changed(struct settings *s) {
	if (s->taskbar_timer) {
		g_source_remove(s->taskbar_timer);
	}
	s->taskbar_timer = g_timeout_add(400, save_taskbar, s);
}

void settings_refresh(struct settings *s) {
	theme_page_refresh(s);
	wallpaper_page_refresh(s);
	taskbar_page_refresh(s);
	desktop_page_refresh(s);
	clipboard_page_refresh(s);
	updates_page_refresh(s);
	screensaver_page_refresh(s);
	menus_page_refresh(s);
	launcher_page_refresh(s);
	keyboard_page_refresh(s);
	mouse_page_refresh(s);
	animations_page_refresh(s);
	window_page_refresh(s);
	appwin_page_refresh(s);
	screen_page_refresh(s);
	sound_page_refresh(s);
	datetime_page_refresh(s);
	bluetooth_page_refresh(s);
	apps_page_refresh(s);
	account_page_refresh(s);
}

static void flush_saves(struct settings *s);

void settings_flush(struct settings *s) {
	flush_saves(s);
}

static void flush_saves(struct settings *s) {
	if (s->common_timer) {
		g_source_remove(s->common_timer);
		save_common(s);
	}
	if (s->taskbar_timer) {
		g_source_remove(s->taskbar_timer);
		save_taskbar(s);
	}
	if (s->modes_timer) {
		g_source_remove(s->modes_timer);
		save_modes(s);
	}
}

static bool same_path(GFile *file, const char *path) {
	if (!file) {
		return false;
	}
	char *p = g_file_get_path(file);
	bool same = g_strcmp0(p, path) == 0;
	g_free(p);
	return same;
}

static void check_external_change(struct settings *s, struct confdoc *doc, guint pending) {
	if (pending) {
		return; // our unsaved edits win
	}
	char *contents = NULL;
	if (g_file_get_contents(doc->path, &contents, NULL, NULL) &&
			strcmp(contents, doc->text->str) != 0) {
		confdoc_set_text(doc, contents);
		settings_refresh(s);
		settings_status(s, "%s changed on disk and was reloaded", doc->path);
	}
	g_free(contents);
}

static void on_config_dir_changed(GFileMonitor *monitor, GFile *file, GFile *other,
		GFileMonitorEvent event, gpointer data) {
	struct settings *s = data;
	if (event != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT &&
			event != G_FILE_MONITOR_EVENT_CREATED &&
			event != G_FILE_MONITOR_EVENT_RENAMED &&
			event != G_FILE_MONITOR_EVENT_MOVED_IN) {
		return;
	}
	if (same_path(file, s->common->path) || same_path(other, s->common->path)) {
		check_external_change(s, s->common, s->common_timer);
	}
	if (same_path(file, s->taskbar->path) || same_path(other, s->taskbar->path)) {
		check_external_change(s, s->taskbar, s->taskbar_timer);
	}
	if (same_path(file, s->windowmode->path) || same_path(other, s->windowmode->path)) {
		check_external_change(s, s->windowmode, s->modes_timer);
	}
	if (same_path(file, s->tilemode->path) || same_path(other, s->tilemode->path)) {
		check_external_change(s, s->tilemode, s->modes_timer);
	}
	// another theme or colour scheme, from here or from anywhere else: the window follows
	for (int i = 0; i < 2; i++) {
		char *base = (i ? other : file) ? g_file_get_basename(i ? other : file) : NULL;
		if (base && (strcmp(base, "current-theme") == 0 || strcmp(base, "color-scheme") == 0)) {
			settings_apply_theme();
		}
		g_free(base);
	}
}

/* ---------- search ---------- */

static gboolean unmark_found(gpointer data) {
	GtkWidget **widget = data;
	if (*widget) {
		gtk_widget_remove_css_class(*widget, "tw-found");
		g_object_remove_weak_pointer(G_OBJECT(*widget), (gpointer *)widget);
	}
	g_free(widget);
	return G_SOURCE_REMOVE;
}

static gboolean show_found(gpointer data) {
	GtkWidget **widget = data;
	if (!*widget) {
		g_free(widget);
		return G_SOURCE_REMOVE;
	}
	if (!gtk_widget_grab_focus(*widget)) {
		gtk_widget_child_focus(*widget, GTK_DIR_TAB_FORWARD);
	}
	gtk_widget_add_css_class(*widget, "tw-found");
	g_timeout_add(1600, unmark_found, widget);
	return G_SOURCE_REMOVE;
}

/* ---------- pages are built when they are needed ---------- */

struct lazy_page {
	struct settings *s;
	const char *name, *title, *keywords;
	GtkWidget *(*create)(struct settings *s);
	GtkWidget *holder;
	bool built;
};

static GPtrArray *lazy_pages;

/* The words of a page, which the search of the start menu knows too. */
static const struct tw_settings_page *page_info(const char *name) {
	for (size_t i = 0; i < tw_settings_page_count; i++) {
		if (strcmp(tw_settings_pages[i].name, name) == 0) {
			return &tw_settings_pages[i];
		}
	}
	g_error("no words for the settings page %s", name);
	return NULL;
}

static void lazy_build(struct lazy_page *lp) {
	if (lp->built) {
		return;
	}
	lp->built = true;
	ui_index_page(lp->name, lp->title, lp->keywords);
	GtkWidget *page = lp->create(lp->s);
	// the stack used to hand the page the whole area by itself; inside the
	// box that holds its place it has to ask for the room
	gtk_widget_set_hexpand(page, TRUE);
	gtk_widget_set_vexpand(page, TRUE);
	gtk_box_append(GTK_BOX(lp->holder), page);
	ui_index_page(NULL, NULL, NULL);
}

static void lazy_build_named(const char *name) {
	for (guint i = 0; lazy_pages && name && i < lazy_pages->len; i++) {
		struct lazy_page *lp = lazy_pages->pdata[i];
		if (strcmp(lp->name, name) == 0) {
			lazy_build(lp);
			return;
		}
	}
}

/* One page per turn of the loop, so the window is up and usable meanwhile. */
static gboolean lazy_build_next(gpointer data) {
	for (guint i = 0; lazy_pages && i < lazy_pages->len; i++) {
		struct lazy_page *lp = lazy_pages->pdata[i];
		if (!lp->built) {
			lazy_build(lp);
			return lazy_pages->len > i + 1 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
		}
	}
	return G_SOURCE_REMOVE;
}

/*
 * An idle of its own would run while the window is still waiting for the frame
 * it was painted in, so the work of the pages nobody has asked for yet would
 * hold up the very first picture of the window. It waits for that picture.
 */
static void after_first_paint(GdkFrameClock *clock, gpointer data) {
	if (clock) {
		g_signal_handlers_disconnect_by_func(clock, G_CALLBACK(after_first_paint), data);
	}
	ui_wallpaper_fills_start();
	g_idle_add_full(UI_PRIORITY_LAZY_PAGE, lazy_build_next, NULL, NULL);
}

static void on_window_mapped(GtkWidget *window, gpointer data) {
	GdkFrameClock *clock = gtk_widget_get_frame_clock(window);
	if (clock) {
		g_signal_connect(clock, "after-paint", G_CALLBACK(after_first_paint), NULL);
	} else {
		after_first_paint(NULL, NULL);
	}
}

/* ---------- the sidebar: pages in folders ---------- */

/*
 * The pages sit in folders, like the categories of the Windows settings: a
 * click on a folder opens or closes it, and the folder of the page shown is
 * always open, also when the search jumps to a page elsewhere.
 */
struct side_folder {
	const char *title, *icon;
	GtkWidget *row, *arrow;
	GPtrArray *pages; // GtkListBoxRow * of its pages
	bool open;
};

static GPtrArray *folders; // struct side_folder *
static GtkWidget *side_list;
static bool side_syncing;

static void folder_set_open(struct side_folder *f, bool open) {
	f->open = open;
	for (guint i = 0; i < f->pages->len; i++) {
		gtk_widget_set_visible(f->pages->pdata[i], open);
	}
	gtk_image_set_from_icon_name(GTK_IMAGE(f->arrow), open ? "pan-down-symbolic" :
		"pan-end-symbolic");
}

static void on_side_row(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
	struct settings *s = data;
	struct side_folder *f = g_object_get_data(G_OBJECT(row), "folder");
	if (f) {
		folder_set_open(f, !f->open);
		return;
	}
	const char *page = g_object_get_data(G_OBJECT(row), "page");
	if (page && !side_syncing) {
		lazy_build_named(page);
		gtk_stack_set_visible_child_name(s->stack, page);
	}
}

/* The row of the page shown is selected, and its folder open. */
static void side_sync(const char *page) {
	for (guint i = 0; folders && page && i < folders->len; i++) {
		struct side_folder *f = folders->pdata[i];
		for (guint j = 0; j < f->pages->len; j++) {
			GtkListBoxRow *row = f->pages->pdata[j];
			if (strcmp(g_object_get_data(G_OBJECT(row), "page"), page) == 0) {
				if (!f->open) {
					folder_set_open(f, true);
				}
				side_syncing = true;
				gtk_list_box_select_row(GTK_LIST_BOX(side_list), row);
				side_syncing = false;
				return;
			}
		}
	}
}

static GtkWidget *side_row_box(const char *icon, const char *title, bool folder) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	gtk_widget_set_margin_start(box, folder ? 6 : 26);
	gtk_widget_set_margin_end(box, 6);
	gtk_widget_set_margin_top(box, folder ? 6 : 3);
	gtk_widget_set_margin_bottom(box, folder ? 6 : 3);
	GtkWidget *image = gtk_image_new_from_icon_name(icon);
	gtk_box_append(GTK_BOX(box), image);
	GtkWidget *label = gtk_label_new(title);
	gtk_label_set_xalign(GTK_LABEL(label), 0);
	gtk_widget_set_hexpand(label, TRUE);
	if (folder) {
		gtk_widget_add_css_class(label, "tw-heading");
	}
	gtk_box_append(GTK_BOX(box), label);
	return box;
}

static void on_visible_page(GObject *stack, GParamSpec *pspec, gpointer data) {
	settings_problem_clear(data); // it was about the page before
	lazy_build_named(gtk_stack_get_visible_child_name(GTK_STACK(stack)));
	side_sync(gtk_stack_get_visible_child_name(GTK_STACK(stack)));
}

/*
 * The widgets of the catalog, found by their names and what they do ("radar",
 * "ports"): they lead to the page where they are added.
 */
static void index_widgets(void) {
	for (size_t i = 0; i < tw_widget_count; i++) {
		const struct tw_widget_info *w = &tw_widgets[i];
		if (w->flags & TW_WIDGET_UNLISTED) {
			continue;
		}
		bool taskbar = w->flags & TW_WIDGET_TASKBAR;
		bool desktop = w->flags & TW_WIDGET_DESKTOP;
		const char *page = taskbar ? "taskbar" : "desktop";
		const char *place = taskbar && desktop ? "Widget for the taskbar and the desktop" :
			taskbar ? "Widget for the taskbar" : "Widget for the desktop";
		ui_index_entry(page, place, w->title, w->description, w->type);
	}
}

/* Everything has to exist before the search can look through it. */
static void lazy_build_all(void) {
	static bool widgets_indexed;
	for (guint i = 0; lazy_pages && i < lazy_pages->len; i++) {
		lazy_build(lazy_pages->pdata[i]);
	}
	if (!widgets_indexed) {
		widgets_indexed = true;
		index_widgets();
	}
}

static void show_entry(struct settings *s, struct ui_search_entry *e) {
	lazy_build_named(e->page);
	gtk_stack_set_visible_child_name(s->stack, e->page);
	if (e->widget) {
		// on a page with tabs, the tab it is on comes in front first
		for (GtkWidget *w = e->widget; w; w = gtk_widget_get_parent(w)) {
			GtkWidget *parent = gtk_widget_get_parent(w);
			if (parent && GTK_IS_STACK(parent) && parent != GTK_WIDGET(s->stack)) {
				gtk_stack_set_visible_child(GTK_STACK(parent), w);
			}
		}
		GtkWidget **widget = g_new(GtkWidget *, 1);
		*widget = e->widget;
		g_object_add_weak_pointer(G_OBJECT(*widget), (gpointer *)widget);
		// after the page is shown, so it can scroll to the row
		g_timeout_add(80, show_found, widget);
	}
}

static void on_result_activated(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
	struct settings *s = data;
	struct ui_search_entry *e = g_object_get_data(G_OBJECT(row), "entry");
	if (e) {
		show_entry(s, e);
	}
}

static void on_search_activate(GtkSearchEntry *entry, gpointer data) {
	struct settings *s = data;
	GtkListBoxRow *first = gtk_list_box_get_row_at_index(GTK_LIST_BOX(s->results), 0);
	if (first) {
		on_result_activated(GTK_LIST_BOX(s->results), first, s);
	}
}

static void on_search_changed(GtkSearchEntry *entry, gpointer data) {
	struct settings *s = data;
	const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
	bool active = text && *text;
	gtk_widget_set_visible(s->sidebar, !active);
	gtk_widget_set_visible(s->results_scroll, active);
	gtk_list_box_remove_all(GTK_LIST_BOX(s->results));
	if (!active) {
		return;
	}
	lazy_build_all(); // the search looks through every page
	GPtrArray *hits = ui_search(text);
	for (guint i = 0; i < hits->len && i < 60; i++) {
		struct ui_search_entry *e = hits->pdata[i];
		GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
		gtk_widget_set_margin_top(box, 4);
		gtk_widget_set_margin_bottom(box, 4);
		GtkWidget *title = gtk_label_new(e->title);
		gtk_label_set_xalign(GTK_LABEL(title), 0);
		gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
		gtk_box_append(GTK_BOX(box), title);
		char *where = e->widget && e->group && strcmp(e->group, e->title) != 0 ?
			g_strdup_printf("%s › %s", e->page_title, e->group) : g_strdup(e->page_title);
		GtkWidget *caption = gtk_label_new(where);
		g_free(where);
		gtk_label_set_xalign(GTK_LABEL(caption), 0);
		gtk_label_set_ellipsize(GTK_LABEL(caption), PANGO_ELLIPSIZE_END);
		gtk_widget_add_css_class(caption, "dim-label");
		gtk_widget_add_css_class(caption, "tw-caption");
		gtk_box_append(GTK_BOX(box), caption);
		GtkWidget *row = gtk_list_box_row_new();
		gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
		g_object_set_data(G_OBJECT(row), "entry", e);
		gtk_list_box_append(GTK_LIST_BOX(s->results), row);
	}
	if (hits->len == 0) {
		GtkWidget *none = gtk_label_new("No settings found");
		gtk_widget_add_css_class(none, "dim-label");
		gtk_widget_set_margin_top(none, 12);
		GtkWidget *row = gtk_list_box_row_new();
		gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), none);
		gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
		gtk_list_box_append(GTK_LIST_BOX(s->results), row);
	}
	g_ptr_array_free(hits, TRUE);
}

static gboolean on_find_shortcut(GtkWidget *widget, GVariant *args, gpointer data) {
	struct settings *s = data;
	gtk_widget_grab_focus(s->search);
	return TRUE;
}

static gboolean on_close_request(GtkWindow *window, gpointer data) {
	struct settings *s = data;
	flush_saves(s);
	// the last window: the app ends with it, before the answers, timers and
	// watches of its pages come in for widgets that are being taken down
	GList *windows = gtk_application_get_windows(s->app);
	if (windows && !windows->next) {
		g_application_quit(G_APPLICATION(s->app));
	}
	return FALSE;
}

static void build_window(struct settings *s) {
	GtkWidget *window = gtk_application_window_new(s->app);
	g_signal_connect(window, "map", G_CALLBACK(on_window_up), NULL);
	s->window = GTK_WINDOW(window);
	gtk_window_set_title(s->window, "tileWin Settings");
	gtk_window_set_default_size(s->window, 1000, 740);
	gtk_window_set_icon_name(s->window, "org.tilewin.Settings");

	GtkWidget *stack = gtk_stack_new();
	s->stack = GTK_STACK(stack);
	gtk_stack_set_transition_type(s->stack, GTK_STACK_TRANSITION_TYPE_CROSSFADE);
	gtk_widget_set_hexpand(stack, TRUE);
	gtk_widget_set_vexpand(stack, TRUE);

	GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_box_append(GTK_BOX(right), problem_banner(s));
	gtk_box_append(GTK_BOX(right), stack);
	gtk_box_append(GTK_BOX(right), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
	GtkWidget *status = gtk_label_new("");
	s->status = GTK_LABEL(status);
	gtk_label_set_xalign(s->status, 0);
	gtk_label_set_ellipsize(s->status, PANGO_ELLIPSIZE_END);
	gtk_widget_add_css_class(status, "dim-label");
	gtk_widget_add_css_class(status, "tw-status");
	gtk_box_append(GTK_BOX(right), status);

	// the folders of the sidebar, in this order; each page names its folder
	static const struct {
		const char *title, *icon;
	} folder_list[] = {
		{ "Personalize", "preferences-desktop-appearance-symbolic" },
		{ "Windows", "focus-windows-symbolic" },
		{ "Taskbar & Start", "view-app-grid-symbolic" },
		{ "Devices", "computer-symbolic" },
		{ "Network & internet", "network-workgroup-symbolic" },
		{ "System", "preferences-system-symbolic" },
		// the pages few people need; the search finds them all the same
		{ "Advanced", "applications-engineering-symbolic" },
	};
	static const struct {
		const char *name;
		GtkWidget *(*create)(struct settings *s);
		int folder;
	} pages[] = {
		{ "theme", theme_page_new, 0 },
		{ "wallpaper", wallpaper_page_new, 0 },
		{ "desktop", desktop_page_new, 0 },
		{ "animations", animations_page_new, 0 },
		{ "windows", window_page_new, 1 },
		{ "appwindows", appwin_page_new, 1 },
		{ "popups", popups_page_new, 1 },
		{ "screen", screen_page_new, 3 },
		{ "screensaver", screensaver_page_new, 0 },
		{ "login", login_page_new, 0 },
		{ "sound", sound_page_new, 3 },
		{ "datetime", datetime_page_new, 5 },
		{ "bluetooth", bluetooth_page_new, 3 },
		{ "network", network_page_new, 4 },
		{ "dns", dns_page_new, 6 },
		{ "taskbar", taskbar_page_new, 2 },
		{ "startmenu", startmenu_page_new, 2 },
		{ "launcher", launcher_page_new, 2 },
		{ "quickweb", quickweb_page_new, 2 },
		{ "devices", devices_page_new, 6 },
		{ "keyboard", keyboard_page_new, 3 },
		{ "mouse", mouse_page_new, 3 },
		{ "fingerprint", fingerprint_page_new, 3 },
		{ "apps", apps_page_new, 5 },
		{ "account", account_page_new, 5 },
		{ "clipboard", clipboard_page_new, 5 },
		{ "backup", backup_page_new, 5 },
		{ "updates", updates_page_new, 5 },
		{ "kernel", kernel_page_new, 6 },
		{ "cpu", cpu_page_new, 6 },
		{ "about", about_page_new, 5 },
	};
	lazy_pages = g_ptr_array_new_with_free_func(g_free);
	for (size_t i = 0; i < G_N_ELEMENTS(pages); i++) {
		struct lazy_page *lp = g_new0(struct lazy_page, 1);
		lp->s = s;
		lp->name = pages[i].name;
		const struct tw_settings_page *info = page_info(pages[i].name);
		lp->title = info->title;
		lp->keywords = info->keywords;
		lp->create = pages[i].create;
		lp->holder = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
		gtk_widget_set_vexpand(lp->holder, TRUE);
		gtk_stack_add_titled(s->stack, lp->holder, pages[i].name, info->title);
		g_ptr_array_add(lazy_pages, lp);
	}
	// the one that is shown first, the rest once the window is really on screen
	lazy_build(lazy_pages->pdata[0]);
	g_signal_connect(s->stack, "notify::visible-child-name", G_CALLBACK(on_visible_page), s);
	g_signal_connect(window, "map", G_CALLBACK(on_window_mapped), NULL);

	side_list = gtk_list_box_new();
	gtk_widget_add_css_class(side_list, "navigation-sidebar");
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(side_list), GTK_SELECTION_SINGLE);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(side_list), TRUE);
	g_signal_connect(side_list, "row-activated", G_CALLBACK(on_side_row), s);
	folders = g_ptr_array_new();
	for (size_t i = 0; i < G_N_ELEMENTS(folder_list); i++) {
		struct side_folder *f = g_new0(struct side_folder, 1);
		f->title = folder_list[i].title;
		f->icon = folder_list[i].icon;
		f->pages = g_ptr_array_new();
		GtkWidget *box = side_row_box(f->icon, f->title, true);
		f->arrow = gtk_image_new_from_icon_name("pan-end-symbolic");
		gtk_box_append(GTK_BOX(box), f->arrow);
		f->row = gtk_list_box_row_new();
		gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(f->row), box);
		gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(f->row), FALSE);
		g_object_set_data(G_OBJECT(f->row), "folder", f);
		gtk_list_box_append(GTK_LIST_BOX(side_list), f->row);
		for (size_t j = 0; j < G_N_ELEMENTS(pages); j++) {
			if (pages[j].folder != (int)i) {
				continue;
			}
			GtkWidget *row = gtk_list_box_row_new();
			gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row),
				side_row_box(page_info(pages[j].name)->icon, page_info(pages[j].name)->title, false));
			g_object_set_data(G_OBJECT(row), "page", (gpointer)pages[j].name);
			gtk_list_box_append(GTK_LIST_BOX(side_list), row);
			g_ptr_array_add(f->pages, row);
		}
		folder_set_open(f, false);
		g_ptr_array_add(folders, f);
	}
	GtkWidget *sidebar = gtk_scrolled_window_new();
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sidebar), GTK_POLICY_NEVER,
		GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sidebar), side_list);
	gtk_widget_set_size_request(sidebar, 210, -1);
	gtk_widget_set_vexpand(sidebar, TRUE);
	s->sidebar = sidebar;
	side_sync(gtk_stack_get_visible_child_name(s->stack));

	// search across all settings: typing anywhere in the window starts it
	GtkWidget *search = gtk_search_entry_new();
	gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(search), "Find a setting");
	gtk_search_entry_set_key_capture_widget(GTK_SEARCH_ENTRY(search), window);
	gtk_widget_set_margin_start(search, 8);
	gtk_widget_set_margin_end(search, 8);
	gtk_widget_set_margin_top(search, 8);
	gtk_widget_set_margin_bottom(search, 4);
	g_signal_connect(search, "search-changed", G_CALLBACK(on_search_changed), s);
	g_signal_connect(search, "activate", G_CALLBACK(on_search_activate), s);
	s->search = search;
	s->results = gtk_list_box_new();
	gtk_widget_add_css_class(s->results, "navigation-sidebar");
	g_signal_connect(s->results, "row-activated", G_CALLBACK(on_result_activated), s);
	s->results_scroll = gtk_scrolled_window_new();
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(s->results_scroll), GTK_POLICY_NEVER,
		GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(s->results_scroll), s->results);
	gtk_widget_set_vexpand(s->results_scroll, TRUE);
	gtk_widget_set_size_request(s->results_scroll, 190, -1);
	gtk_widget_set_visible(s->results_scroll, FALSE);
	GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_widget_add_css_class(left, "tw-side");
	gtk_box_append(GTK_BOX(left), search);
	gtk_box_append(GTK_BOX(left), sidebar);
	gtk_box_append(GTK_BOX(left), s->results_scroll);
	GtkEventController *keys = gtk_shortcut_controller_new();
	gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(keys), gtk_shortcut_new(
		gtk_shortcut_trigger_parse_string("<Control>f"),
		gtk_callback_action_new(on_find_shortcut, s, NULL)));
	gtk_widget_add_controller(window, keys);

	GtkWidget *hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_box_append(GTK_BOX(hbox), left);
	gtk_box_append(GTK_BOX(hbox), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
	gtk_box_append(GTK_BOX(hbox), right);
	gtk_window_set_child(s->window, hbox);
	g_signal_connect(window, "close-request", G_CALLBACK(on_close_request), s);

	if (s->common->error) {
		settings_status(s, "common.conf has a syntax error (%s); please check it by hand",
			s->common->error);
	} else if (s->taskbar->error) {
		settings_status(s, "taskbar.conf has a syntax error (%s); please check it by hand",
			s->taskbar->error);
	} else if (!tw_ipc_available()) {
		settings_status(s, "tileWin is not running: changes are saved and apply on the next start");
	}
}

/*
 * GTK draws with Vulkan, and loading the Vulkan driver of an NVIDIA card wakes
 * the card while it sleeps, as the second card of a laptop does most of the
 * time: about two seconds before the first frame, and the card kept awake. With
 * another card there, the one that drives the screens, the settings leave
 * NVIDIA's driver out; with only NVIDIA, or Vulkan's drivers picked by hand
 * (VK_LOADER_DRIVERS_SELECT and the like), nothing changes. It is set back once
 * the window is up, so programs started from the settings load every driver.
 */
static bool spared_gpu;

static void spare_gpu(void) {
	const char *chosen[] = { "VK_LOADER_DRIVERS_SELECT", "VK_LOADER_DRIVERS_DISABLE",
		"VK_DRIVER_FILES", "VK_ICD_FILENAMES", "GSK_RENDERER" };
	for (size_t i = 0; i < G_N_ELEMENTS(chosen); i++) {
		if (g_getenv(chosen[i])) {
			return;
		}
	}
	const char *root = g_getenv("TILEWIN_SYS_DRM");
	root = root && *root ? root : "/sys/class/drm";
	bool nvidia = false, other = false;
	GDir *d = g_dir_open(root, 0, NULL);
	const char *name;
	while (d && (name = g_dir_read_name(d))) {
		// card0, card1: not their connectors (card0-eDP-1)
		if (!g_str_has_prefix(name, "card") || strchr(name, '-')) {
			continue;
		}
		char *path = g_build_filename(root, name, "device", "vendor", NULL);
		char *vendor = NULL;
		if (g_file_get_contents(path, &vendor, NULL, NULL)) {
			bool is_nvidia = g_ascii_strncasecmp(g_strstrip(vendor), "0x10de", 6) == 0;
			nvidia = nvidia || is_nvidia;
			other = other || !is_nvidia;
		}
		g_free(vendor);
		g_free(path);
	}
	if (d) {
		g_dir_close(d);
	}
	if (nvidia && other) {
		g_setenv("VK_LOADER_DRIVERS_DISABLE", "*nvidia*", TRUE);
		spared_gpu = true;
	}
}

static void on_window_up(GtkWidget *window, gpointer data) {
	if (spared_gpu) {
		g_unsetenv("VK_LOADER_DRIVERS_DISABLE");
		spared_gpu = false;
	}
}

static void on_startup(GApplication *app, gpointer data) {
	GtkCssProvider *provider = gtk_css_provider_new();
	gtk_css_provider_load_from_string(provider, css);
	gtk_style_context_add_provider_for_display(gdk_display_get_default(),
		GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(provider);
	settings_apply_color_scheme(tw_color_scheme_is_dark());
	settings_apply_theme();
}

/*
 * --widget: its dialog once the compositor has the window, so the dialog stays
 * on top of it. A parent the compositor has not mapped yet does not count as
 * one, and the bigger window, mapped after its small dialog, would cover it:
 * the window becoming active (the compositor focuses mapped windows only) says
 * it is there; after two seconds without, the dialog comes anyway.
 */
struct widget_request {
	struct settings *s;
	char *name;
	bool desktop;
	gulong handler;
	guint timeout;
	bool done;
};

static void widget_request_open(struct widget_request *r) {
	if (r->done) {
		return;
	}
	r->done = true;
	if (r->handler) {
		g_signal_handler_disconnect(r->s->window, r->handler);
	}
	if (r->timeout) {
		g_source_remove(r->timeout);
	}
	widget_dialog_open(r->s, r->name, r->desktop);
	g_free(r->name);
	g_free(r);
}

static void on_active_for_widget(GObject *window, GParamSpec *pspec, gpointer data) {
	if (gtk_window_is_active(GTK_WINDOW(window))) {
		widget_request_open(data);
	}
}

static gboolean widget_request_timeout(gpointer data) {
	struct widget_request *r = data;
	r->timeout = 0;
	widget_request_open(r);
	return G_SOURCE_REMOVE;
}

static const char *page_names(void);

/* The help of --page: every page there is. */
static const char *page_option_help(void) {
	static char *help;
	if (!help) {
		help = g_strdup_printf("Page to open: %s", page_names());
	}
	return help;
}

/* The names of every page, "theme, wallpaper, ...", from the list the search knows. */
static const char *page_names(void) {
	static char *names;
	if (!names) {
		GString *out = g_string_new(NULL);
		for (size_t i = 0; i < tw_settings_page_count; i++) {
			g_string_append_printf(out, "%s%s", i ? ", " : "", tw_settings_pages[i].name);
		}
		names = g_string_free(out, FALSE);
	}
	return names;
}

static int on_command_line(GApplication *app, GApplicationCommandLine *cmdline, gpointer data) {
	struct settings *s = data;
	if (!s->window) {
		build_window(s);
	}
	GVariantDict *options = g_application_command_line_get_options_dict(cmdline);
	const char *page = NULL;
	if (g_variant_dict_lookup(options, "page", "&s", &page)) {
		if (gtk_stack_get_child_by_name(s->stack, page)) {
			lazy_build_named(page);
			gtk_stack_set_visible_child_name(s->stack, page);
		} else {
			g_application_command_line_printerr(cmdline,
				"Unknown page '%s' (%s)\n", page, page_names());
		}
	}
	if (g_variant_dict_contains(options, "welcome")) {
		welcome_show(s); // the settings stay hidden until asked for
		return 0;
	}
	// --widget NAME [--desktop]: the settings of one widget, over the page it is on
	const char *widget = NULL;
	bool desktop = g_variant_dict_contains(options, "desktop");
	if (g_variant_dict_lookup(options, "widget", "&s", &widget) && *widget) {
		const char *on = desktop ? "desktop" : "taskbar";
		lazy_build_named(on);
		gtk_stack_set_visible_child_name(s->stack, on);
	}
	gtk_window_present(s->window);
	if (widget && *widget) {
		struct widget_request *r = g_new0(struct widget_request, 1);
		r->s = s;
		r->name = g_strdup(widget);
		r->desktop = desktop;
		if (gtk_window_is_active(s->window)) {
			widget_request_open(r);
		} else {
			r->handler = g_signal_connect(s->window, "notify::is-active",
				G_CALLBACK(on_active_for_widget), r);
			r->timeout = g_timeout_add_seconds(2, widget_request_timeout, r);
		}
	}
	return 0;
}

/* ---------- --pick-file: a file chooser for the taskbar's Run dialog ---------- */

struct pick_request {
	GMainLoop *loop;
	char *path;
};

static void on_pick_finished(GObject *source, GAsyncResult *result, gpointer data) {
	struct pick_request *r = data;
	GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, NULL);
	if (file) {
		r->path = g_file_get_path(file);
		g_object_unref(file);
	}
	g_main_loop_quit(r->loop);
}

/*
 * The panel has no toolkit of its own, so it asks us for a file and reads the
 * path from our output. Runs without the application, so it never hands over
 * to a settings window that is already open.
 */
static int pick_file(const char *title) {
	gtk_init();
	struct pick_request r = { g_main_loop_new(NULL, FALSE), NULL };
	GtkFileDialog *dialog = gtk_file_dialog_new();
	gtk_file_dialog_set_title(dialog, title && *title ? title : "Pick a file");
	gtk_file_dialog_open(dialog, NULL, NULL, on_pick_finished, &r);
	g_object_unref(dialog);
	g_main_loop_run(r.loop);
	g_main_loop_unref(r.loop);
	if (!r.path) {
		return 1;
	}
	printf("%s\n", r.path);
	g_free(r.path);
	return 0;
}

int main(int argc, char **argv) {
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--list-devices") == 0) {
			bool hidden = i + 1 < argc && strcmp(argv[i + 1], "--hidden") == 0;
			return tw_devices_print(hidden);
		}
		if (strcmp(argv[i], "--pick-file") == 0) {
			return pick_file(i + 1 < argc ? argv[i + 1] : NULL);
		}
		// what the Backup page does, without the window
		bool backup = strcmp(argv[i], "--backup") == 0;
		if ((backup || strcmp(argv[i], "--restore") == 0) && i + 1 < argc) {
			char *error = NULL, *saved_as = NULL;
			bool ok = backup ? tw_backup_save(argv[i + 1], &error) :
				tw_backup_restore(argv[i + 1], &saved_as, &error);
			if (!ok) {
				g_printerr("%s\n", error ? error : "failed");
			} else if (saved_as) {
				printf("The settings before are kept in %s\n", saved_as);
				tw_ipc_command("reload", NULL);
			}
			g_free(error);
			g_free(saved_as);
			return ok ? 0 : 1;
		}
	}
	struct settings *s = &settings;
	s->common = confdoc_open("common.conf");
	s->taskbar = confdoc_open("taskbar.conf");
	// a config from before the AI agent usage widget: the widgets it replaced go
	if (widgets_replace_old(s->taskbar)) {
		char *error = NULL;
		if (!confdoc_save(s->taskbar, &error)) {
			fprintf(stderr, "tilewin-settings: %s\n", error);
			g_free(error);
		}
	}
	s->windowmode = confdoc_open("windowmode.conf");
	s->tilemode = confdoc_open("tilemode.conf");

	spare_gpu();

	// every start is a window of its own: the others pick up what it saves
	// (on_config_dir_changed), as they do any change made on disk
	s->app = gtk_application_new("org.tilewin.Settings",
		G_APPLICATION_HANDLES_COMMAND_LINE | G_APPLICATION_NON_UNIQUE);
	g_application_add_main_option(G_APPLICATION(s->app), "page", 'p', 0, G_OPTION_ARG_STRING,
		page_option_help(), "PAGE");
	g_application_add_main_option(G_APPLICATION(s->app), "widget", 0, 0, G_OPTION_ARG_STRING,
		"Open the settings of this widget of the taskbar, e.g. agents or custom:weather", "NAME");
	g_application_add_main_option(G_APPLICATION(s->app), "desktop", 0, 0, G_OPTION_ARG_NONE,
		"With --widget: the widget on the desktop, its desktop look and place", NULL);
	g_application_add_main_option(G_APPLICATION(s->app), "welcome", 0, 0, G_OPTION_ARG_NONE,
		"Show the first-run window: a theme, a mode and the keys worth knowing", NULL);
	g_signal_connect(s->app, "startup", G_CALLBACK(on_startup), s);
	g_signal_connect(s->app, "command-line", G_CALLBACK(on_command_line), s);

	char *dir = tw_config_dir();
	if (dir) {
		tw_mkdir_p(dir);
		GFile *file = g_file_new_for_path(dir);
		s->monitor = g_file_monitor_directory(file, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
		if (s->monitor) {
			g_signal_connect(s->monitor, "changed", G_CALLBACK(on_config_dir_changed), s);
		}
		g_object_unref(file);
		free(dir);
	}

	int status = g_application_run(G_APPLICATION(s->app), argc, argv);
	flush_saves(s);
	g_clear_object(&s->monitor);
	g_object_unref(s->app);
	confdoc_free(s->common);
	confdoc_free(s->taskbar);
	confdoc_free(s->windowmode);
	confdoc_free(s->tilemode);
	return status;
}
