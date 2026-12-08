#include <cairo.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "list.h"
#include "settings.h"
#include "tw_desktop.h"
#include "tw_paths.h"
#include "tw_theme.h"

/* ---------- search index ---------- */

static GPtrArray *search_index; // struct ui_search_entry *
static char *index_page, *index_page_title, *index_keywords, *index_group;

static void index_add(const char *title, const char *subtitle, GtkWidget *widget) {
	if (!index_page || !title || !*title) {
		return;
	}
	if (!search_index) {
		search_index = g_ptr_array_new();
	}
	struct ui_search_entry *e = g_new0(struct ui_search_entry, 1);
	e->page = g_strdup(index_page);
	e->page_title = g_strdup(index_page_title);
	e->group = g_strdup(widget ? index_group : NULL);
	e->title = g_strdup(title);
	e->subtitle = g_strdup(subtitle);
	e->keywords = g_strdup(widget ? NULL : index_keywords);
	e->widget = widget;
	if (widget) {
		// rows that are rebuilt later disappear from the results
		g_object_add_weak_pointer(G_OBJECT(widget), (gpointer *)&e->widget);
	}
	g_ptr_array_add(search_index, e);
}

void ui_index_entry(const char *page, const char *place, const char *title,
		const char *subtitle, const char *keywords) {
	if (!search_index) {
		search_index = g_ptr_array_new();
	}
	struct ui_search_entry *e = g_new0(struct ui_search_entry, 1);
	e->page = g_strdup(page);
	e->page_title = g_strdup(place);
	e->title = g_strdup(title);
	e->subtitle = g_strdup(subtitle);
	e->keywords = g_strdup(keywords);
	g_ptr_array_add(search_index, e);
}

void ui_index_page(const char *name, const char *title, const char *keywords) {
	g_clear_pointer(&index_page, g_free);
	g_clear_pointer(&index_page_title, g_free);
	g_clear_pointer(&index_keywords, g_free);
	g_clear_pointer(&index_group, g_free);
	if (!name) {
		return;
	}
	index_page = g_strdup(name);
	index_page_title = g_strdup(title);
	index_keywords = g_strdup(keywords);
	index_add(title, NULL, NULL);
}

static bool contains(const char *text, const char *word) {
	if (!text || !*word) {
		return false;
	}
	char *folded = g_utf8_casefold(text, -1);
	bool found = strstr(folded, word) != NULL;
	g_free(folded);
	return found;
}

static int score(const struct ui_search_entry *e, char **words) {
	int total = 0;
	for (int i = 0; words[i]; i++) {
		const char *w = words[i];
		int best = 0;
		char *title = g_utf8_casefold(e->title, -1);
		if (g_str_has_prefix(title, w)) {
			best = 100;
		} else if (strstr(title, w)) {
			best = 60;
		} else if (contains(e->group, w)) {
			best = 30;
		} else if (contains(e->subtitle, w)) {
			best = 20;
		} else if (contains(e->page_title, w) || contains(e->keywords, w)) {
			best = 10;
		}
		g_free(title);
		if (best == 0) {
			return 0; // every word has to match
		}
		total += best;
	}
	return total + (e->widget ? 0 : 5);
}

static int hit_cmp(gconstpointer a, gconstpointer b) {
	const struct ui_search_entry *x = *(struct ui_search_entry **)a;
	const struct ui_search_entry *y = *(struct ui_search_entry **)b;
	if (x->score != y->score) {
		return y->score - x->score;
	}
	return g_utf8_collate(x->title, y->title);
}

GPtrArray *ui_search(const char *query) {
	GPtrArray *hits = g_ptr_array_new();
	char *folded = g_utf8_casefold(query, -1);
	char **words = g_strsplit_set(g_strstrip(folded), " \t", -1);
	int count = 0;
	for (int i = 0; words[i]; i++) {
		if (*words[i]) {
			words[count++] = words[i];
		} else {
			g_free(words[i]);
		}
	}
	words[count] = NULL;
	for (guint i = 0; count && search_index && i < search_index->len; i++) {
		struct ui_search_entry *e = search_index->pdata[i];
		bool gone = e->group && !e->widget; // a row that no longer exists
		e->score = gone ? 0 : score(e, words);
		if (e->score > 0) {
			g_ptr_array_add(hits, e);
		}
	}
	g_ptr_array_sort(hits, hit_cmp);
	// a group and its first row often have the same name: show it once
	for (guint i = 0; i < hits->len; i++) {
		struct ui_search_entry *a = hits->pdata[i];
		for (guint j = i + 1; j < hits->len; j++) {
			struct ui_search_entry *b = hits->pdata[j];
			if (strcmp(a->page, b->page) == 0 && g_utf8_collate(a->title, b->title) == 0) {
				g_ptr_array_remove_index(hits, j--);
			}
		}
	}
	g_strfreev(words);
	g_free(folded);
	return hits;
}

GtkWidget *ui_page(const char *title, const char *description, GtkWidget **content) {
	GtkWidget *scroll = gtk_scrolled_window_new();
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
		GTK_POLICY_AUTOMATIC);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_start(box, 32);
	gtk_widget_set_margin_end(box, 32);
	gtk_widget_set_margin_top(box, 24);
	gtk_widget_set_margin_bottom(box, 32);
	GtkWidget *heading = gtk_label_new(title);
	gtk_label_set_xalign(GTK_LABEL(heading), 0);
	gtk_widget_add_css_class(heading, "tw-title");
	gtk_box_append(GTK_BOX(box), heading);
	if (description) {
		GtkWidget *label = gtk_label_new(description);
		gtk_label_set_xalign(GTK_LABEL(label), 0);
		gtk_label_set_wrap(GTK_LABEL(label), TRUE);
		gtk_widget_add_css_class(label, "dim-label");
		gtk_box_append(GTK_BOX(box), label);
	}
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), box);
	*content = box;
	return scroll;
}

GtkWidget *ui_group(GtkWidget *content, const char *title, const char *description) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_widget_set_margin_top(box, 14);
	if (title) {
		GtkWidget *label = gtk_label_new(title);
		gtk_label_set_xalign(GTK_LABEL(label), 0);
		gtk_widget_add_css_class(label, "tw-heading");
		gtk_box_append(GTK_BOX(box), label);
	}
	if (description) {
		GtkWidget *label = gtk_label_new(description);
		gtk_label_set_xalign(GTK_LABEL(label), 0);
		gtk_label_set_wrap(GTK_LABEL(label), TRUE);
		gtk_widget_add_css_class(label, "dim-label");
		gtk_box_append(GTK_BOX(box), label);
	}
	GtkWidget *list = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
	gtk_list_box_set_show_separators(GTK_LIST_BOX(list), TRUE);
	gtk_widget_add_css_class(list, "tw-group");
	gtk_box_append(GTK_BOX(box), list);
	gtk_box_append(GTK_BOX(content), box);
	if (title) {
		g_free(index_group);
		index_group = g_strdup(title);
		index_add(title, description, list);
	}
	return list;
}

GtkWidget *ui_empty_row(GtkWidget *group, const char *icon, const char *title,
		const char *detail) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_margin_top(box, 18);
	gtk_widget_set_margin_bottom(box, 18);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	GtkWidget *image = gtk_image_new_from_icon_name(icon);
	gtk_image_set_pixel_size(GTK_IMAGE(image), 32);
	gtk_widget_add_css_class(image, "dim-label");
	gtk_box_append(GTK_BOX(box), image);
	GtkWidget *label = gtk_label_new(title);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);
	gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_CENTER);
	gtk_widget_add_css_class(label, "tw-heading");
	gtk_box_append(GTK_BOX(box), label);
	if (detail) {
		GtkWidget *more = gtk_label_new(detail);
		gtk_label_set_wrap(GTK_LABEL(more), TRUE);
		gtk_label_set_justify(GTK_LABEL(more), GTK_JUSTIFY_CENTER);
		gtk_widget_add_css_class(more, "dim-label");
		gtk_box_append(GTK_BOX(box), more);
	}
	GtkWidget *row = gtk_list_box_row_new();
	gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
	gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
	gtk_list_box_append(GTK_LIST_BOX(group), row);
	return row;
}

