/*
 * Code widgets in the settings: the C files of ~/.config/tileWin/widgets that
 * the taskbar compiles (panel/widgets/code.c, docs/custom-widgets.md). Their
 * titles for the lists of widgets ("@title" in the source), the folder made
 * with the guide and the examples the first time it is opened, and the group of
 * the Taskbar page that lists them with whether they compiled.
 */
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "tw_paths.h"

char *code_widgets_dir(void) {
	char *dir = tw_config_dir();
	char *path = g_build_filename(dir, "widgets", NULL);
	free(dir);
	return path;
}

static char *cache_path(const char *name, const char *suffix) {
	char *dir = tw_cache_dir();
	char *file = g_strconcat(name, suffix, NULL);
	char *path = g_build_filename(dir, "widgets", file, NULL);
	free(dir);
	g_free(file);
	return path;
}

static int by_name(gconstpointer a, gconstpointer b) {
	return strcmp(*(char *const *)a, *(char *const *)b);
}

GPtrArray *code_widgets_list(void) {
	GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
	char *dir = code_widgets_dir();
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *file;
	while (d && (file = g_dir_read_name(d))) {
		size_t len = strlen(file);
		bool ok = len > 2 && g_str_has_suffix(file, ".c");
		for (size_t i = 0; ok && i < len - 2; i++) {
			ok = g_ascii_isalnum(file[i]) || file[i] == '-' || file[i] == '_';
		}
		if (ok) {
			g_ptr_array_add(names, g_strndup(file, len - 2));
		}
	}
	if (d) {
		g_dir_close(d);
	}
	g_free(dir);
	g_ptr_array_sort(names, by_name);
	return names;
}

/* "@key value" in the comments of the source; NULL for none. */
static char *source_value(const char *text, const char *key) {
	size_t klen = strlen(key);
	char **lines = g_strsplit(text, "\n", -1);
	char *found = NULL;
	for (char **l = lines; *l && !found; l++) {
		const char *p = *l + strspn(*l, " \t/*");
		if (*p == '@' && strncmp(p + 1, key, klen) == 0 && (p[1 + klen] == ' ' ||
				p[1 + klen] == '\t')) {
			char *value = g_strdup(p + 1 + klen);
			char *close = strstr(value, "*/");
			if (close) {
				*close = '\0';
			}
			found = g_strdup(g_strstrip(value));
			g_free(value);
		}
	}
	g_strfreev(lines);
	return found;
}

/*
 * The title of code:<name> (or code:<name>:2) and what it is, from its
 * source: kept, as callers hold on to the description.
 */
char *code_widget_title(const char *widget, const char **description) {
	static GHashTable *descriptions;
	if (!descriptions) {
		descriptions = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	}
	const char *name = strchr(widget, ':');
	name = name ? name + 1 : widget;
	const char *second = strchr(name, ':');
	char *file_name = second ? g_strndup(name, second - name) : g_strdup(name);
	char *dir = code_widgets_dir();
	char *file = g_strconcat(file_name, ".c", NULL);
	char *path = g_build_filename(dir, file, NULL);
	char *text = NULL;
	char *title = NULL, *about = NULL;
	if (g_file_get_contents(path, &text, NULL, NULL)) {
		title = source_value(text, "title");
		about = source_value(text, "description");
	}
	char *shown = g_strdup_printf("%s%s%s%s", title ? title : file_name,
		second ? " (" : "", second ? second + 1 : "", second ? ")" : "");
	if (description) {
		char *key = g_strdup(file_name);
		g_hash_table_replace(descriptions, key, about ? about :
			g_strdup_printf("Code widget: widgets/%s", file));
		about = NULL;
		*description = g_hash_table_lookup(descriptions, file_name);
	}
	g_free(about);
	g_free(title);
	g_free(text);
	g_free(path);
	g_free(file);
	g_free(dir);
	g_free(file_name);
	return shown;
}

