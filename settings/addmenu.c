/*
 * The popover of Add widget, on the Taskbar and the Desktop page: a search
 * field over the widgets, sorted by their titles (tileWin's own and the custom
 * widgets of the widgets folder alike), and at the end Open widgets folder.
 *
 * The list is made again each time it opens, so a widget saved into the folder
 * meanwhile is in it. The field has the focus when the popover opens and starts empty; it finds
 * widgets by every word typed, in their titles, descriptions and names (the
 * file of a custom widget, pomodoro for the Focus timer); Enter adds the
 * first one shown.
 */
#include <string.h>
#include "settings.h"

#define TITLE_KEY "add-menu-title"
#define TEXT_KEY "add-menu-text"

struct add_menu {
	struct settings *s;
	GtkWidget *search, *box, *none;
	GPtrArray *entries; // GtkWidget *: the buttons of the widgets, sorted
	GPtrArray *(*build)(gpointer data);
	gpointer data;
	GDestroyNotify free_data;
};

GtkWidget *add_menu_entry(const char *title, const char *description) {
	GtkWidget *labels = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *label = gtk_label_new(title);
	gtk_label_set_xalign(GTK_LABEL(label), 0);
	gtk_box_append(GTK_BOX(labels), label);
	if (description && *description) {
		GtkWidget *desc = gtk_label_new(description);
		gtk_label_set_xalign(GTK_LABEL(desc), 0);
		gtk_label_set_wrap(GTK_LABEL(desc), TRUE);
		gtk_label_set_max_width_chars(GTK_LABEL(desc), 48);
		gtk_widget_add_css_class(desc, "dim-label");
		gtk_widget_add_css_class(desc, "tw-caption");
		gtk_box_append(GTK_BOX(labels), desc);
	}
	GtkWidget *button = gtk_button_new();
	gtk_widget_add_css_class(button, "flat");
	gtk_button_set_child(GTK_BUTTON(button), labels);
	g_object_set_data_full(G_OBJECT(button), TITLE_KEY, g_strdup(title), g_free);
	char *text = g_strdup_printf("%s %s", title, description ? description : "");
	g_object_set_data_full(G_OBJECT(button), TEXT_KEY, g_utf8_casefold(text, -1), g_free);
	g_free(text);
	return button;
}

GtkWidget *add_menu_widget_entry(const char *name) {
	const char *description;
	char *title = widget_title(name, &description);
	// one's own, from the widgets folder: said so with its file, and found by "custom"
	char *text = g_str_has_prefix(name, "code:") ? g_strdup_printf("Custom widget · %s.c%s%s",
		name + 5, description && *description ? " · " : "", description ? description : "") :
		g_strdup(description);
	GtkWidget *entry = add_menu_entry(title, text);
	// found by its name too: pomodoro for the Focus timer, storage for Disk space
	char *all = g_strdup_printf("%s %s %s", title, text ? text : "", name);
	g_object_set_data_full(G_OBJECT(entry), TEXT_KEY, g_utf8_casefold(all, -1), g_free);
	g_free(all);
	g_free(text);
	g_free(title);
	return entry;
}

static int by_title(gconstpointer a, gconstpointer b) {
	const char *x = g_object_get_data(*(GObject *const *)a, TITLE_KEY);
	const char *y = g_object_get_data(*(GObject *const *)b, TITLE_KEY);
	return g_utf8_collate(x ? x : "", y ? y : "");
}

static void menu_free(gpointer data) {
	struct add_menu *m = data;
	if (m->entries) {
		g_ptr_array_unref(m->entries);
	}
	if (m->free_data) {
		m->free_data(m->data);
	}
	g_free(m);
}

/* The entries as they are now, in place of those before. */
static void fill(struct add_menu *m) {
	for (guint i = 0; m->entries && i < m->entries->len; i++) {
		gtk_box_remove(GTK_BOX(m->box), m->entries->pdata[i]);
	}
	if (m->entries) {
		g_ptr_array_unref(m->entries);
	}
	m->entries = m->build(m->data);
	g_ptr_array_sort(m->entries, by_title);
	GtkWidget *after = NULL;
	for (guint i = 0; i < m->entries->len; i++) {
		gtk_box_insert_child_after(GTK_BOX(m->box), m->entries->pdata[i], after);
		after = m->entries->pdata[i];
	}
}