GtkWidget *ui_row(GtkWidget *group, const char *title, const char *subtitle,
		GtkWidget *control) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 8);
	gtk_widget_set_margin_bottom(box, 8);
	GtkWidget *labels = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_widget_set_hexpand(labels, TRUE);
	gtk_widget_set_valign(labels, GTK_ALIGN_CENTER);
	if (title) {
		GtkWidget *label = gtk_label_new(title);
		gtk_label_set_xalign(GTK_LABEL(label), 0);
		gtk_label_set_wrap(GTK_LABEL(label), TRUE);
		gtk_box_append(GTK_BOX(labels), label);
	}
	if (subtitle) {
		GtkWidget *label = gtk_label_new(subtitle);
		gtk_label_set_xalign(GTK_LABEL(label), 0);
		gtk_label_set_wrap(GTK_LABEL(label), TRUE);
		gtk_widget_add_css_class(label, "dim-label");
		gtk_widget_add_css_class(label, "tw-caption");
		gtk_box_append(GTK_BOX(labels), label);
	}
	gtk_box_append(GTK_BOX(box), labels);
	if (control) {
		gtk_widget_set_valign(control, GTK_ALIGN_CENTER);
		gtk_box_append(GTK_BOX(box), control);
	}
	GtkWidget *row = gtk_list_box_row_new();
	gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
	gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
	gtk_list_box_append(GTK_LIST_BOX(group), row);
	index_add(title, subtitle, row);
	return row;
}

bool ui_drop_down_set_strings(GtkDropDown *dd, GtkStringList *strings) {
	GListModel *model = gtk_drop_down_get_model(dd);
	if (!GTK_IS_STRING_LIST(model)) {
		gtk_drop_down_set_model(dd, G_LIST_MODEL(strings));
		return true;
	}
	guint old_n = g_list_model_get_n_items(model);
	guint new_n = g_list_model_get_n_items(G_LIST_MODEL(strings));
	bool same = old_n == new_n;
	for (guint i = 0; same && i < new_n; i++) {
		same = g_strcmp0(gtk_string_list_get_string(GTK_STRING_LIST(model), i),
			gtk_string_list_get_string(strings, i)) == 0;
	}
	if (same) {
		return false;
	}
	const char **items = g_new0(const char *, new_n + 1);
	for (guint i = 0; i < new_n; i++) {
		items[i] = gtk_string_list_get_string(strings, i);
	}
	// the same model, its rows replaced: a popup that is open keeps working
	gtk_string_list_splice(GTK_STRING_LIST(model), 0, old_n, items);
	g_free(items);
	return true;
}

GtkWidget *ui_row_box(GtkWidget *row) {
	return gtk_list_box_row_get_child(GTK_LIST_BOX_ROW(row));
}

void ui_closure_free(gpointer data, GClosure *closure) {
	g_free(data);
}

GtkWidget *ui_icon_button(const char *icon, const char *tooltip, bool sensitive,
		GCallback callback, gpointer data) {
	GtkWidget *button = gtk_button_new_from_icon_name(icon);
	gtk_widget_set_tooltip_text(button, tooltip);
	gtk_widget_add_css_class(button, "flat");
	gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
	gtk_widget_set_sensitive(button, sensitive);
	g_signal_connect_data(button, "clicked", callback, data, ui_closure_free, 0);
	return button;
}

GtkWidget *ui_app_icon(const char *icon, int size) {
	GtkWidget *image;
	if (icon && icon[0] == '/') {
		image = gtk_image_new_from_file(icon);
	} else {
		image = gtk_image_new_from_icon_name(icon && *icon ? icon : "application-x-executable");
	}
	gtk_image_set_pixel_size(GTK_IMAGE(image), size);
	return image;
}

char *ui_display_value(const char *value) {
	GString *out = g_string_new(NULL);
	for (const char *p = value; p && *p; p++) {
		if (*p == '\n') {
			g_string_append(out, "\\n");
		} else if (*p == '\t') {
			g_string_append(out, "\\t");
		} else {
			g_string_append_c(out, *p);
		}
	}
	return g_string_free(out, FALSE);
}

char *ui_input_value(const char *text) {
	GString *out = g_string_new(NULL);
	for (const char *p = text; p && *p; p++) {
		if (p[0] == '\\' && p[1] == 'n') {
			g_string_append_c(out, '\n');
			p++;
		} else if (p[0] == '\\' && p[1] == 't') {
			g_string_append_c(out, '\t');
			p++;
		} else {
			g_string_append_c(out, *p);
		}
	}
	return g_string_free(out, FALSE);
}

/* ---------- applications ---------- */

static list_t *apps = NULL;

static list_t *get_apps(void) {
	if (!apps) {
		list_t *all = tw_desktop_scan();
		apps = create_list();
		for (int i = 0; i < all->length; i++) {
			struct tw_desktop_entry *e = all->items[i];
			if (e->no_display || e->hidden) {
				tw_desktop_entry_free(e);
			} else {
				list_add(apps, e);
			}
		}
		list_free(all);
	}
	return apps;
}

list_t *ui_all_apps(void) {
	return get_apps();
}

const struct tw_desktop_entry *ui_find_app(const char *id) {
	list_t *all = get_apps();
	char *with_suffix = g_strconcat(id, ".desktop", NULL);
	const struct tw_desktop_entry *found = NULL;
	for (int i = 0; i < all->length && !found; i++) {
		struct tw_desktop_entry *e = all->items[i];
		if (strcmp(e->id, id) == 0 || strcmp(e->id, with_suffix) == 0) {
			found = e;
		}
	}
	g_free(with_suffix);
	return found;
}

struct picker {
	void (*callback)(const char *id, gpointer data);
	gpointer data;
	GtkWidget *popover, *search, *list;
	bool populated;
};

static gboolean picker_filter(GtkListBoxRow *row, gpointer data) {
	struct picker *p = data;
	const char *query = gtk_editable_get_text(GTK_EDITABLE(p->search));
	if (!*query) {
		return TRUE;
	}
	const char *haystack = g_object_get_data(G_OBJECT(row), "haystack");
	char *needle = g_utf8_casefold(query, -1);
	gboolean match = haystack && strstr(haystack, needle);
	g_free(needle);
	return match;
}

static void picker_show(GtkWidget *popover, gpointer data) {
	struct picker *p = data;
	gtk_editable_set_text(GTK_EDITABLE(p->search), "");
	gtk_widget_grab_focus(p->search);
	if (p->populated) {
		return;
	}
	p->populated = true;
	list_t *all = get_apps();
	for (int i = 0; i < all->length; i++) {
		struct tw_desktop_entry *e = all->items[i];
		GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
		gtk_widget_set_margin_start(box, 6);
		gtk_widget_set_margin_end(box, 6);
		gtk_widget_set_margin_top(box, 4);
		gtk_widget_set_margin_bottom(box, 4);
		gtk_box_append(GTK_BOX(box), ui_app_icon(e->icon, 24));
		GtkWidget *label = gtk_label_new(e->name);
		gtk_label_set_xalign(GTK_LABEL(label), 0);
		gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
		gtk_box_append(GTK_BOX(box), label);
		GtkWidget *row = gtk_list_box_row_new();
		gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
		char *haystack = g_strdup_printf("%s %s", e->name, e->id);
		g_object_set_data_full(G_OBJECT(row), "haystack", g_utf8_casefold(haystack, -1), g_free);
		g_free(haystack);
		g_object_set_data_full(G_OBJECT(row), "id", g_strdup(e->id), g_free);
		gtk_list_box_append(GTK_LIST_BOX(p->list), row);
	}
}