/* ---------- the folder ---------- */

/*
 * The folder, made the first time with what is installed beside tileWin's
 * data: the guide (README.md) and the examples, and compile_flags.txt, with
 * which editors that use clangd find tilewin-widget.h and cairo.
 */
char *code_widgets_dir_made(void) {
	char *dir = code_widgets_dir();
	if (g_file_test(dir, G_FILE_TEST_IS_DIR)) {
		return dir;
	}
	g_mkdir_with_parents(dir, 0755);
	char *from = g_build_filename(tw_data_dir(), "widgets", NULL);
	GDir *d = g_dir_open(from, 0, NULL);
	const char *file;
	while (d && (file = g_dir_read_name(d))) {
		if (strcmp(file, "tilewin-widget.h") == 0) {
			continue; // used where it is installed: it goes with the taskbar
		}
		char *src = g_build_filename(from, file, NULL);
		char *dst = g_build_filename(dir, file, NULL);
		char *text = NULL;
		gsize len = 0;
		if (g_file_get_contents(src, &text, &len, NULL)) {
			g_file_set_contents(dst, text, len, NULL);
		}
		g_free(text);
		g_free(src);
		g_free(dst);
	}
	if (d) {
		g_dir_close(d);
	}
	GString *flags = g_string_new("-std=gnu17\n");
	g_string_append_printf(flags, "-I%s\n", from);
	char *out = NULL;
	if (g_spawn_command_line_sync("pkg-config --cflags cairo", &out, NULL, NULL, NULL) && out) {
		char **words = g_strsplit_set(g_strstrip(out), " ", -1);
		for (char **w = words; *w; w++) {
			if (**w) {
				g_string_append_printf(flags, "%s\n", *w);
			}
		}
		g_strfreev(words);
	}
	g_free(out);
	char *flags_path = g_build_filename(dir, "compile_flags.txt", NULL);
	g_file_set_contents(flags_path, flags->str, -1, NULL);
	g_free(flags_path);
	g_string_free(flags, TRUE);
	g_free(from);
	return dir;
}

static void open_path(struct settings *s, const char *path) {
	const char *log = g_getenv("TILEWIN_OPENED"); // the tests: what would have opened
	if (log && *log) {
		FILE *f = fopen(log, "a");
		if (f) {
			fprintf(f, "%s\n", path);
			fclose(f);
		}
		return;
	}
	char *uri = g_filename_to_uri(path, NULL, NULL);
	GError *error = NULL;
	if (uri && !g_app_info_launch_default_for_uri(uri, NULL, &error)) {
		problem_text(s, "Could not open %s: %s", path, error->message);
		g_error_free(error);
	}
	g_free(uri);
}

