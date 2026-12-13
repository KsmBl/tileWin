/*
 * The Updates page: the updates the package manager has for the system,
 * installing them, and when that happens by itself; and tileWin's own, the
 * newest release or source (updates.c), which is none of the system's packages. The System
 * updates widget of the taskbar and the desktop shows the same state and is
 * only a view of it.
 *
 *  - what there is now: the state, a bar while installing, each update with
 *    its version now and the new one, Install updates, Check now, Restart;
 *  - Automatic updates: looking for them by itself (updates_check), tileWin's
 *    newest release too (tilewin-updates check), how often
 *    (updates_check_every), notifying of new ones (updates_notify), all keys of
 *    taskbar.conf that the taskbar's checks read (panel/updates_auto.c), and
 *    installing them by themselves: a switch of the system
 *    (/etc/tilewin/updates-auto, "tilewin-updates auto on|off": the password is
 *    asked once; afterwards each check that finds updates installs them);
 *  - the package cache: its size, Clean up, cleaning it every week;
 *  - the last checks, from the history.
 *
 * tilewin-updates does all the work and writes its state to
 * ~/.local/state/tileWin/updates, which the page watches.
 * TILEWIN_UPDATES_AUTO_FLAG names another file for the switch (the tests).
 */
#include <fcntl.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <sys/file.h>
#include <unistd.h>
#include <string.h>
#include <time.h>
#include "settings.h"

struct updates_page {
	struct settings *s;
	GPtrArray *keys;
	GtkWidget *icon, *title, *subtitle, *bar, *install, *check, *restart;
	GtkWidget *list;      // the updates
	GtkWidget *auto_switch, *auto_row;
	GtkWidget *cache_row, *clean, *weekly_switch, *weekly_row;
	GtkWidget *history;
	GtkWidget *tilewin_auto_row; // whether tileWin is installed by itself, and how it went
	GFileMonitor *monitor;
	guint reload_id;
	bool setting; // the switches are being set from the state, not by a click
	bool auto_working;
	char *list_text; // what the list was built from, so it is not rebuilt for nothing
	char *history_text;
};

static struct updates_page *current;

/* ---------- the state ---------- */

static char *state_path(const char *name) {
	const char *state = g_getenv("XDG_STATE_HOME");
	char *dir = state && *state ? g_build_filename(state, "tileWin", "updates", NULL) :
		g_build_filename(g_get_home_dir(), ".local", "state", "tileWin", "updates", NULL);
	char *path = name ? g_build_filename(dir, name, NULL) : g_strdup(dir);
	g_free(dir);
	return path;
}

static char *read_file(const char *name) {
	char *path = state_path(name), *text = NULL;
	g_file_get_contents(path, &text, NULL, NULL);
	g_free(path);
	return text;
}

static bool auto_on(void) {
	const char *flag = g_getenv("TILEWIN_UPDATES_AUTO_FLAG");
	return g_file_test(flag && *flag ? flag : "/etc/tilewin/updates-auto", G_FILE_TEST_EXISTS);
}

static GHashTable *read_status(void) {
	GHashTable *st = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	char *text = read_file("status");
	char **lines = g_strsplit(text ? text : "", "\n", -1);
	for (int i = 0; lines[i]; i++) {
		char *eq = strchr(lines[i], '=');
		if (eq) {
			g_hash_table_insert(st, g_strndup(lines[i], eq - lines[i]), g_strdup(eq + 1));
		}
	}
	g_strfreev(lines);
	g_free(text);
	return st;
}

static const char *get(GHashTable *st, const char *key) {
	const char *v = g_hash_table_lookup(st, key);
	return v ? v : "";
}

/* Nothing holds the lock of tilewin-updates: what the state says is at work is not. */
static bool nobody_working(void) {
	char *path = state_path("lock");
	int fd = g_open(path, O_RDONLY | O_CLOEXEC, 0);
	g_free(path);
	if (fd < 0) {
		return true;
	}
	bool free_ = flock(fd, LOCK_EX | LOCK_NB) == 0;
	if (free_) {
		flock(fd, LOCK_UN);
	}
	close(fd);
	return free_;
}