static void picker_activated(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
	struct picker *p = data;
	char *id = g_strdup(g_object_get_data(G_OBJECT(row), "id"));
	gtk_popover_popdown(GTK_POPOVER(p->popover));
	if (id) {
		p->callback(id, p->data);
	}
	g_free(id);
}

static void picker_search_changed(GtkSearchEntry *entry, gpointer data) {
	struct picker *p = data;
	gtk_list_box_invalidate_filter(GTK_LIST_BOX(p->list));
}

GtkWidget *ui_app_picker(const char *label, void (*callback)(const char *id, gpointer data),
		gpointer data) {
	struct picker *p = g_new0(struct picker, 1);
	p->callback = callback;
	p->data = data;
	GtkWidget *button = gtk_menu_button_new();
	gtk_menu_button_set_label(GTK_MENU_BUTTON(button), label);
	p->popover = gtk_popover_new();
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	p->search = gtk_search_entry_new();
	gtk_box_append(GTK_BOX(box), p->search);
	GtkWidget *scroll = gtk_scrolled_window_new();
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
		GTK_POLICY_AUTOMATIC);
	gtk_widget_set_size_request(scroll, 340, 380);
	p->list = gtk_list_box_new();
	gtk_list_box_set_filter_func(GTK_LIST_BOX(p->list), picker_filter, p, NULL);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), p->list);
	gtk_box_append(GTK_BOX(box), scroll);
	gtk_popover_set_child(GTK_POPOVER(p->popover), box);
	gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), p->popover);
	g_signal_connect(p->popover, "show", G_CALLBACK(picker_show), p);
	g_signal_connect(p->list, "row-activated", G_CALLBACK(picker_activated), p);
	g_signal_connect(p->search, "search-changed", G_CALLBACK(picker_search_changed), p);
	g_object_set_data_full(G_OBJECT(button), "picker", p, g_free);
	return button;
}

/* ---------- picking an icon ---------- */

struct icon_dialog {
	GtkWidget *window, *entry, *preview, *search, *grid;
	char *fallback;
	void (*apply)(const char *icon, gpointer data);
	gpointer data;
};

static void icon_dialog_closed(GtkWindow *window, gpointer data) {
	struct icon_dialog *d = data;
	g_free(d->fallback);
	g_free(d);
}

static void icon_preview_update(struct icon_dialog *d) {
	GtkWidget *old = gtk_widget_get_first_child(d->preview);
	if (old) {
		gtk_box_remove(GTK_BOX(d->preview), old);
	}
	const char *text = gtk_editable_get_text(GTK_EDITABLE(d->entry));
	gtk_box_append(GTK_BOX(d->preview), ui_app_icon(text && *text ? text : d->fallback, 48));
}

static void on_icon_entry_changed(GtkEditable *entry, gpointer data) {
	icon_preview_update(data);
}

static void on_icon_file_chosen(GObject *source, GAsyncResult *result, gpointer data) {
	struct icon_dialog *d = data;
	GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, NULL);
	if (file) {
		char *path = g_file_get_path(file);
		if (path) {
			gtk_editable_set_text(GTK_EDITABLE(d->entry), path);
		}
		g_free(path);
		g_object_unref(file);
	}
}

static void on_icon_browse(GtkButton *button, gpointer data) {
	struct icon_dialog *d = data;
	GtkFileDialog *dialog = gtk_file_dialog_new();
	gtk_file_dialog_set_title(dialog, "Pick an icon");
	GtkFileFilter *filter = gtk_file_filter_new();
	gtk_file_filter_set_name(filter, "Images");
	gtk_file_filter_add_mime_type(filter, "image/*");
	GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
	g_list_store_append(filters, filter);
	gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
	g_object_unref(filters);
	g_object_unref(filter);
	gtk_file_dialog_open(dialog, GTK_WINDOW(d->window), NULL, on_icon_file_chosen, d);
	g_object_unref(dialog);
}

/*
 * The icons offered in the grid: the ones of the installed apps and a set of
 * common names, kept to those the icon theme can actually draw. Everything
 * here can be clicked, so an icon never has to be typed.
 */
static const char *const common_icons[] = {
	"folder", "folder-open", "folder-documents", "folder-download", "folder-music",
	"folder-pictures", "folder-videos", "folder-remote", "folder-new", "user-home",
	"user-desktop", "user-trash", "user-trash-full", "network-workgroup",
	"drive-harddisk", "drive-removable-media", "drive-optical", "media-floppy",
	"computer", "printer", "camera-photo", "phone", "multimedia-player",
	"system-run", "system-search", "system-file-manager", "system-software-install",
	"system-shutdown", "system-reboot", "system-log-out", "system-lock-screen",
	"system-users", "preferences-system", "preferences-desktop-theme",
	"preferences-desktop-wallpaper", "preferences-desktop-keyboard",
	"preferences-desktop-display", "preferences-system-network", "preferences-other",
	"utilities-terminal", "utilities-system-monitor", "accessories-calculator",
	"accessories-text-editor", "applications-accessories", "applications-development",
	"applications-games", "applications-graphics", "applications-internet",
	"applications-multimedia", "applications-office", "applications-science",
	"applications-system", "applications-other", "application-x-executable",
	"web-browser", "internet-mail", "help-browser", "text-x-generic", "text-html",
	"image-x-generic", "audio-x-generic", "video-x-generic", "font-x-generic",
	"package-x-generic", "x-office-document", "x-office-spreadsheet",
	"x-office-presentation", "application-pdf",
	"document-new", "document-open", "document-save", "document-print",
	"document-properties", "edit-copy", "edit-paste", "edit-delete", "edit-rename",
	"edit-find", "edit-clear", "view-refresh", "view-fullscreen", "view-sort-ascending",
	"list-add", "list-remove", "go-home", "go-next", "go-previous", "go-up", "go-down",
	"window-new", "window-close", "window-maximize", "window-minimize", "window-restore",
	"emblem-symbolic-link", "emblem-favorite", "emblem-important", "dialog-information",
	"dialog-warning", "dialog-error", "dialog-question", "help-about",
	"audio-volume-high", "audio-volume-muted", "network-wireless", "network-wired",
	"battery", "display-brightness", "weather-clear", "appointment-new",
	"mail-send", "call-start", "media-playback-start", "media-playback-pause",
	"media-skip-forward", "media-skip-backward", "media-record",
	"applets-screenshooter", "start-here",
};

static void icon_names_add(GPtrArray *names, GHashTable *seen, GtkIconTheme *theme,
		const char *name) {
	if (!name || !*name || name[0] == '/' || g_hash_table_contains(seen, name)) {
		return;
	}
	if (!gtk_icon_theme_has_icon(theme, name)) {
		return;
	}
	g_hash_table_add(seen, g_strdup(name));
	g_ptr_array_add(names, g_strdup(name));
}

/* Names of every icon that can be offered, once per process. */
static GPtrArray *icon_names(void) {
	static GPtrArray *names = NULL;
	if (names) {
		return names;
	}
	names = g_ptr_array_new_with_free_func(g_free);
	GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	GtkIconTheme *theme = gtk_icon_theme_get_for_display(gdk_display_get_default());
	for (size_t i = 0; i < G_N_ELEMENTS(common_icons); i++) {
		icon_names_add(names, seen, theme, common_icons[i]);
	}
	list_t *apps = get_apps();
	for (int i = 0; i < apps->length; i++) {
		struct tw_desktop_entry *e = apps->items[i];
		icon_names_add(names, seen, theme, e->icon);
	}
	g_hash_table_destroy(seen);
	return names;
}

static gboolean icon_tile_filter(GtkFlowBoxChild *child, gpointer data) {
	struct icon_dialog *d = data;
	const char *query = gtk_editable_get_text(GTK_EDITABLE(d->search));
	if (!*query) {
		return TRUE;
	}
	const char *name = g_object_get_data(G_OBJECT(child), "icon");
	char *needle = g_utf8_casefold(query, -1);
	char *haystack = name ? g_utf8_casefold(name, -1) : NULL;
	gboolean match = haystack && strstr(haystack, needle);
	g_free(haystack);
	g_free(needle);
	return match;
}