/* Every word typed is in the entry's title or description. */
static bool matches(GtkWidget *entry, char **words) {
	const char *text = g_object_get_data(G_OBJECT(entry), TEXT_KEY);
	for (char **w = words; *w; w++) {
		if (**w && !strstr(text, *w)) {
			return false;
		}
	}
	return true;
}

static void on_search(GtkSearchEntry *search, gpointer data) {
	struct add_menu *m = data;
	const char *query = gtk_editable_get_text(GTK_EDITABLE(search));
	char *folded = g_utf8_casefold(query, -1);
	char **words = g_strsplit_set(folded, " \t", -1);
	int shown = 0;
	for (guint i = 0; i < m->entries->len; i++) {
		bool show = matches(m->entries->pdata[i], words);
		gtk_widget_set_visible(m->entries->pdata[i], show);
		shown += show;
	}
	gtk_widget_set_visible(m->none, shown == 0);
	g_strfreev(words);
	g_free(folded);
}

/* Enter: the first widget shown. */
static void on_activate(GtkSearchEntry *search, gpointer data) {
	struct add_menu *m = data;
	for (guint i = 0; i < m->entries->len; i++) {
		if (gtk_widget_get_visible(m->entries->pdata[i])) {
			g_signal_emit_by_name(m->entries->pdata[i], "clicked");
			return;
		}
	}
}

static void on_show(GtkWidget *popover, gpointer data) {
	struct add_menu *m = data;
	fill(m);
	gtk_editable_set_text(GTK_EDITABLE(m->search), "");
	on_search(GTK_SEARCH_ENTRY(m->search), m);
	gtk_widget_grab_focus(m->search);
}

static void on_open_folder(GtkButton *button, gpointer data) {
	struct add_menu *m = data;
	GtkWidget *popover = gtk_widget_get_ancestor(GTK_WIDGET(button), GTK_TYPE_POPOVER);
	if (popover) {
		gtk_popover_popdown(GTK_POPOVER(popover));
	}
	code_widgets_open_folder(m->s);
}

GtkWidget *add_menu_new(struct settings *s, GPtrArray *(*build)(gpointer data), gpointer data,
		GDestroyNotify free_data) {
	struct add_menu *m = g_new0(struct add_menu, 1);
	m->s = s;
	m->build = build;
	m->data = data;
	m->free_data = free_data;
	m->entries = g_ptr_array_new(); // made when it opens

	m->search = gtk_search_entry_new();
	gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(m->search), "Search widgets");
	gtk_widget_set_margin_bottom(m->search, 6);
	g_signal_connect(m->search, "search-changed", G_CALLBACK(on_search), m);
	g_signal_connect(m->search, "activate", G_CALLBACK(on_activate), m);

	m->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	m->none = gtk_label_new("No widget has that name");
	gtk_widget_add_css_class(m->none, "dim-label");
	gtk_widget_set_margin_top(m->none, 8);
	gtk_widget_set_margin_bottom(m->none, 8);
	gtk_widget_set_visible(m->none, FALSE);
	gtk_box_append(GTK_BOX(m->box), m->none);

	GtkWidget *scroll = gtk_scrolled_window_new();
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
		GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 420);
	gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), m->box);

	GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_widget_set_size_request(outer, 340, -1);
	gtk_box_append(GTK_BOX(outer), m->search);
	gtk_box_append(GTK_BOX(outer), scroll);
	gtk_box_append(GTK_BOX(outer), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
	GtkWidget *folder = add_menu_entry("Open widgets folder",
		"Your own widgets, written in C, in ~/.config/tileWin/widgets; with the guide "
		"and two examples to start from");
	g_signal_connect(folder, "clicked", G_CALLBACK(on_open_folder), m);
	gtk_box_append(GTK_BOX(outer), folder);

	GtkWidget *popover = gtk_popover_new();
	gtk_popover_set_child(GTK_POPOVER(popover), outer);
	g_object_set_data_full(G_OBJECT(popover), "add-menu", m, menu_free);
	g_signal_connect(popover, "show", G_CALLBACK(on_show), m);
	GtkWidget *menu = gtk_menu_button_new();
	gtk_menu_button_set_label(GTK_MENU_BUTTON(menu), "Add widget…");
	gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu), popover);
	return menu;
}