static char *ago(long long when) {
	long long d = (long long)time(NULL) - when;
	if (d < 90) {
		return g_strdup("just now");
	}
	if (d < 5400) {
		return g_strdup_printf("%lld minutes ago", (d + 30) / 60);
	}
	if (d < 36 * 3600) {
		return g_strdup_printf("%lld hours ago", (d + 1800) / 3600);
	}
	return g_strdup_printf("%lld days ago", (d + 43200) / 86400);
}

static bool same_boot(const char *boot) {
	char *now = NULL;
	bool same = false;
	if (*boot && g_file_get_contents("/proc/sys/kernel/random/boot_id", &now, NULL, NULL)) {
		g_strstrip(now);
		same = strcmp(now, boot) == 0;
	}
	g_free(now);
	return same;
}

/* ---------- running tilewin-updates ---------- */

static void reload(struct updates_page *p);

static void run_done(GObject *source, GAsyncResult *result, gpointer data) {
	g_subprocess_wait_finish(G_SUBPROCESS(source), result, NULL);
	if (current == data) {
		current->auto_working = false;
		reload(current);
	}
}

/* tilewin-updates with these words, in the background; it outlives the window. */
static void run(struct updates_page *p, const char *a, const char *b) {
	GError *error = NULL;
	GSubprocess *proc = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, &error, "tilewin-updates", a,
		b, NULL);
	if (!proc) {
		settings_status(p->s, "tilewin-updates could not be started: %s", error->message);
		g_error_free(error);
		p->auto_working = false;
		return;
	}
	g_subprocess_wait_async(proc, NULL, run_done, p);
	g_object_unref(proc);
}

static void on_install(GtkButton *b, gpointer data) {
	run(data, "install", NULL);
}

static void on_check(GtkButton *b, gpointer data) {
	run(data, "check", NULL);
}

static void on_clean(GtkButton *b, gpointer data) {
	run(data, "clean", NULL);
}

static void on_restart(GtkButton *b, gpointer data) {
	g_spawn_command_line_async("tilewinmsg panel shutdown", NULL);
}

static gboolean on_auto(GtkSwitch *sw, gboolean on, gpointer data) {
	struct updates_page *p = data;
	if (p->setting) {
		return FALSE;
	}
	// the switch stays where it was until the system says otherwise
	p->auto_working = true;
	gtk_widget_set_sensitive(p->auto_switch, FALSE);
	run(p, "auto", on ? "on" : "off");
	return TRUE;
}

static gboolean on_weekly(GtkSwitch *sw, gboolean on, gpointer data) {
	struct updates_page *p = data;
	if (p->setting) {
		return FALSE;
	}
	run(p, "weekly", on ? "on" : "off");
	return TRUE;
}

/* ---------- showing it ---------- */

static void set_subtitle(GtkWidget *row, const char *text) {
	GtkWidget *labels = gtk_widget_get_first_child(ui_row_box(row));
	gtk_label_set_text(GTK_LABEL(gtk_widget_get_last_child(labels)), text);
}

static void bytes_words(long long bytes, char *out, size_t size) {
	char *s = g_format_size((guint64)bytes);
	g_strlcpy(out, s, size);
	g_free(s);
}