static void on_icon_tile_activated(GtkFlowBox *box, GtkFlowBoxChild *child, gpointer data) {
	struct icon_dialog *d = data;
	const char *name = g_object_get_data(G_OBJECT(child), "icon");
	if (name) {
		gtk_editable_set_text(GTK_EDITABLE(d->entry), name);
	}
}

static void on_icon_search_changed(GtkSearchEntry *entry, gpointer data) {
	struct icon_dialog *d = data;
	gtk_flow_box_invalidate_filter(GTK_FLOW_BOX(d->grid));
}

static GtkWidget *icon_grid(struct icon_dialog *d) {
	d->grid = gtk_flow_box_new();
	gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(d->grid), GTK_SELECTION_SINGLE);
	gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(d->grid), 12);
	gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(d->grid), TRUE);
	gtk_flow_box_set_filter_func(GTK_FLOW_BOX(d->grid), icon_tile_filter, d, NULL);
	GPtrArray *names = icon_names();
	for (guint i = 0; i < names->len; i++) {
		const char *name = names->pdata[i];
		GtkWidget *child = gtk_flow_box_child_new();
		GtkWidget *image = ui_app_icon(name, 32);
		gtk_widget_set_margin_start(image, 4);
		gtk_widget_set_margin_end(image, 4);
		gtk_widget_set_margin_top(image, 4);
		gtk_widget_set_margin_bottom(image, 4);
		gtk_flow_box_child_set_child(GTK_FLOW_BOX_CHILD(child), image);
		gtk_widget_set_tooltip_text(child, name);
		g_object_set_data_full(G_OBJECT(child), "icon", g_strdup(name), g_free);
		gtk_flow_box_append(GTK_FLOW_BOX(d->grid), child);
	}
	g_signal_connect(d->grid, "child-activated", G_CALLBACK(on_icon_tile_activated), d);
	GtkWidget *scroll = gtk_scrolled_window_new();
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
		GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), d->grid);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_widget_add_css_class(scroll, "frame");
	return scroll;
}

static void icon_dialog_apply(struct icon_dialog *d, const char *icon) {
	d->apply(icon && *icon ? icon : NULL, d->data);
	gtk_window_destroy(GTK_WINDOW(d->window));
}

static void on_icon_set(GtkButton *button, gpointer data) {
	struct icon_dialog *d = data;
	icon_dialog_apply(d, gtk_editable_get_text(GTK_EDITABLE(d->entry)));
}

static void on_icon_default(GtkButton *button, gpointer data) {
	icon_dialog_apply(data, NULL);
}

static void on_icon_cancel(GtkButton *button, gpointer data) {
	struct icon_dialog *d = data;
	gtk_window_destroy(GTK_WINDOW(d->window));
}

/* ---------- picking a program that is not in the app list ---------- */

/*
 * Not every program has a desktop entry, and the one that should open a kind of
 * file is not always among the ones offered. This asks for a command instead:
 * it can be typed, or the executable picked out of the file system.
 */
struct command_dialog {
	GtkWidget *window, *entry;
	void (*apply)(const char *command, gpointer data);
	gpointer data;
};

static void command_dialog_closed(GtkWidget *widget, gpointer data) {
	g_free(data);
}

static void on_command_file_chosen(GObject *source, GAsyncResult *result, gpointer data) {
	struct command_dialog *d = data;
	GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, NULL);
	if (!file) {
		return;
	}
	char *path = g_file_get_path(file);
	if (path) {
		gtk_editable_set_text(GTK_EDITABLE(d->entry), path);
	}
	g_free(path);
	g_object_unref(file);
}

static void on_command_browse(GtkButton *button, gpointer data) {
	struct command_dialog *d = data;
	GtkFileDialog *dialog = gtk_file_dialog_new();
	gtk_file_dialog_set_title(dialog, "Pick a program");
	GFile *bin = g_file_new_for_path("/usr/bin");
	gtk_file_dialog_set_initial_folder(dialog, bin);
	g_object_unref(bin);
	gtk_file_dialog_open(dialog, GTK_WINDOW(d->window), NULL, on_command_file_chosen, d);
	g_object_unref(dialog);
}

static void on_command_set(GtkButton *button, gpointer data) {
	struct command_dialog *d = data;
	const char *text = gtk_editable_get_text(GTK_EDITABLE(d->entry));
	char *command = g_strstrip(g_strdup(text ? text : ""));
	if (*command && d->apply) {
		d->apply(command, d->data);
	}
	g_free(command);
	gtk_window_destroy(GTK_WINDOW(d->window));
}

static void on_command_cancel(GtkButton *button, gpointer data) {
	struct command_dialog *d = data;
	gtk_window_destroy(GTK_WINDOW(d->window));
}

static void on_command_activate(GtkEntry *entry, gpointer data) {
	on_command_set(NULL, data);
}

void ui_command_dialog(GtkWindow *parent, const char *title, const char *description,
		const char *current, void (*apply)(const char *command, gpointer data),
		gpointer data) {
	struct command_dialog *d = g_new0(struct command_dialog, 1);
	d->apply = apply;
	d->data = data;

	d->window = gtk_window_new();
	gtk_window_set_transient_for(GTK_WINDOW(d->window), parent);
	gtk_window_set_modal(GTK_WINDOW(d->window), TRUE);
	gtk_window_set_destroy_with_parent(GTK_WINDOW(d->window), TRUE);
	gtk_window_set_title(GTK_WINDOW(d->window), "Program");
	// the page puts its content in a scroller, which asks for no height of its own
	gtk_window_set_default_size(GTK_WINDOW(d->window), 620, 320);
	g_signal_connect(d->window, "destroy", G_CALLBACK(command_dialog_closed), d);

	GtkWidget *content;
	GtkWidget *page = ui_page(title, description, &content);
	GtkWidget *group = ui_group(content, NULL, NULL);
	d->entry = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(d->entry), "e.g. /usr/bin/firefox or foot -e btop");
	gtk_widget_set_hexpand(d->entry, TRUE);
	gtk_widget_set_size_request(d->entry, 260, -1);
	if (current && *current) {
		gtk_editable_set_text(GTK_EDITABLE(d->entry), current);
	}
	g_signal_connect(d->entry, "activate", G_CALLBACK(on_command_activate), d);
	// the installed apps to choose from; console apps need the compositor's $term, which a
	// command run from elsewhere does not know, so they stay out
	GPtrArray *values = ui_strings(), *labels = ui_strings();
	ui_list_apps(NULL, false, values, labels);
	for (guint i = values->len; i-- > 0;) {
		if (g_str_has_prefix(values->pdata[i], "$term")) {
			g_ptr_array_remove_index(values, i);
			g_ptr_array_remove_index(labels, i);
		}
	}
	GtkWidget *row = ui_row(group, "Program", NULL, ui_presets(d->entry, values, labels));
	GtkWidget *browse = gtk_button_new_with_label("Pick a file...");
	g_signal_connect(browse, "clicked", G_CALLBACK(on_command_browse), d);
	gtk_box_append(GTK_BOX(ui_row_box(row)), browse);

	GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(buttons, GTK_ALIGN_END);
	gtk_widget_set_margin_top(buttons, 12);
	GtkWidget *cancel = gtk_button_new_with_label("Cancel");
	g_signal_connect(cancel, "clicked", G_CALLBACK(on_command_cancel), d);
	gtk_box_append(GTK_BOX(buttons), cancel);
	GtkWidget *set = gtk_button_new_with_label("Use this program");
	gtk_widget_add_css_class(set, "suggested-action");
	g_signal_connect(set, "clicked", G_CALLBACK(on_command_set), d);
	gtk_box_append(GTK_BOX(buttons), set);
	gtk_box_append(GTK_BOX(content), buttons);

	gtk_window_set_child(GTK_WINDOW(d->window), page);
	gtk_window_present(GTK_WINDOW(d->window));
	if (gtk_widget_get_visible(d->entry)) {
		gtk_widget_grab_focus(d->entry); // a command of its own can be changed straight away
	}
}