/* A new widget to start from: it shows its title and counts the clicks on it. */
static const char template_text[] =
	"/*\n"
	" * %s: a code widget of tileWin. Save this file and the taskbar builds it\n"
	" * again; README.md in this folder says what a widget can do.\n"
	" *\n"
	" * @title %s\n"
	" * @description My own widget\n"
	" */\n"
	"#include <stdio.h>\n"
	"#include <stdlib.h>\n"
	"#include <tilewin-widget.h>\n"
	"\n"
	"struct state {\n"
	"\tint clicks;\n"
	"};\n"
	"\n"
	"static int width(struct tw_widget *w, void *state, int height) {\n"
	"\treturn height * 3; // three times as wide as the taskbar is high\n"
	"}\n"
	"\n"
	"static void draw(struct tw_widget *w, void *data, cairo_t *cr, double width, double height) {\n"
	"\tstruct state *s = data;\n"
	"\tchar text[64];\n"
	"\tsnprintf(text, sizeof(text), \"%%s: %%d\", \"%s\", s->clicks);\n"
	"\ttw_widget_set_source(w, cr, TW_COLOR_TEXT);\n"
	"\ttw_widget_text(w, cr, text, 0, 0, width, height, 13 * tw_widget_scale(w), TW_TEXT_CENTER);\n"
	"}\n"
	"\n"
	"static bool click(struct tw_widget *w, void *data, int button, double x, double y) {\n"
	"\tstruct state *s = data;\n"
	"\tif (button != TW_BUTTON_LEFT) {\n"
	"\t\treturn false; // the right button opens the widget's menu\n"
	"\t}\n"
	"\ts->clicks++;\n"
	"\ttw_widget_redraw(w);\n"
	"\treturn true;\n"
	"}\n"
	"\n"
	"static char *tooltip(struct tw_widget *w, void *data) {\n"
	"\tstruct state *s = data;\n"
	"\tchar *text = malloc(64);\n"
	"\tsnprintf(text, 64, \"Clicked %%d times\", s->clicks);\n"
	"\treturn text;\n"
	"}\n"
	"\n"
	"TW_WIDGET_CLASS = {\n"
	"\t.api = TW_WIDGET_API,\n"
	"\t.state_size = sizeof(struct state),\n"
	"\t.width = width,\n"
	"\t.draw = draw,\n"
	"\t.click = click,\n"
	"\t.tooltip = tooltip,\n"
	"};\n";

char *code_widget_create(struct settings *s, const char *title) {
	// the name: the title in small letters, digits and dashes
	GString *name = g_string_new(NULL);
	for (const char *c = title; c && *c; c++) {
		if (g_ascii_isalnum(*c)) {
			g_string_append_c(name, g_ascii_tolower(*c));
		} else if (name->len > 0 && name->str[name->len - 1] != '-') {
			g_string_append_c(name, '-');
		}
	}
	while (name->len > 0 && name->str[name->len - 1] == '-') {
		g_string_truncate(name, name->len - 1);
	}
	if (name->len == 0 || !g_ascii_isalpha(name->str[0])) {
		g_string_prepend(name, name->len ? "widget-" : "my-widget");
	}
	// what goes into a C string and a comment as it is
	GString *shown = g_string_new(NULL);
	for (const char *c = title && *title ? title : "My widget"; *c; c++) {
		if (*c != '"' && *c != '\\' && *c != '*' && *c != '%' && (unsigned char)*c >= ' ') {
			g_string_append_c(shown, *c);
		}
	}
	if (shown->len == 0) {
		g_string_assign(shown, "My widget");
	}
	char *dir = code_widgets_dir_made();
	char *base = g_string_free(name, FALSE);
	char *unique = g_strdup(base), *path = NULL;
	for (int n = 2;; n++) {
		char *file = g_strconcat(unique, ".c", NULL);
		path = g_build_filename(dir, file, NULL);
		g_free(file);
		if (!g_file_test(path, G_FILE_TEST_EXISTS)) {
			break;
		}
		g_free(path);
		g_free(unique);
		unique = g_strdup_printf("%s-%d", base, n);
	}
	char *text = g_strdup_printf(template_text, shown->str, shown->str, shown->str);
	GError *error = NULL;
	if (!g_file_set_contents(path, text, -1, &error)) {
		problem_text(s, "Could not write %s: %s", path, error->message);
		g_error_free(error);
		g_free(unique);
		unique = NULL;
	} else {
		open_path(s, path);
	}
	g_free(text);
	g_free(path);
	g_free(base);
	g_free(dir);
	g_string_free(shown, TRUE);
	return unique;
}

/* ---------- the group of the Taskbar page ---------- */

struct code_group {
	struct settings *s;
	GtkWidget *list; // NULL once it is gone
	guint later;
};

void code_widgets_open_folder(struct settings *s) {
	char *dir = code_widgets_dir_made();
	open_path(s, dir);
	g_free(dir);
}

static void on_open_folder(GtkButton *button, gpointer data) {
	struct code_group *g = data;
	code_widgets_open_folder(g->s);
}