static void fill_list(struct updates_page *p, const char *text, bool installing,
		const char *current_pkg, const char *tilewin) {
	char *key = g_strdup_printf("%d%s\n%s\n%s", installing, current_pkg, tilewin,
		text ? text : "");
	if (g_strcmp0(key, p->list_text) == 0) {
		g_free(key);
		return;
	}
	g_free(p->list_text);
	p->list_text = key;
	gtk_list_box_remove_all(GTK_LIST_BOX(p->list));
	int n = 0;
	// tileWin itself first, with where it is installed (not with Install updates)
	if (*tilewin) {
		char *what = g_strdup_printf("%s · with Update in the tileWin group below, or by "
			"itself when Install updates automatically is on", tilewin);
		GtkWidget *row = ui_row(p->list, "tileWin", what, NULL);
		if (installing && strcmp(current_pkg, "tileWin") == 0) {
			gtk_widget_add_css_class(row, "tw-current");
			set_subtitle(row, "Being installed now");
		}
		g_free(what);
		n++;
	}
	char **lines = g_strsplit(text ? text : "", "\n", -1);
	for (int i = 0; lines[i]; i++) {
		if (!*lines[i]) {
			continue;
		}
		char **f = g_strsplit(lines[i], "\t", 3);
		const char *name = f[0], *old = f[1] ? f[1] : "", *new = f[1] && f[2] ? f[2] : "";
		char *versions = *old ? g_strdup_printf("%s → %s", old, new) : g_strdup(new);
		GtkWidget *row = ui_row(p->list, name, versions, NULL);
		if (installing && strcmp(name, current_pkg) == 0) {
			gtk_widget_add_css_class(row, "tw-current");
			set_subtitle(row, "Being installed now");
		}
		g_free(versions);
		g_strfreev(f);
		n++;
	}
	g_strfreev(lines);
	if (n == 0) {
		ui_empty_row(p->list, "emblem-ok-symbolic", "No updates waiting", NULL);
	}
}

static void fill_history(struct updates_page *p) {
	char *text = read_file("history");
	if (g_strcmp0(text, p->history_text) == 0) {
		g_free(text);
		return;
	}
	g_free(p->history_text);
	p->history_text = text;
	gtk_list_box_remove_all(GTK_LIST_BOX(p->history));
	char **lines = g_strsplit(text ? text : "", "\n", -1);
	int count = g_strv_length(lines), shown = 0;
	for (int i = count - 1; i >= 0 && shown < 5; i--) {
		char **f = g_strsplit(lines[i], "\t", 3);
		if (f[0] && f[1] && f[2]) {
			bool ok = strcmp(f[1], "ok") == 0;
			char *what = ok ? g_strdup_printf("Checked: %s", f[2]) :
				g_strdup_printf("Failed: %s", f[2]);
			ui_row(p->history, what, f[0], NULL);
			g_free(what);
			shown++;
		}
		g_strfreev(f);
	}
	g_strfreev(lines);
	if (shown == 0) {
		ui_row(p->history, "Not checked yet", "The first check is soon after logging in", NULL);
	}
}