void ui_icon_dialog(GtkWindow *parent, const char *title, const char *description,
		const char *current, const char *fallback, const char *clear_label,
		void (*apply)(const char *icon, gpointer data), gpointer data) {
	struct icon_dialog *d = g_new0(struct icon_dialog, 1);
	d->fallback = g_strdup(fallback);
	d->apply = apply;
	d->data = data;

	d->window = gtk_window_new();
	gtk_window_set_transient_for(GTK_WINDOW(d->window), parent);
	gtk_window_set_modal(GTK_WINDOW(d->window), TRUE);
	gtk_window_set_destroy_with_parent(GTK_WINDOW(d->window), TRUE);
	gtk_window_set_title(GTK_WINDOW(d->window), "Icon");
	gtk_window_set_default_size(GTK_WINDOW(d->window), 620, 560);
	g_signal_connect(d->window, "destroy", G_CALLBACK(icon_dialog_closed), d);

	GtkWidget *content;
	GtkWidget *page = ui_page(title, description, &content);
	GtkWidget *group = ui_group(content, NULL, NULL);
	d->entry = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(d->entry), fallback ? fallback : "Icon name");
	gtk_widget_set_size_request(d->entry, 260, -1);
	if (current) {
		gtk_editable_set_text(GTK_EDITABLE(d->entry), current);
	}
	d->preview = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	icon_preview_update(d);
	g_signal_connect(d->entry, "changed", G_CALLBACK(on_icon_entry_changed), d);
	GtkWidget *row = ui_row(group, "Icon", NULL, d->entry);
	gtk_box_prepend(GTK_BOX(ui_row_box(row)), d->preview);
	GtkWidget *browse = gtk_button_new_with_label("Pick a file...");
	g_signal_connect(browse, "clicked", G_CALLBACK(on_icon_browse), d);
	gtk_box_append(GTK_BOX(ui_row_box(row)), browse);

	// the grid of icons to click, with a search over their names
	d->search = gtk_search_entry_new();
	gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(d->search),
		"Search the icons, e.g. folder");
	gtk_widget_set_margin_top(d->search, 8);
	g_signal_connect(d->search, "search-changed", G_CALLBACK(on_icon_search_changed), d);
	gtk_box_append(GTK_BOX(content), d->search);
	gtk_box_append(GTK_BOX(content), icon_grid(d));

	GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(buttons, GTK_ALIGN_END);
	gtk_widget_set_margin_top(buttons, 12);
	gtk_widget_set_margin_end(buttons, 12);
	gtk_widget_set_margin_bottom(buttons, 12);
	if (clear_label) {
		GtkWidget *reset = gtk_button_new_with_label(clear_label);
		g_signal_connect(reset, "clicked", G_CALLBACK(on_icon_default), d);
		gtk_box_append(GTK_BOX(buttons), reset);
	}
	GtkWidget *cancel = gtk_button_new_with_label("Cancel");
	g_signal_connect(cancel, "clicked", G_CALLBACK(on_icon_cancel), d);
	GtkWidget *set = gtk_button_new_with_label("Set icon");
	gtk_widget_add_css_class(set, "suggested-action");
	g_signal_connect(set, "clicked", G_CALLBACK(on_icon_set), d);
	gtk_box_append(GTK_BOX(buttons), cancel);
	gtk_box_append(GTK_BOX(buttons), set);

	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_widget_set_vexpand(page, TRUE);
	gtk_box_append(GTK_BOX(box), page);
	gtk_box_append(GTK_BOX(box), buttons);
	gtk_window_set_child(GTK_WINDOW(d->window), box);
	gtk_window_present(GTK_WINDOW(d->window));
}

/* ---------- ordered app lists (quick launch, pinned apps) ---------- */

enum {
	APP_UP,
	APP_DOWN,
	APP_REMOVE,
	APP_EXTRA,
};

struct app_action {
	struct app_list *list;
	guint index;
	int op;
};

static void app_list_rebuild(struct app_list *l);

static gboolean app_list_rebuild_idle(gpointer data) {
	struct app_list *l = data;
	l->rebuild_id = 0;
	app_list_rebuild(l);
	return G_SOURCE_REMOVE;
}

static void app_list_schedule(struct app_list *l) {
	if (!l->rebuild_id) {
		l->rebuild_id = g_idle_add(app_list_rebuild_idle, l);
	}
}

static void app_action(GtkButton *button, gpointer data) {
	struct app_action *a = data;
	struct app_list *l = a->list;
	guint i = a->index;
	if (i >= l->ids->len) {
		return;
	}
	if (a->op == APP_EXTRA) {
		if (l->extra) {
			l->extra(l, i, l->data);
		}
		return;
	}
	gpointer *d = l->ids->pdata;
	gpointer tmp;
	switch (a->op) {
	case APP_UP:
		if (i == 0) {
			return;
		}
		tmp = d[i];
		d[i] = d[i - 1];
		d[i - 1] = tmp;
		break;
	case APP_DOWN:
		if (i + 1 >= l->ids->len) {
			return;
		}
		tmp = d[i];
		d[i] = d[i + 1];
		d[i + 1] = tmp;
		break;
	case APP_REMOVE:
		g_ptr_array_remove_index(l->ids, i);
		break;
	}
	l->changed(l, l->data);
	app_list_schedule(l);
}

static void app_add_other(struct app_list *l) {
	l->add_other(l, l->data);
}

static void app_added(const char *id, gpointer data) {
	struct app_list *l = data;
	for (guint i = 0; i < l->ids->len; i++) {
		if (strcmp(l->ids->pdata[i], id) == 0) {
			return;
		}
	}
	g_ptr_array_add(l->ids, g_strdup(id));
	l->changed(l, l->data);
	app_list_schedule(l);
}

static void add_app_button(struct app_list *l, GtkWidget *box, const char *icon,
		const char *tooltip, bool sensitive, guint index, int op) {
	struct app_action *a = g_new0(struct app_action, 1);
	a->list = l;
	a->index = index;
	a->op = op;
	gtk_box_append(GTK_BOX(box), ui_icon_button(icon, tooltip, sensitive,
		G_CALLBACK(app_action), a));
}

static void app_list_rebuild(struct app_list *l) {
	gtk_list_box_remove_all(GTK_LIST_BOX(l->list));
	for (guint i = 0; i < l->ids->len; i++) {
		const char *id = l->ids->pdata[i];
		const struct tw_desktop_entry *e = ui_find_app(id);
		bool command = !e && l->commands && !g_str_has_suffix(id, ".desktop");
		GtkWidget *row = ui_row(l->list, e ? e->name : id,
			e ? id : command ? "Runs this command" : "Not installed, skipped", NULL);
		GtkWidget *box = ui_row_box(row);
		const char *icon = l->row_icon ? l->row_icon(l, i, l->data) : NULL;
		gtk_box_prepend(GTK_BOX(box), ui_app_icon(icon ? icon : e ? e->icon :
			command ? "utilities-terminal" : NULL, 32));
		if (l->extra) {
			add_app_button(l, box, l->extra_icon ? l->extra_icon : "document-edit-symbolic",
				l->extra_tooltip, true, i, APP_EXTRA);
		}
		add_app_button(l, box, "go-up-symbolic", "Move up", i > 0, i, APP_UP);
		add_app_button(l, box, "go-down-symbolic", "Move down", i + 1 < l->ids->len, i,
			APP_DOWN);
		add_app_button(l, box, "list-remove-symbolic", "Remove", true, i, APP_REMOVE);
	}
	GtkWidget *adders = ui_app_picker("Add app…", app_added, l);
	if (l->add_other) {
		GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
		GtkWidget *other = gtk_button_new_with_label(l->add_other_label);
		g_signal_connect_swapped(other, "clicked", G_CALLBACK(app_add_other), l);
		gtk_box_append(GTK_BOX(box), other);
		gtk_box_append(GTK_BOX(box), adders);
		adders = box;
	}
	ui_row(l->list, NULL, l->ids->len ? NULL : "No apps", adders);
}