static void on_open_guide(GtkButton *button, gpointer data) {
	struct code_group *g = data;
	char *dir = code_widgets_dir_made();
	char *guide = g_build_filename(dir, "README.md", NULL);
	if (!g_file_test(guide, G_FILE_TEST_EXISTS)) {
		g_free(guide);
		guide = g_build_filename(tw_data_dir(), "widgets", "README.md", NULL);
	}
	open_path(g->s, guide);
	g_free(guide);
	g_free(dir);
}

struct named {
	struct code_group *g;
	char *name;
};

static void named_free(gpointer data, GClosure *closure) {
	struct named *n = data;
	g_free(n->name);
	g_free(n);
}

static struct named *named_new(struct code_group *g, const char *name) {
	struct named *n = g_new0(struct named, 1);
	n->g = g;
	n->name = g_strdup(name);
	return n;
}

static void on_edit(GtkButton *button, gpointer data) {
	struct named *n = data;
	char *dir = code_widgets_dir();
	char *file = g_strconcat(n->name, ".c", NULL);
	char *path = g_build_filename(dir, file, NULL);
	open_path(n->g->s, path);
	g_free(path);
	g_free(file);
	g_free(dir);
}

static void on_errors(GtkButton *button, gpointer data) {
	struct named *n = data;
	char *path = cache_path(n->name, ".errors");
	char *text = NULL;
	g_file_get_contents(path, &text, NULL, NULL);
	g_free(path);
	GtkWidget *window = gtk_window_new();
	gtk_window_set_transient_for(GTK_WINDOW(window), n->g->s->window);
	gtk_window_set_modal(GTK_WINDOW(window), TRUE);
	char *title = g_strdup_printf("Why %s does not compile", n->name);
	gtk_window_set_title(GTK_WINDOW(window), title);
	g_free(title);
	gtk_window_set_default_size(GTK_WINDOW(window), 760, 420);
	GtkWidget *view = gtk_text_view_new();
	gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
	gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE);
	gtk_text_view_set_left_margin(GTK_TEXT_VIEW(view), 12);
	gtk_text_view_set_top_margin(GTK_TEXT_VIEW(view), 12);
	gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)),
		text ? text : "It compiles now.", -1);
	GtkWidget *scroll = gtk_scrolled_window_new();
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
	gtk_window_set_child(GTK_WINDOW(window), scroll);
	gtk_window_present(GTK_WINDOW(window));
	g_free(text);
}

static bool mtime(const char *path, gint64 *t) {
	GStatBuf st;
	if (g_stat(path, &st) != 0) {
		return false;
	}
	*t = (gint64)st.st_mtim.tv_sec * 1000000000 + st.st_mtim.tv_nsec;
	return true;
}

/* The first line of the compiler's that says what is wrong, without the folder. */
static char *first_error(const char *path) {
	char *text = NULL;
	if (!g_file_get_contents(path, &text, NULL, NULL)) {
		return g_strdup("");
	}
	char **lines = g_strsplit(text, "\n", -1);
	char *found = NULL;
	for (char **l = lines; *l && !found; l++) {
		if (strstr(*l, "error")) {
			const char *slash = strrchr(*l, '/');
			const char *colon = strchr(*l, ':');
			found = g_strdup(g_strstrip(slash && colon && slash < colon ? (char *)slash + 1 : *l));
		}
	}
	if (!found) {
		found = g_strdup(lines[0] ? g_strstrip(lines[0]) : "");
	}
	g_strfreev(lines);
	g_free(text);
	return found;
}