static void reload(struct updates_page *p) {
	GHashTable *st = read_status();
	const char *state = get(st, "state");
	bool busy = strcmp(state, "checking") == 0 || strcmp(state, "installing") == 0 ||
		strcmp(state, "cleaning") == 0;
	if (busy && nobody_working()) {
		busy = false; // stopped half way (logged out, switched off)
		state = "idle";
	}
	int count = atoi(get(st, "count"));
	int done = atoi(get(st, "done")), total = atoi(get(st, "total"));
	long long checked = g_ascii_strtoll(get(st, "checked"), NULL, 10);
	bool restart = same_boot(get(st, "restart_boot"));
	const char *message = get(st, "message"), *pkg = get(st, "current");
	bool installing = strcmp(state, "installing") == 0;
	// a newer release of tileWin, unless a package manager updates it
	bool tilewin_new = strcmp(get(st, "tilewin_new"), "yes") == 0 &&
		strcmp(get(st, "tilewin_managed"), "yes") != 0;
	const char *tw_release = get(st, "tilewin_release"), *tw_installed = get(st, "tilewin_installed");

	char *title, *sub;
	const char *icon = "software-update-available-symbolic";
	if (strcmp(state, "checking") == 0) {
		title = g_strdup("Looking for updates…");
		sub = g_strdup("Asking the package manager");
	} else if (installing) {
		title = strcmp(pkg, "tileWin") == 0 ? g_strdup_printf("Installing tileWin %s…", tw_release) :
			total > 0 ? g_strdup_printf("Installing %d of %d", done, total) :
			g_strdup(strcmp(get(st, "phase"), "downloading") == 0 ? "Downloading the updates…" :
				"Installing the updates…");
		sub = g_strdup(*pkg ? pkg : "Programs keep running");
	} else if (strcmp(state, "cleaning") == 0) {
		title = g_strdup("Cleaning up the package cache…");
		sub = g_strdup("Older versions of packages are removed");
	} else if (strcmp(state, "error") == 0) {
		icon = "dialog-error-symbolic";
		title = g_strdup("Updates failed");
		sub = g_strdup(*message ? message : "See ~/.local/state/tileWin/updates/log");
	} else {
		char *when = checked ? ago(checked) : NULL;
		int all = count + (tilewin_new ? 1 : 0);
		if (count == 0 && tilewin_new) {
			title = g_strdup_printf("tileWin %s is available", tw_release);
		} else if (all > 0) {
			title = all == 1 ? g_strdup("An update is available") :
				g_strdup_printf("%d updates are available", all);
		} else if (restart) {
			icon = "system-reboot-symbolic";
			title = g_strdup("Restart to finish the updates");
		} else if (checked) {
			icon = "emblem-ok-symbolic";
			title = g_strdup("You're up to date");
		} else {
			title = g_strdup("Not checked yet");
		}
		if (*message) {
			sub = g_strdup(message);
		} else if (restart && *get(st, "restart_for")) {
			char **names = g_strsplit(get(st, "restart_for"), ",", -1);
			char *joined = g_strjoinv(", ", names);
			sub = g_strdup_printf("Wanted by the update of %s", joined);
			g_free(joined);
			g_strfreev(names);
		} else if (when) {
			sub = g_strdup_printf("Last checked %s", when);
		} else {
			sub = g_strdup("Check now, or wait for the first check soon after logging in");
		}
		g_free(when);
	}
	gtk_image_set_from_icon_name(GTK_IMAGE(p->icon), icon);
	gtk_label_set_text(GTK_LABEL(p->title), title);
	gtk_label_set_text(GTK_LABEL(p->subtitle), sub);
	g_free(title);
	g_free(sub);
	gtk_widget_set_visible(p->bar, installing && total > 0);
	if (installing && total > 0) {
		gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(p->bar), (double)done / total);
	}
	gtk_widget_set_visible(p->install, count > 0);
	gtk_widget_set_sensitive(p->install, !busy);
	gtk_widget_set_sensitive(p->check, !busy);
	gtk_widget_set_visible(p->restart, restart && count == 0 && !busy);

	char *list = read_file("list");
	char *tilewin = tilewin_new ? g_strdup_printf("%s → %s", tw_installed, tw_release) :
		g_strdup("");
	fill_list(p, count > 0 ? list : NULL, installing, pkg, tilewin);
	g_free(tilewin);
	// tileWin by itself: on or off, and why a release was not
	char *tw_auto;
	if (strcmp(get(st, "tilewin_managed"), "yes") == 0) {
		tw_auto = g_strdup("Your package manager updates tileWin, with the system's packages");
	} else if (!auto_on()) {
		tw_auto = g_strdup("Off: a new release is only notified of. Install updates "
			"automatically below installs it too");
	} else if (*tw_release && strcmp(get(st, "tilewin_auto_failed"), tw_release) == 0) {
		tw_auto = g_strdup_printf("On, but tileWin %s was not installed by itself%s%s. Update or "
			"Build it here", tw_release, *message ? ": " : "", *message ? message : "");
	} else {
		tw_auto = g_strdup("On: a newer release is installed after the check that finds it, "
			"then tileWin restarts and your windows stay open");
	}
	set_subtitle(p->tilewin_auto_row, tw_auto);
	g_free(tw_auto);
	g_free(list);

	p->setting = true;
	gtk_switch_set_active(GTK_SWITCH(p->auto_switch), auto_on());
	gtk_switch_set_state(GTK_SWITCH(p->auto_switch), auto_on());
	gtk_widget_set_sensitive(p->auto_switch, !p->auto_working);
	const char *weekly = get(st, "weekly");
	gtk_widget_set_visible(p->weekly_row, strcmp(weekly, "on") == 0 || strcmp(weekly, "off") == 0);
	gtk_switch_set_active(GTK_SWITCH(p->weekly_switch), strcmp(weekly, "on") == 0);
	gtk_switch_set_state(GTK_SWITCH(p->weekly_switch), strcmp(weekly, "on") == 0);
	p->setting = false;

	const char *cache = get(st, "cache");
	char size[64] = "Not known yet: it is measured at each check";
	if (*cache) {
		bytes_words(g_ascii_strtoll(cache, NULL, 10), size, sizeof(size));
	}
	set_subtitle(p->cache_row, size);
	gtk_widget_set_sensitive(p->clean, !busy && *cache && g_ascii_strtoll(cache, NULL, 10) > 0);
	fill_history(p);
	g_hash_table_unref(st);
}