struct app_list *ui_app_list_new(GtkWidget *content, const char *title,
		const char *description, void (*changed)(struct app_list *, gpointer), gpointer data) {
	struct app_list *l = g_new0(struct app_list, 1);
	l->list = ui_group(content, title, description);
	l->ids = g_ptr_array_new_with_free_func(g_free);
	l->changed = changed;
	l->data = data;
	return l;
}

void ui_app_list_add(struct app_list *l, const char *id) {
	app_added(id, l);
}

void ui_app_list_refresh(struct app_list *l) {
	app_list_schedule(l);
}

void ui_app_list_set(struct app_list *l, GPtrArray *ids) {
	g_ptr_array_set_size(l->ids, 0);
	for (guint i = 0; ids && i < ids->len; i++) {
		g_ptr_array_add(l->ids, g_strdup(ids->pdata[i]));
	}
	app_list_rebuild(l);
}

/* ---------- wallpapers ---------- */

static const char *const wallpaper_exts[] = { "jpg", "jpeg", "png", "webp", "svg" };

char *ui_wallpaper_dropin(const char *basename) {
	char *dir = tw_config_dir();
	if (!dir) {
		return NULL;
	}
	char *found = NULL;
	for (size_t i = 0; i < G_N_ELEMENTS(wallpaper_exts) && !found; i++) {
		char *path = g_strdup_printf("%s/wallpapers/%s.%s", dir, basename, wallpaper_exts[i]);
		if (g_file_test(path, G_FILE_TEST_EXISTS)) {
			found = path;
		} else {
			g_free(path);
		}
	}
	free(dir);
	return found;
}

void ui_wallpaper_remove_dropins(const char *basename) {
	char *dir = tw_config_dir();
	if (!dir) {
		return;
	}
	for (size_t i = 0; i < G_N_ELEMENTS(wallpaper_exts); i++) {
		char *path = g_strdup_printf("%s/wallpapers/%s.%s", dir, basename, wallpaper_exts[i]);
		g_remove(path);
		g_free(path);
	}
	free(dir);
}

static void source_color(cairo_t *cr, uint32_t c) {
	cairo_set_source_rgba(cr, (c >> 24 & 0xff) / 255.0, (c >> 16 & 0xff) / 255.0,
		(c >> 8 & 0xff) / 255.0, (c & 0xff) / 255.0);
}

/* ---------- thumbnails kept on disk ---------- */

/*
 * A wallpaper of a few thousand pixels a side takes a fifth of a second to read
 * and scale down, and the theme and wallpaper pages ask for one per theme. The
 * thumbnail that comes out is a few kilobytes, so it is written to the cache
 * directory and read again the next time the settings are opened. Its name
 * carries everything it was made from, so a picture that was replaced, or a
 * theme that now names another one, gives a name nobody has written yet instead
 * of showing the picture of before.
 */
#define THUMB_KEEP 64 // at most this many, so trying out pictures cannot pile up

static char *thumb_dir(void) {
	char *cache = tw_cache_dir();
	if (!cache) {
		return NULL;
	}
	char *dir = g_build_filename(cache, "wallpapers", NULL);
	free(cache);
	if (!tw_mkdir_p(dir)) {
		g_free(dir);
		return NULL;
	}
	return dir;
}

static char *thumb_path(const char *image, uint32_t color, int width, int height) {
	GStatBuf st;
	if (g_stat(image, &st) != 0) {
		return NULL;
	}
	char *dir = thumb_dir();
	if (!dir) {
		return NULL;
	}
	char *key = g_strdup_printf("%s|%lld|%lld|%08x|%dx%d", image, (long long)st.st_mtime,
		(long long)st.st_size, color, width, height);
	char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA256, key, -1);
	g_free(key);
	char *name = g_strconcat(sum, ".png", NULL);
	g_free(sum);
	char *path = g_build_filename(dir, name, NULL);
	g_free(name);
	g_free(dir);
	return path;
}

static int thumb_older(gconstpointer a, gconstpointer b) {
	GStatBuf sa, sb;
	time_t ta = g_stat(*(const char *const *)a, &sa) == 0 ? sa.st_mtime : 0;
	time_t tb = g_stat(*(const char *const *)b, &sb) == 0 ? sb.st_mtime : 0;
	return ta < tb ? -1 : ta > tb ? 1 : 0;
}

/* Throws the least recently written ones away once there are too many. */
static void thumb_prune(void) {
	char *dir = thumb_dir();
	GDir *d = dir ? g_dir_open(dir, 0, NULL) : NULL;
	if (!d) {
		g_free(dir);
		return;
	}
	GPtrArray *files = g_ptr_array_new_with_free_func(g_free);
	const char *name;
	while ((name = g_dir_read_name(d))) {
		g_ptr_array_add(files, g_build_filename(dir, name, NULL));
	}
	g_dir_close(d);
	if (files->len > THUMB_KEEP) {
		g_ptr_array_sort(files, thumb_older);
		for (guint i = 0; i + THUMB_KEEP < files->len; i++) {
			g_unlink(files->pdata[i]);
		}
	}
	g_ptr_array_free(files, TRUE);
	g_free(dir);
}

static GdkTexture *texture_from_surface(cairo_surface_t *surface) {
	if (!surface || cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
		return NULL;
	}
	cairo_surface_flush(surface);
	int stride = cairo_image_surface_get_stride(surface);
	int height = cairo_image_surface_get_height(surface);
	GBytes *bytes = g_bytes_new(cairo_image_surface_get_data(surface), (gsize)stride * height);
	GdkTexture *texture = gdk_memory_texture_new(cairo_image_surface_get_width(surface), height,
		GDK_MEMORY_DEFAULT, bytes, stride);
	g_bytes_unref(bytes);
	return texture;
}

/*
 * A picture that came out without transparency is written as one, and the byte
 * where the texture wants its alpha would then be read as nothing at all, so it
 * is painted onto a surface that has one. A file of the wrong size is one that
 * was written by an older tileWin or never written to the end: it is passed
 * over, and made again.
 */
static GdkTexture *thumb_read(const char *path, int width, int height) {
	cairo_surface_t *png = cairo_image_surface_create_from_png(path);
	if (cairo_surface_status(png) != CAIRO_STATUS_SUCCESS ||
			cairo_image_surface_get_width(png) != width ||
			cairo_image_surface_get_height(png) != height) {
		cairo_surface_destroy(png);
		return NULL;
	}
	cairo_surface_t *out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
	cairo_t *cr = cairo_create(out);
	cairo_set_source_surface(cr, png, 0, 0);
	cairo_paint(cr);
	cairo_destroy(cr);
	cairo_surface_destroy(png);
	GdkTexture *texture = texture_from_surface(out);
	cairo_surface_destroy(out);
	return texture;
}