/* Where the widget is shown: "On the taskbar", "On the desktop", both or neither. */
static char *placed(struct settings *s, const char *name) {
	bool bar = false, desk = false;
	struct confdoc *d = s->taskbar;
	for (guint i = 0; d && i < d->root->children->len; i++) {
		struct cstmt *c = d->root->children->pdata[i];
		bool is_desk = strcmp(c->name, "desktop_widgets") == 0;
		bool is_layout = strcmp(c->name, "layout") == 0;
		if ((!is_desk && !is_layout) || !c->children) {
			continue;
		}
		for (guint j = 0; j < c->children->len; j++) {
			struct cstmt *e = c->children->pdata[j];
			for (int k = is_desk ? -1 : 0; k < cstmt_argc(e); k++) {
				const char *word = k < 0 ? e->name : cstmt_arg(e, k);
				size_t len = strlen(name);
				if (word && g_str_has_prefix(word, "code:") && strncmp(word + 5, name, len) == 0 &&
						(word[5 + len] == '\0' || word[5 + len] == ':')) {
					*(is_desk ? &desk : &bar) = true;
				}
			}
		}
	}
	return g_strdup(bar && desk ? "On the taskbar and the desktop" : bar ? "On the taskbar" :
		desk ? "On the desktop" : "Not placed yet: Add widget in a section above, or on the "
		"Desktop page");
}

static void code_rebuild(struct code_group *g) {
	if (!g->list) {
		return;
	}
	gtk_list_box_remove_all(GTK_LIST_BOX(g->list));
	GPtrArray *names = code_widgets_list();
	char *dir = code_widgets_dir();
	if (names->len == 0) {
		ui_empty_row(g->list, "document-new-symbolic", "No code widgets yet",
			"Open the folder: it gets a guide and two examples, a moon phase and a focus "
			"timer. Each C file there is a widget, compiled whenever it is saved.");
	}
	for (guint i = 0; i < names->len; i++) {
		const char *name = names->pdata[i];
		char *file = g_strconcat(name, ".c", NULL);
		char *src = g_build_filename(dir, file, NULL);
		char *so = cache_path(name, ".so");
		char *errors = cache_path(name, ".errors");
		char *crash = cache_path(name, ".crashed");
		gint64 ts = 0, tb = 0, te = 0, tc = 0;
		mtime(src, &ts);
		bool have_so = mtime(so, &tb);
		bool failed = mtime(errors, &te) && te >= ts;
		bool crashed = mtime(crash, &tc) && have_so && tc >= tb;
		char *state;
		if (failed) {
			char *first = first_error(errors);
			state = g_strdup_printf("Does not compile%s: %s", have_so ?
				" (the build before is shown)" : "", first);
			g_free(first);
		} else if (crashed) {
			state = g_strdup("Crashed the taskbar: not loaded until it is saved again");
		} else if (have_so && tb >= ts) {
			state = g_strdup("Compiled");
		} else {
			state = g_strdup("Being compiled by the taskbar…");
		}
		char *where = placed(g->s, name);
		char *widget = g_strconcat("code:", name, NULL);
		char *title = code_widget_title(widget, NULL);
		char *subtitle = g_strdup_printf("%s · %s · %s", file, state, where);
		GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
		if (failed) {
			GtkWidget *b = gtk_button_new_from_icon_name("dialog-error-symbolic");
			gtk_widget_set_tooltip_text(b, "What the compiler said");
			gtk_widget_add_css_class(b, "flat");
			g_signal_connect_data(b, "clicked", G_CALLBACK(on_errors), named_new(g, name),
				named_free, 0);
			gtk_box_append(GTK_BOX(controls), b);
		}
		GtkWidget *edit = gtk_button_new_from_icon_name("document-edit-symbolic");
		gtk_widget_set_tooltip_text(edit, "Edit its source");
		gtk_widget_add_css_class(edit, "flat");
		g_signal_connect_data(edit, "clicked", G_CALLBACK(on_edit), named_new(g, name),
			named_free, 0);
		gtk_box_append(GTK_BOX(controls), edit);
		GtkWidget *row = ui_row(g->list, title, subtitle, controls);
		gtk_widget_set_name(row, name);
		g_free(subtitle);
		g_free(title);
		g_free(widget);
		g_free(where);
		g_free(state);
		g_free(crash);
		g_free(errors);
		g_free(so);
		g_free(src);
		g_free(file);
	}
	g_free(dir);
	g_ptr_array_unref(names);
}