static gboolean reload_later(gpointer data) {
	struct updates_page *p = data;
	p->reload_id = 0;
	reload(p);
	return G_SOURCE_REMOVE;
}

static void on_state_changed(GFileMonitor *m, GFile *file, GFile *other, GFileMonitorEvent event,
		gpointer data) {
	struct updates_page *p = data;
	if (!p->reload_id) {
		p->reload_id = g_timeout_add(150, reload_later, p);
	}
}

static gboolean tick(gpointer data) {
	// "checked 3 hours ago" and a stopped installation, without a change of a file
	if (current == data && gtk_widget_get_mapped(current->title)) {
		reload(current);
	}
	return G_SOURCE_CONTINUE;
}

void updates_page_refresh(struct settings *s) {
	if (current && current->s == s) {
		ui_taskbar_keys_refresh(current->keys);
	}
}

GtkWidget *updates_page_new(struct settings *s) {
	struct updates_page *p = g_new0(struct updates_page, 1);
	p->s = s;
	p->keys = g_ptr_array_new();
	current = p;
	GtkWidget *content;
	GtkWidget *page = ui_page("Updates",
		"The updates of the system's packages (pacman, apt or dnf), and of tileWin. The System "
		"updates widget on the taskbar or the desktop shows those of the system and installs "
		"them with a click.",
		&content);

	// what there is now
	GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
	gtk_widget_set_margin_top(head, 14);
	p->icon = gtk_image_new_from_icon_name("software-update-available-symbolic");
	gtk_image_set_pixel_size(GTK_IMAGE(p->icon), 48);
	gtk_box_append(GTK_BOX(head), p->icon);
	GtkWidget *words = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_widget_set_hexpand(words, TRUE);
	gtk_widget_set_valign(words, GTK_ALIGN_CENTER);
	p->title = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(p->title), 0);
	gtk_widget_add_css_class(p->title, "tw-heading");
	p->subtitle = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(p->subtitle), 0);
	gtk_label_set_wrap(GTK_LABEL(p->subtitle), TRUE);
	gtk_widget_add_css_class(p->subtitle, "dim-label");
	gtk_box_append(GTK_BOX(words), p->title);
	gtk_box_append(GTK_BOX(words), p->subtitle);
	gtk_box_append(GTK_BOX(head), words);
	GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	gtk_widget_set_valign(buttons, GTK_ALIGN_CENTER);
	p->install = gtk_button_new_with_label("Install updates");
	gtk_widget_add_css_class(p->install, "suggested-action");
	g_signal_connect(p->install, "clicked", G_CALLBACK(on_install), p);
	p->restart = gtk_button_new_with_label("Restart…");
	g_signal_connect(p->restart, "clicked", G_CALLBACK(on_restart), p);
	p->check = gtk_button_new_with_label("Check now");
	g_signal_connect(p->check, "clicked", G_CALLBACK(on_check), p);
	gtk_box_append(GTK_BOX(buttons), p->install);
	gtk_box_append(GTK_BOX(buttons), p->restart);
	gtk_box_append(GTK_BOX(buttons), p->check);
	gtk_box_append(GTK_BOX(head), buttons);
	gtk_box_append(GTK_BOX(content), head);
	p->bar = gtk_progress_bar_new();
	gtk_widget_set_margin_top(p->bar, 8);
	gtk_box_append(GTK_BOX(content), p->bar);
	p->list = ui_group(content, "Available updates", NULL);

	// tileWin itself: the newest release or source, and whether it comes by itself
	GtkWidget *tilewin = updates_group_new(s, content);
	p->tilewin_auto_row = ui_row(tilewin, "Installed by itself", "", NULL);

	// when it happens by itself
	GtkWidget *autos = ui_group(content, "Automatic updates",
		"For the system's packages and for tileWin. The taskbar looks for updates in the "
		"background, whether the widget is placed or not");
	ui_taskbar_key(s, p->keys, autos, "updates_check", "Look for updates automatically",
		"The first time a minute and a half after logging in; a failed check again after a "
		"quarter of an hour", true, 0, 0, 1);
	// shortest first; every 6 hours, the default, is written as nothing
	static const char *const every_values[] = { "15m", "30m", "1", "3", "6", "12", "24", "168",
		NULL };
	static const char *const every_labels[] = { "Every 15 minutes", "Every 30 minutes",
		"Every hour", "Every 3 hours", "Every 6 hours", "Every 12 hours", "Once a day",
		"Once a week", NULL };
	ui_taskbar_choice_at(s, p->keys, autos, "updates_check_every", "Check for updates",
		NULL, every_values, every_labels, 4);
	ui_taskbar_key(s, p->keys, autos, "updates_notify", "Notify me of new updates",
		"Once for each set of updates not seen before, and for each new release of tileWin",
		true, 0, 0, 1);
	p->auto_switch = gtk_switch_new();
	g_signal_connect(p->auto_switch, "state-set", G_CALLBACK(on_auto), p);
	p->auto_row = ui_row(autos, "Install updates automatically",
		"The system's packages and tileWin, after each check that finds some, without asking. "
		"tileWin restarts afterwards, your windows stay open; a release of it that has to be "
		"built is left to Build above. Turning it on or off asks for the password once; it "
		"works for administrators (wheel or sudo) at this computer",
		p->auto_switch);

	// the package cache
	GtkWidget *cache = ui_group(content, "Package cache",
		"Downloaded packages the package manager keeps. Clean up removes older versions and "
		"packages no longer installed, without the password; the installed version of each "
		"package and the one before it stay, to go back, so most of the cache is what is "
		"installed now");
	p->clean = gtk_button_new_with_label("Clean up");
	g_signal_connect(p->clean, "clicked", G_CALLBACK(on_clean), p);
	p->cache_row = ui_row(cache, "Size", "", p->clean);
	p->weekly_switch = gtk_switch_new();
	g_signal_connect(p->weekly_switch, "state-set", G_CALLBACK(on_weekly), p);
	p->weekly_row = ui_row(cache, "Clean the cache every week",
		"The two newest versions of each package stay, to go back (paccache)", p->weekly_switch);

	p->history = ui_group(content, "Recent checks", NULL);

	char *dir = state_path(NULL);
	g_mkdir_with_parents(dir, 0755);
	GFile *file = g_file_new_for_path(dir);
	p->monitor = g_file_monitor_directory(file, G_FILE_MONITOR_NONE, NULL, NULL);
	g_object_unref(file);
	g_free(dir);
	if (p->monitor) {
		g_signal_connect(p->monitor, "changed", G_CALLBACK(on_state_changed), p);
	}
	g_timeout_add_seconds(20, tick, p);
	ui_taskbar_keys_refresh(p->keys);
	reload(p);
	return page;
}