static GdkTexture *render_wallpaper(const char *type, uint32_t color1, uint32_t color2,
		bool vertical, const char *image, int width, int height) {
	// only a picture read from a file is slow enough to be worth keeping
	bool from_file = image && g_ascii_strcasecmp(type, "image") == 0;
	char *kept = from_file ? thumb_path(image, color1, width, height) : NULL;
	if (kept) {
		GdkTexture *texture = thumb_read(kept, width, height);
		if (texture) {
			g_free(kept);
			return texture;
		}
	}
	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
	cairo_t *cr = cairo_create(surface);
	if (g_ascii_strcasecmp(type, "gradient") == 0) {
		cairo_pattern_t *pattern = cairo_pattern_create_linear(0, 0,
			vertical ? 0 : width, vertical ? height : 0);
		for (int i = 0; i < 2; i++) {
			uint32_t c = i ? color2 : color1;
			cairo_pattern_add_color_stop_rgba(pattern, i, (c >> 24 & 0xff) / 255.0,
				(c >> 16 & 0xff) / 255.0, (c >> 8 & 0xff) / 255.0, 1);
		}
		cairo_set_source(cr, pattern);
		cairo_paint(cr);
		cairo_pattern_destroy(pattern);
	} else if (g_ascii_strcasecmp(type, "none") == 0) {
		for (int y = 0; y < height; y += 8) {
			for (int x = 0; x < width; x += 8) {
				source_color(cr, ((x + y) / 8) % 2 ? 0x909090ff : 0xb0b0b0ff);
				cairo_rectangle(cr, x, y, 8, 8);
				cairo_fill(cr);
			}
		}
	} else {
		source_color(cr, color1 | 0xff);
		cairo_paint(cr);
		if (image && g_ascii_strcasecmp(type, "image") == 0) {
			cairo_surface_t *picture = tw_image_render_cover(image, width, height);
			if (picture) {
				cairo_set_source_surface(cr, picture, 0, 0);
				cairo_paint(cr);
				cairo_surface_destroy(picture);
			}
		}
	}
	cairo_destroy(cr);
	if (kept) {
		cairo_surface_flush(surface);
		if (cairo_surface_write_to_png(surface, kept) == CAIRO_STATUS_SUCCESS) {
			thumb_prune();
		}
		g_free(kept);
	}
	GdkTexture *texture = texture_from_surface(surface);
	cairo_surface_destroy(surface);
	return texture;
}

/* ---------- wallpaper pictures, read once the window is up ---------- */

/*
 * Reading a wallpaper and scaling it down to a thumbnail is slow enough to be
 * seen: a photograph of a few thousand pixels a side takes a fifth of a second,
 * and the theme and wallpaper pages ask for one per theme. The pages therefore
 * put up empty pictures and leave them to this queue, which fills one per turn
 * of the loop, and only after the window has been painted once.
 */
struct wallpaper_fill {
	GtkWidget *picture; // held
	char *wallpaper, *theme;
	int width, height;
};

static GQueue *wallpaper_fills;
static guint wallpaper_fill_source;
static bool wallpaper_fills_allowed;

static void wallpaper_fill_free(struct wallpaper_fill *f) {
	g_object_unref(f->picture);
	g_free(f->wallpaper);
	g_free(f->theme);
	g_free(f);
}

static gboolean wallpaper_fill_next(gpointer data) {
	struct wallpaper_fill *f = wallpaper_fills ? g_queue_pop_head(wallpaper_fills) : NULL;
	if (!f) {
		wallpaper_fill_source = 0;
		return G_SOURCE_REMOVE;
	}
	// a page that was rebuilt meanwhile left its old pictures without a window
	if (gtk_widget_get_root(f->picture)) {
		GdkTexture *texture = ui_wallpaper_texture(f->wallpaper, f->theme, f->width, f->height);
		gtk_picture_set_paintable(GTK_PICTURE(f->picture), GDK_PAINTABLE(texture));
		g_clear_object(&texture);
	}
	wallpaper_fill_free(f);
	if (!g_queue_is_empty(wallpaper_fills)) {
		return G_SOURCE_CONTINUE;
	}
	wallpaper_fill_source = 0;
	return G_SOURCE_REMOVE;
}

static void wallpaper_fills_schedule(void) {
	if (wallpaper_fills_allowed && !wallpaper_fill_source && wallpaper_fills &&
			!g_queue_is_empty(wallpaper_fills)) {
		wallpaper_fill_source = g_idle_add_full(UI_PRIORITY_WALLPAPER, wallpaper_fill_next,
			NULL, NULL);
	}
}

void ui_wallpaper_fills_start(void) {
	wallpaper_fills_allowed = true;
	wallpaper_fills_schedule();
}

void ui_wallpaper_picture_fill(GtkWidget *picture, const char *wallpaper, const char *theme,
		int width, int height) {
	if (!GTK_IS_PICTURE(picture)) {
		return;
	}
	if (!wallpaper_fills) {
		wallpaper_fills = g_queue_new();
	}
	// an older request for the same picture would only overwrite the new one
	GList *next;
	for (GList *l = wallpaper_fills->head; l; l = next) {
		next = l->next;
		struct wallpaper_fill *old = l->data;
		if (old->picture == picture) {
			g_queue_delete_link(wallpaper_fills, l);
			wallpaper_fill_free(old);
		}
	}
	struct wallpaper_fill *f = g_new0(struct wallpaper_fill, 1);
	f->picture = g_object_ref(picture);
	f->wallpaper = g_strdup(wallpaper);
	f->theme = g_strdup(theme);
	f->width = width;
	f->height = height;
	g_queue_push_tail(wallpaper_fills, f);
	wallpaper_fills_schedule();
}

GdkTexture *ui_wallpaper_texture(const char *wallpaper, const char *theme, int width,
		int height) {
	int argc = 0;
	char **argv = NULL;
	if (wallpaper && *wallpaper && g_shell_parse_argv(wallpaper, &argc, &argv, NULL) &&
			argc > 0 && g_ascii_strcasecmp(argv[0], "theme") != 0) {
		uint32_t color1 = 0x000000ff, color2;
		char *image = NULL;
		if (g_ascii_strcasecmp(argv[0], "image") == 0) {
			image = argc > 1 ? tw_expand_home(argv[1]) : NULL;
			if (argc > 3) {
				tw_parse_color(argv[3], &color1);
			}
		} else if (argc > 1) {
			tw_parse_color(argv[1], &color1);
		}
		color2 = color1;
		if (argc > 2 && g_ascii_strcasecmp(argv[0], "gradient") == 0) {
			tw_parse_color(argv[2], &color2);
		}
		bool vertical = !(argc > 3 && g_ascii_strcasecmp(argv[3], "horizontal") == 0);
		GdkTexture *texture = render_wallpaper(argv[0], color1, color2, vertical, image,
			width, height);
		free(image);
		g_strfreev(argv);
		return texture;
	}
	g_strfreev(argv);

	char *error = NULL;
	struct tw_theme *t = theme ? tw_theme_load(theme, &error) : NULL;
	free(error);
	uint32_t color1 = t ? tw_theme_color(t, "wallpaper.color", 0x3a6ea5ff) : 0x3a6ea5ff;
	char *dropin = theme ? ui_wallpaper_dropin(theme) : NULL;
	GdkTexture *texture;
	if (dropin || !t) {
		texture = render_wallpaper(dropin ? "image" : "solid", color1, color1, true, dropin,
			width, height);
	} else {
		const char *type = tw_theme_str(t, "wallpaper.type", "solid");
		uint32_t color2 = tw_theme_color(t, "wallpaper.color2", color1);
		bool vertical = g_ascii_strcasecmp(tw_theme_str(t, "wallpaper.direction", "vertical"),
			"horizontal") != 0;
		const char *image = tw_theme_str(t, "wallpaper.image", NULL);
		char *path = NULL;
		if (image) {
			path = image[0] == '/' || image[0] == '~' || !t->dir ?
				tw_expand_home(image) : tw_theme_file(t, image);
		}
		texture = render_wallpaper(type, color1, color2, vertical, path, width, height);
		free(path);
	}
	g_free(dropin);
	if (t) {
		tw_theme_free(t);
	}
	return texture;
}

/* ---------- switches and numbers at the top level of taskbar.conf ---------- */

struct ui_taskbar_key {
	struct settings *s;
	const char *key;
	GtkWidget *widget;
	bool is_switch, refreshing;
	int fallback;
	guint timer;
	const char *const *values; // a choice: values[def] is the default, written as nothing
	guint def;
};

static bool setting_is_on(const char *value) {
	return !(g_ascii_strcasecmp(value, "no") == 0 || g_ascii_strcasecmp(value, "off") == 0 ||
		g_ascii_strcasecmp(value, "false") == 0 || g_ascii_strcasecmp(value, "disable") == 0);
}