static gboolean refresh_later(gpointer data) {
	struct code_group *g = data;
	g->later = 0;
	code_rebuild(g);
	return G_SOURCE_REMOVE;
}

static void on_changed(GFileMonitor *monitor, GFile *file, GFile *other,
		GFileMonitorEvent event, gpointer data) {
	struct code_group *g = data;
	if (g->list && !g->later) {
		g->later = g_timeout_add(300, refresh_later, g);
	}
}

static void on_gone(GtkWidget *widget, gpointer data) {
	struct code_group *g = data;
	g->list = NULL;
	if (g->later) {
		g_source_remove(g->later);
		g->later = 0;
	}
	// the group is left: the monitors hold it until they are freed with the list
}

void code_widgets_refresh(GtkWidget *list) {
	struct code_group *g = list ? g_object_get_data(G_OBJECT(list), "code-group") : NULL;
	if (g) {
		code_rebuild(g);
	}
}

GtkWidget *code_widgets_group(struct settings *s, GtkWidget *content) {
	struct code_group *g = g_new0(struct code_group, 1);
	g->s = s;
	GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *heading = gtk_label_new("Code widgets");
	gtk_widget_add_css_class(heading, "tw-heading");
	gtk_widget_set_hexpand(heading, TRUE);
	gtk_label_set_xalign(GTK_LABEL(heading), 0);
	gtk_box_append(GTK_BOX(header), heading);
	GtkWidget *guide = gtk_button_new_with_label("How to write one");
	g_signal_connect(guide, "clicked", G_CALLBACK(on_open_guide), g);
	gtk_box_append(GTK_BOX(header), guide);
	GtkWidget *folder = gtk_button_new_with_label("Open folder");
	gtk_widget_set_name(folder, "open-widgets-folder");
	g_signal_connect(folder, "clicked", G_CALLBACK(on_open_folder), g);
	gtk_box_append(GTK_BOX(header), folder);
	gtk_widget_set_margin_top(header, 14);
	gtk_box_append(GTK_BOX(content), header);
	GtkWidget *hint = gtk_label_new("Widgets you write yourself in C, a file each in "
		"~/.config/tileWin/widgets. The taskbar compiles each when it starts and again whenever "
		"it is saved, and the widgets shown change at once. Put them on the taskbar with Add "
		"widget, or on the desktop on the Desktop page.");
	gtk_label_set_xalign(GTK_LABEL(hint), 0);
	gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
	gtk_widget_add_css_class(hint, "dim-label");
	gtk_box_append(GTK_BOX(content), hint);
	g->list = ui_group(content, NULL, NULL);
	g_object_set_data(G_OBJECT(g->list), "code-group", g);

	char *config = tw_config_dir();
	char *cache = tw_cache_dir();
	char *dirs[] = { code_widgets_dir(), g_build_filename(cache, "widgets", NULL),
		g_strdup(config) };
	g_mkdir_with_parents(dirs[1], 0755);
	for (size_t i = 0; i < G_N_ELEMENTS(dirs); i++) {
		GFile *f = g_file_new_for_path(dirs[i]);
		GFileMonitor *m = g_file_monitor_directory(f, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
		if (m) {
			g_signal_connect(m, "changed", G_CALLBACK(on_changed), g);
			char key[16];
			snprintf(key, sizeof(key), "monitor%zu", i);
			g_object_set_data_full(G_OBJECT(g->list), key, m, g_object_unref);
		}
		g_object_unref(f);
		g_free(dirs[i]);
	}
	free(config);
	free(cache);
	g_signal_connect(g->list, "destroy", G_CALLBACK(on_gone), g);
	code_rebuild(g);
	return g->list;
}