/* The default is written as nothing at all, so the file stays as short as it can. */
static void taskbar_key_write(struct ui_taskbar_key *r) {
	char number[16];
	const char *value;
	if (r->values) {
		guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(r->widget));
		value = i == r->def || i == GTK_INVALID_LIST_POSITION ? NULL : r->values[i];
	} else if (r->is_switch) {
		bool on = gtk_switch_get_active(GTK_SWITCH(r->widget));
		value = on == (r->fallback != 0) ? NULL : on ? "yes" : "no";
	} else {
		int size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(r->widget));
		snprintf(number, sizeof(number), "%d", size);
		value = size == r->fallback ? NULL : number;
	}
	confdoc_set(r->s->taskbar, r->s->taskbar->root, r->key, NULL, value);
	settings_taskbar_changed(r->s);
}

static gboolean taskbar_key_apply(gpointer data) {
	struct ui_taskbar_key *r = data;
	r->timer = 0;
	taskbar_key_write(r);
	return G_SOURCE_REMOVE;
}

static void on_taskbar_key(GObject *object, gpointer data) {
	struct ui_taskbar_key *r = data;
	if (r->refreshing) {
		return;
	}
	if (r->is_switch || r->values) {
		taskbar_key_write(r);
		return;
	}
	// spinning through the numbers must not rewrite the file on every step
	if (r->timer) {
		g_source_remove(r->timer);
	}
	r->timer = g_timeout_add(300, taskbar_key_apply, r);
}

/* "notify::..." hands the handler the property before the data. */
static void on_taskbar_key_switch(GObject *object, GParamSpec *pspec, gpointer data) {
	on_taskbar_key(object, data);
}

void ui_taskbar_key(struct settings *s, GPtrArray *keys, GtkWidget *group, const char *key,
		const char *title, const char *hint, bool is_switch, int low, int high, int fallback) {
	struct ui_taskbar_key *r = g_new0(struct ui_taskbar_key, 1);
	r->s = s;
	r->key = key;
	r->is_switch = is_switch;
	r->fallback = fallback;
	if (is_switch) {
		r->widget = gtk_switch_new();
		g_signal_connect(r->widget, "notify::active", G_CALLBACK(on_taskbar_key_switch), r);
	} else {
		r->widget = gtk_spin_button_new_with_range(low, high, 1);
		g_signal_connect(r->widget, "value-changed", G_CALLBACK(on_taskbar_key), r);
	}
	ui_row(group, title, hint, is_switch ? r->widget : ui_spin_choice(r->widget, NULL, NULL,
		NULL));
	g_ptr_array_add(keys, r);
}

void ui_taskbar_choice(struct settings *s, GPtrArray *keys, GtkWidget *group, const char *key,
		const char *title, const char *hint, const char *const *values,
		const char *const *labels) {
	ui_taskbar_choice_at(s, keys, group, key, title, hint, values, labels, 0);
}

void ui_taskbar_choice_at(struct settings *s, GPtrArray *keys, GtkWidget *group,
		const char *key, const char *title, const char *hint, const char *const *values,
		const char *const *labels, guint def) {
	struct ui_taskbar_key *r = g_new0(struct ui_taskbar_key, 1);
	r->s = s;
	r->key = key;
	r->values = values;
	r->def = def;
	r->widget = gtk_drop_down_new_from_strings(labels);
	g_signal_connect(r->widget, "notify::selected", G_CALLBACK(on_taskbar_key_switch), r);
	ui_row(group, title, hint, r->widget);
	g_ptr_array_add(keys, r);
}

void ui_taskbar_keys_refresh(GPtrArray *keys) {
	for (guint i = 0; i < keys->len; i++) {
		struct ui_taskbar_key *r = keys->pdata[i];
		const char *value = cstmt_arg(confdoc_child(r->s->taskbar->root, r->key, NULL), 0);
		r->refreshing = true;
		if (r->values) {
			guint selected = r->def;
			for (guint v = 0; value && r->values[v]; v++) {
				if (g_ascii_strcasecmp(value, r->values[v]) == 0) {
					selected = v;
				}
			}
			gtk_drop_down_set_selected(GTK_DROP_DOWN(r->widget), selected);
		} else if (r->is_switch) {
			gtk_switch_set_active(GTK_SWITCH(r->widget),
				value ? setting_is_on(value) : r->fallback != 0);
		} else {
			gtk_spin_button_set_value(GTK_SPIN_BUTTON(r->widget),
				value ? atoi(value) : r->fallback);
		}
		r->refreshing = false;
	}
}

/* ---------- a button busy with what it started ---------- */

static gboolean busy_over(gpointer data) {
	GtkWidget *button = data;
	ui_button_ready(button);
	g_object_unref(button);
	return G_SOURCE_REMOVE;
}

void ui_button_busy(GtkWidget *button, const char *text, guint seconds) {
	if (!button || g_object_get_data(G_OBJECT(button), "tw-busy-label")) {
		return;
	}
	const char *label = gtk_button_get_label(GTK_BUTTON(button));
	g_object_set_data_full(G_OBJECT(button), "tw-busy-label", g_strdup(label ? label : ""),
		g_free);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
	GtkWidget *spinner = gtk_spinner_new();
	gtk_spinner_start(GTK_SPINNER(spinner));
	gtk_box_append(GTK_BOX(box), spinner);
	gtk_box_append(GTK_BOX(box), gtk_label_new(text));
	gtk_button_set_child(GTK_BUTTON(button), box);
	gtk_widget_set_sensitive(button, FALSE);
	gtk_widget_add_css_class(button, "tw-busy");
	guint id = g_timeout_add_seconds(seconds ? seconds : 30, busy_over, g_object_ref(button));
	g_object_set_data(G_OBJECT(button), "tw-busy-timer", GUINT_TO_POINTER(id));
}

void ui_button_ready(GtkWidget *button) {
	char *label = button ? g_object_steal_data(G_OBJECT(button), "tw-busy-label") : NULL;
	if (!label) {
		return;
	}
	guint id = GPOINTER_TO_UINT(g_object_steal_data(G_OBJECT(button), "tw-busy-timer"));
	if (id) {
		// its own timer: let it go without a second unref
		GSource *source = g_main_context_find_source_by_id(NULL, id);
		if (source && !g_source_is_destroyed(source)) {
			g_source_destroy(source);
			g_object_unref(button);
		}
	}
	gtk_button_set_label(GTK_BUTTON(button), label);
	gtk_widget_set_sensitive(button, TRUE);
	gtk_widget_remove_css_class(button, "tw-busy");
	g_free(label);
}

/*
 * The grip of the handle: two columns of three dots in the text color. It is
 * drawn rather than taken from the icon theme, because list-drag-handle-symbolic
 * only comes with Adwaita and the icon themes of tileWin inherit from breeze.
 */
static void draw_grip(GtkDrawingArea *area, cairo_t *cr, int width, int height,
		gpointer data) {
	GdkRGBA color;
	gtk_widget_get_color(GTK_WIDGET(area), &color);
	gdk_cairo_set_source_rgba(cr, &color);
	double r = 1.5, gap = 5;
	double x = width / 2.0 - gap / 2, y = height / 2.0 - gap;
	for (int column = 0; column < 2; column++) {
		for (int row = 0; row < 3; row++) {
			cairo_new_sub_path(cr);
			cairo_arc(cr, x + column * gap, y + row * gap, r, 0, 2 * G_PI);
		}
	}
	cairo_fill(cr);
}

GtkWidget *ui_grip(const char *tooltip) {
	GtkWidget *handle = gtk_drawing_area_new();
	gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(handle), 16);
	gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(handle), 16);
	gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(handle), draw_grip, NULL, NULL);
	gtk_widget_set_tooltip_text(handle, tooltip);
	gtk_widget_set_cursor_from_name(handle, "grab");
	gtk_widget_set_valign(handle, GTK_ALIGN_CENTER);
	gtk_widget_add_css_class(handle, "dim-label");
	return handle;
}
