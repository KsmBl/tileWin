#define _GNU_SOURCE
/*
 * Code widgets: widgets written in C, one file each in ~/.config/tileWin/widgets
 * (docs/custom-widgets.md, widgets/tilewin-widget.h). <name>.c is compiled to
 * ~/.cache/tileWin/widgets/<name>.so when the taskbar starts (if that is older
 * than the source) and again whenever the file is saved; a header of the folder
 * saved compiles them all. "code:<name>" (or "code:<name>:2" for a second one)
 * placed on the taskbar or the desktop loads it and draws it; a new build takes
 * over the widgets that show it at once, their state started anew. What the
 * compiler said, when it failed, is in <name>.errors beside the program, the
 * build before it still in use, and the widget says so in its tooltip.
 *
 * The code runs in the taskbar's process: one that crashes it would crash it
 * again at every start. A crash inside a widget's code leaves <name>.crashed
 * (written in the signal handler), and a widget so marked is not loaded again
 * until its file is compiled anew.
 */
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <pango/pangocairo.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>
#include <glib.h>
#include "draw.h"
#include "log.h"
#include "panel.h"
#include "stringop.h"
#include "tw_paths.h"
#include "tilewin-widget.h"

#define SETTLE_MS 250 // editors write in steps: compiled once they are done

struct module {
	struct wl_list link;
	char name[64];
	char crashed_path[1024]; // written in the signal handler: made beforehand
	void *handle;
	const struct tw_widget_class *cls;
	struct proc *build;
	bool dirty, again;
	char *error; // why it has no build to show, or why the newest failed
};

struct tw_widget {
	struct wl_list link;
	struct widget *w;
	unsigned serial; // tells apart two of the same name, on the taskbar and the desktop
	struct module *m;
	const struct tw_widget_class *cls; // of the build it was started with
	void *state;
	struct loop_timer *timer;
	// where it is drawn now
	bool desktop;
	double scale;
	uint32_t colors[6];
};

static struct {
	bool started;
	struct panel *panel;
	char *dir, *cache, *config, *include;
	int fd, dir_wd, config_wd;
	struct loop_timer *settle;
	struct wl_list modules;   // struct module
	struct wl_list instances; // struct tw_widget
	struct module *volatile calling; // whose code runs now, for the crash handler
	unsigned loads, placed;
} cw = { .fd = -1, .dir_wd = -1, .config_wd = -1 };

static void scan(bool all);

/* ---------- crashes ---------- */

static void crashed(int sig) {
	struct module *m = cw.calling;
	if (m) {
		int fd = open(m->crashed_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
		if (fd >= 0) {
			static const char text[] = "crashed the taskbar\n";
			ssize_t n = write(fd, text, sizeof(text) - 1);
			(void)n;
			close(fd);
		}
	}
	signal(sig, SIG_DFL);
	raise(sig);
}

static void catch_crashes(void) {
	static const int sigs[] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT };
	for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) {
		struct sigaction sa = { .sa_handler = crashed, .sa_flags = SA_RESETHAND | SA_NODEFER };
		sigemptyset(&sa.sa_mask);
		sigaction(sigs[i], &sa, NULL);
	}
}

#define CALL(t, ...) do { \
		cw.calling = (t)->m; \
		__VA_ARGS__; \
		cw.calling = NULL; \
	} while (0)

/* ---------- paths ---------- */

static char *path_of(const char *dir, const char *name, const char *suffix) {
	return format_str("%s/%s%s", dir, name, suffix);
}

static bool name_ok(const char *name, size_t len) {
	if (len == 0 || len >= sizeof(((struct module *)0)->name)) {
		return false;
	}
	for (size_t i = 0; i < len; i++) {
		char c = name[i];
		if (!g_ascii_isalnum(c) && c != '-' && c != '_') {
			return false;
		}
	}
	return true;
}

static bool mtime_of(const char *path, struct timespec *t) {
	struct stat st;
	if (stat(path, &st) != 0) {
		return false;
	}
	*t = st.st_mtim;
	return true;
}

static bool newer(struct timespec a, struct timespec b) {
	return a.tv_sec > b.tv_sec || (a.tv_sec == b.tv_sec && a.tv_nsec > b.tv_nsec);
}

/* ---------- modules ---------- */

static struct module *module_named(const char *name, size_t len, bool add) {
	if (!name_ok(name, len)) {
		return NULL;
	}
	struct module *m;
	wl_list_for_each(m, &cw.modules, link) {
		if (strlen(m->name) == len && strncmp(m->name, name, len) == 0) {
			return m;
		}
	}
	if (!add) {
		return NULL;
	}
	m = calloc(1, sizeof(*m));
	memcpy(m->name, name, len);
	snprintf(m->crashed_path, sizeof(m->crashed_path), "%s/%s.crashed", cw.cache, m->name);
	wl_list_insert(cw.modules.prev, &m->link);
	return m;
}

/* The module of a file of the folder, "<name>.c"; NULL for another file. */
static struct module *module_of_file(const char *file, bool add) {
	size_t len = strlen(file);
	if (len < 3 || strcmp(file + len - 2, ".c") != 0) {
		return NULL;
	}
	return module_named(file, len - 2, add);
}

static void set_error(struct module *m, const char *error) {
	free(m->error);
	m->error = error ? strdup(error) : NULL;
}

/* The first line of what the compiler said that says what is wrong. */
static char *first_error(const char *path) {
	char *text = NULL;
	if (!g_file_get_contents(path, &text, NULL, NULL)) {
		return strdup("it does not compile");
	}
	char **lines = g_strsplit(text, "\n", -1);
	char *found = NULL;
	for (char **l = lines; *l && !found; l++) {
		if (strstr(*l, "error")) {
			const char *line = *l;
			// the file without the folder
			const char *slash = strrchr(line, '/');
			const char *colon = strchr(line, ':');
			found = strdup(slash && colon && slash < colon ? slash + 1 : line);
		}
	}
	if (!found) {
		found = strdup(lines[0] && *lines[0] ? lines[0] : "it does not compile");
	}
	g_strfreev(lines);
	g_free(text);
	return found;
}

static void instance_start(struct tw_widget *t);
static void instance_stop(struct tw_widget *t);

/*
 * Loads the newest build: a copy of its own name, as the dynamic loader would
 * hand out the one loaded already for the same file. The widgets that show
 * it go over to it; the build before it is unloaded.
 */
static bool module_load(struct module *m) {
	char *so = path_of(cw.cache, m->name, ".so");
	struct timespec built, crash;
	if (!mtime_of(so, &built)) {
		free(so);
		return false;
	}
	if (mtime_of(m->crashed_path, &crash) && !newer(built, crash)) {
		set_error(m, "It crashed the taskbar: it is loaded again once it is saved again");
		free(so);
		return false;
	}
	char *copy = format_str("%s/.%s.%d.%u.so", cw.cache, m->name, (int)getpid(), ++cw.loads);
	unlink(copy);
	bool linked = link(so, copy) == 0;
	free(so);
	if (!linked) {
		free(copy);
		return false;
	}
	cw.calling = m; // its constructors run now
	void *handle = dlopen(copy, RTLD_NOW | RTLD_LOCAL);
	cw.calling = NULL;
	unlink(copy);
	free(copy);
	if (!handle) {
		char *error = format_str("It cannot be loaded: %s", dlerror());
		set_error(m, error);
		free(error);
		return false;
	}
	const struct tw_widget_class *cls = dlsym(handle, "tw_widget_class");
	if (!cls || cls->api < 1 || cls->api > TW_WIDGET_API) {
		set_error(m, !cls ? "It has no TW_WIDGET_CLASS" :
			"It was written for another version of tilewin-widget.h");
		dlclose(handle);
		return false;
	}
	void *old = m->handle;
	struct tw_widget *t;
	wl_list_for_each(t, &cw.instances, link) {
		if (t->m == m) {
			instance_stop(t);
		}
	}
	m->handle = handle;
	m->cls = cls;
	set_error(m, NULL);
	wl_list_for_each(t, &cw.instances, link) {
		if (t->m == m) {
			instance_start(t);
			widget_set_dirty(t->w);
		}
	}
	if (old) {
		dlclose(old);
	}
	sway_log(SWAY_INFO, "Code widget %s loaded", m->name);
	return true;
}

static bool module_used(struct module *m) {
	struct tw_widget *t;
	wl_list_for_each(t, &cw.instances, link) {
		if (t->m == m) {
			return true;
		}
	}
	return false;
}

static void redraw_module(struct module *m) {
	struct tw_widget *t;
	wl_list_for_each(t, &cw.instances, link) {
		if (t->m == m) {
			widget_set_dirty(t->w);
		}
	}
}

/* ---------- compiling ---------- */

static const char build_script[] =
	"src=$1 out=$2 errors=$3 include=$4 cflags=$5; shift 5\n"
	"rm -f \"$out.new\"\n"
	"flags=$(pkg-config --cflags --libs cairo \"$@\" 2>&1) || {\n"
	"  printf '%s\\n' \"$flags\" > \"$errors\"; exit 1; }\n"
	"if ${CC:-cc} -std=gnu17 -O2 -g -Wall -fPIC -shared -fdiagnostics-color=never \\\n"
	"    -I\"$include\" -I\"$(dirname \"$src\")\" -o \"$out.new\" \"$src\" $cflags $flags -lm \\\n"
	"    > \"$errors.new\" 2>&1; then\n"
	"  mv -f \"$out.new\" \"$out\" && rm -f \"$errors\" \"$errors.new\" && exit 0\n"
	"fi\n"
	"mv -f \"$errors.new\" \"$errors\"\n"
	"rm -f \"$out.new\"\n"
	"exit 1\n";

/* The value of "@key value" in the comments of the source, in out; false for none. */
static bool source_value(const char *text, const char *key, char *out, size_t size) {
	size_t klen = strlen(key);
	for (const char *line = text; line && *line;) {
		const char *p = line;
		while (*p == ' ' || *p == '\t' || *p == '/' || *p == '*') {
			p++;
		}
		if (*p == '@' && strncmp(p + 1, key, klen) == 0 &&
				(p[1 + klen] == ' ' || p[1 + klen] == '\t')) {
			p += 1 + klen;
			p += strspn(p, " \t");
			size_t len = strcspn(p, "\r\n");
			const char *close = strstr(p, "*/");
			if (close && (size_t)(close - p) < len) {
				len = close - p;
			}
			while (len && (p[len - 1] == ' ' || p[len - 1] == '\t')) {
				len--;
			}
			snprintf(out, size, "%.*s", (int)len, p);
			return true;
		}
		line = strchr(line, '\n');
		line = line ? line + 1 : NULL;
	}
	return false;
}

static void start_dirty(void);

static void built(void *data, const char *output) {
	struct module *m = data;
	m->build = NULL;
	char *errors = path_of(cw.cache, m->name, ".errors");
	if (access(errors, F_OK) == 0) {
		char *first = first_error(errors);
		sway_log(SWAY_ERROR, "Code widget %s does not compile: %s", m->name, first);
		char *text = format_str("It does not compile: %s%s", first,
			m->handle ? " (the build before is shown)" : "");
		set_error(m, text);
		free(text);
		free(first);
		redraw_module(m);
	} else {
		sway_log(SWAY_INFO, "Code widget %s compiled", m->name);
		unlink(m->crashed_path); // a new build is given another chance
		set_error(m, NULL);
		if (module_used(m)) {
			module_load(m);
		}
		redraw_module(m);
	}
	free(errors);
	if (m->again) {
		m->again = false;
		m->dirty = true;
	}
	start_dirty();
}

static void build(struct module *m) {
	m->dirty = false;
	char *src = path_of(cw.dir, m->name, ".c");
	char *out = path_of(cw.cache, m->name, ".so");
	char *errors = path_of(cw.cache, m->name, ".errors");
	char packages[512] = "", cflags[512] = "";
	char *text = NULL;
	if (g_file_get_contents(src, &text, NULL, NULL)) {
		source_value(text, "packages", packages, sizeof(packages));
		source_value(text, "cflags", cflags, sizeof(cflags));
		g_free(text);
	}
	GString *command = g_string_new("set -- ");
	const char *args[] = { src, out, errors, cw.include, cflags };
	for (size_t i = 0; i < sizeof(args) / sizeof(args[0]); i++) {
		char *quoted = g_shell_quote(args[i]);
		g_string_append_printf(command, "%s ", quoted);
		g_free(quoted);
	}
	char **words = g_strsplit_set(packages, " \t,", -1);
	for (char **word = words; *word; word++) {
		if (**word && strcmp(*word, "cairo") != 0 && strcmp(*word, "none") != 0) {
			char *quoted = g_shell_quote(*word);
			g_string_append_printf(command, "%s ", quoted);
			g_free(quoted);
		}
	}
	g_strfreev(words);
	char *script = g_shell_quote(build_script);
	// at a low priority: the taskbar itself stays quick
	g_string_append_printf(command, "; nice -n 10 sh -c %s sh \"$@\"", script);
	g_free(script);
	sway_log(SWAY_INFO, "Code widget %s: compiling", m->name);
	m->build = proc_run(cw.panel, command->str, false, NULL, built, m);
	g_string_free(command, TRUE);
	free(src);
	free(out);
	free(errors);
}

static void start_dirty(void) {
	struct module *m;
	wl_list_for_each(m, &cw.modules, link) {
		if (m->dirty && !m->build) {
			build(m);
		}
	}
}

/* Its source gone: its build too, and the widgets that showed it say so. */
static void source_gone(struct module *m) {
	char *src = path_of(cw.dir, m->name, ".c");
	bool there = access(src, F_OK) == 0;
	free(src);
	if (there) {
		return; // an editor that moves the old file away and writes a new one
	}
	const char *suffixes[] = { ".so", ".errors", ".crashed" };
	for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
		char *path = path_of(cw.cache, m->name, suffixes[i]);
		unlink(path);
		free(path);
	}
	m->dirty = m->again = false;
	struct tw_widget *t;
	wl_list_for_each(t, &cw.instances, link) {
		if (t->m == m) {
			instance_stop(t);
		}
	}
	if (m->handle) {
		dlclose(m->handle);
		m->handle = NULL;
		m->cls = NULL;
	}
	set_error(m, "Its file is gone from the widgets folder");
	redraw_module(m);
}

static void settled(void *data) {
	cw.settle = NULL;
	struct module *m;
	wl_list_for_each(m, &cw.modules, link) {
		if (m->error && !m->dirty && !m->build) {
			source_gone(m);
		}
	}
	start_dirty();
}

static void settle_soon(void) {
	if (cw.settle) {
		loop_remove_timer(cw.panel->loop, cw.settle);
	}
	cw.settle = loop_add_timer(cw.panel->loop, SETTLE_MS, settled, NULL);
}

static void changed(struct module *m) {
	if (m->build) {
		m->again = true;
	} else {
		m->dirty = true;
	}
	settle_soon();
}

/* Whether the build is older than the source and it was not tried since. */
static bool stale(struct module *m) {
	char *src = path_of(cw.dir, m->name, ".c");
	char *so = path_of(cw.cache, m->name, ".so");
	char *errors = path_of(cw.cache, m->name, ".errors");
	struct timespec s = { 0 }, b, e;
	bool have_src = mtime_of(src, &s);
	bool result = have_src && !(mtime_of(so, &b) && !newer(s, b)) &&
		!(mtime_of(errors, &e) && !newer(s, e));
	if (!result && have_src && mtime_of(errors, &e) && newer(e, s) && !(mtime_of(so, &b) && newer(b, e))) {
		char *first = first_error(errors);
		char *text = format_str("It does not compile: %s", first);
		set_error(m, text);
		free(text);
		free(first);
	}
	free(src);
	free(so);
	free(errors);
	return result;
}

static void scan(bool all) {
	DIR *d = cw.dir ? opendir(cw.dir) : NULL;
	if (!d) {
		return;
	}
	struct dirent *e;
	while ((e = readdir(d))) {
		struct module *m = module_of_file(e->d_name, true);
		if (m && (all || stale(m))) {
			changed(m);
		}
	}
	closedir(d);
}

static void watch_dir(void) {
	if (cw.dir_wd >= 0 || cw.fd < 0) {
		return;
	}
	cw.dir_wd = inotify_add_watch(cw.fd, cw.dir, IN_CLOSE_WRITE | IN_MOVED_TO |
		IN_MOVED_FROM | IN_DELETE | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR);
	if (cw.dir_wd >= 0) {
		scan(false);
	}
}

static void inotify_readable(int fd, short mask, void *data) {
	char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
	ssize_t n;
	while ((n = read(fd, buf, sizeof(buf))) > 0) {
		for (char *p = buf; p < buf + n;) {
			struct inotify_event *ev = (struct inotify_event *)p;
			p += sizeof(*ev) + ev->len;
			if (ev->wd == cw.config_wd) {
				if (ev->len && strcmp(ev->name, "widgets") == 0 && (ev->mask & IN_ISDIR)) {
					watch_dir();
				}
				continue;
			}
			if (ev->wd != cw.dir_wd) {
				continue;
			}
			if (ev->mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_IGNORED)) {
				cw.dir_wd = -1;
				continue;
			}
			if (!ev->len) {
				continue;
			}
			size_t len = strlen(ev->name);
			if (ev->mask & (IN_DELETE | IN_MOVED_FROM)) {
				struct module *m = module_of_file(ev->name, false);
				if (m && !m->build) {
					set_error(m, "Its file is gone from the widgets folder");
					settle_soon(); // gone, unless it is back by then
				}
			} else if (len > 2 && strcmp(ev->name + len - 2, ".h") == 0) {
				scan(true); // a header of theirs: any of them may use it
			} else {
				struct module *m = module_of_file(ev->name, true);
				if (m) {
					changed(m);
				}
			}
		}
	}
}

static void code_start(struct panel *panel) {
	if (cw.started) {
		return;
	}
	cw.started = true;
	cw.panel = panel;
	wl_list_init(&cw.modules);
	wl_list_init(&cw.instances);
	cw.config = tw_config_dir();
	char *cache = tw_cache_dir();
	cw.dir = cw.config ? path_of(cw.config, "widgets", "") : NULL;
	cw.cache = cache ? path_of(cache, "widgets", "") : NULL;
	cw.include = format_str("%s/widgets", tw_data_dir());
	free(cache);
	if (!cw.dir || !cw.cache) {
		return;
	}
	tw_mkdir_p(cw.cache);
	catch_crashes();
	cw.fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (cw.fd < 0) {
		return;
	}
	loop_add_fd(panel->loop, cw.fd, POLLIN, inotify_readable, NULL);
	tw_mkdir_p(cw.config);
	cw.config_wd = inotify_add_watch(cw.fd, cw.config, IN_CREATE | IN_MOVED_TO | IN_ONLYDIR);
	watch_dir();
}

void code_widgets_init(struct panel *panel) {
	code_start(panel);
}

/* ---------- a placed widget ---------- */

static void tick(void *data) {
	struct tw_widget *t = data;
	t->timer = NULL;
	if (!t->cls || !t->w->active) {
		return;
	}
	if (t->cls->update) {
		CALL(t, t->cls->update(t, t->state));
	}
	widget_set_dirty(t->w);
	if (t->cls->interval_ms > 0) {
		t->timer = loop_add_timer(cw.panel->loop, t->cls->interval_ms, tick, t);
	}
}

static void timer_stop(struct tw_widget *t) {
	if (t->timer) {
		loop_remove_timer(cw.panel->loop, t->timer);
		t->timer = NULL;
	}
}

static void instance_start(struct tw_widget *t) {
	t->cls = t->m->cls;
	if (!t->cls) {
		return;
	}
	t->state = calloc(1, t->cls->state_size ? t->cls->state_size : 1);
	if (t->cls->init) {
		CALL(t, t->cls->init(t, t->state));
	}
	if (t->w->active && t->cls->interval_ms > 0) {
		tick(t); // updated once at the start
	}
}

static void instance_stop(struct tw_widget *t) {
	timer_stop(t);
	if (t->cls && t->cls->destroy) {
		CALL(t, t->cls->destroy(t, t->state));
	}
	free(t->state);
	t->state = NULL;
	t->cls = NULL;
}

static void code_init(struct widget *w) {
	code_start(w->panel);
	struct tw_widget *t = calloc(1, sizeof(*t));
	t->w = w;
	t->serial = ++cw.placed;
	t->scale = 1;
	w->data = t;
	// code:<name> or code:<name>:2
	const char *name = strchr(w->name, ':');
	name = name ? name + 1 : "";
	size_t len = strcspn(name, ":");
	t->m = module_named(name, len, true);
	wl_list_insert(&cw.instances, &t->link);
	if (!t->m) {
		return;
	}
	if (!t->m->handle) {
		char *so = path_of(cw.cache, t->m->name, ".so");
		struct stat st;
		bool there = stat(so, &st) == 0;
		free(so);
		if (there && !t->m->build && !t->m->dirty) {
			module_load(t->m); // starts this one too
			return;
		}
		if (!there && !t->m->error && !t->m->build && !t->m->dirty) {
			char *src = path_of(cw.dir, t->m->name, ".c");
			if (access(src, F_OK) != 0) {
				set_error(t->m, "There is no such file in the widgets folder");
			}
			free(src);
		}
	} else {
		instance_start(t);
	}
}

static void code_destroy(struct widget *w) {
	struct tw_widget *t = w->data;
	instance_stop(t);
	wl_list_remove(&t->link);
	free(t);
}

static void code_set_active(struct widget *w, bool active) {
	struct tw_widget *t = w->data;
	if (!active) {
		timer_stop(t);
	} else if (t->cls && t->cls->interval_ms > 0 && !t->timer) {
		tick(t);
	}
}

static const char *short_name(struct tw_widget *t) {
	return t->m ? t->m->name : t->w->name;
}

/* What it shows before it has a build: being compiled, or that something is wrong. */
static char *placeholder(struct tw_widget *t) {
	if (!t->m) {
		return format_str("%s?", t->w->name);
	}
	if (t->m->error) {
		return format_str("⚠ %s", short_name(t));
	}
	return format_str("… %s", short_name(t));
}

static void taskbar_colors(struct tw_widget *t, struct panel *panel) {
	struct gadget_palette pal;
	gadget_palette(panel, t->w, false, &pal);
	uint32_t fg = bar_fg(panel);
	t->colors[TW_COLOR_TEXT] = fg;
	t->colors[TW_COLOR_DIM] = (fg & 0xffffff00) | 0x99;
	t->colors[TW_COLOR_ACCENT] = pal.accent;
	t->colors[TW_COLOR_TRACK] = (fg & 0xffffff00) | 0x33;
	t->colors[TW_COLOR_WARNING] = pal.warning;
	t->colors[TW_COLOR_CRITICAL] = pal.critical;
}

static int code_measure(struct widget *w, struct render_ctx *ctx) {
	struct tw_widget *t = w->data;
	t->desktop = false; // the taskbar's look, also on the desktop in the style "compact"
	t->scale = 1;
	if (!t->cls) {
		char *text = placeholder(t);
		int width = render_text_width(ctx, bar_font(ctx->panel), text) + 12;
		free(text);
		return width;
	}
	int width = ctx->height;
	if (t->cls->width) {
		CALL(t, width = t->cls->width(t, t->state, ctx->height));
	}
	return width < 0 ? 0 : width;
}

static void code_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct tw_widget *t = w->data;
	if (ctx->style != PSV_CLASSIC && ctx->style != PSV_LUNA) {
		render_item_bg(ctx, b, false, render_hover(ctx, b), render_pressed(ctx, b));
	}
	taskbar_colors(t, ctx->panel);
	t->desktop = false;
	t->scale = 1;
	if (!t->cls) {
		char *text = placeholder(t);
		pd_text(ctx->cairo, bar_font(ctx->panel), text, b.x + 6, b.y, b.width - 12, b.height,
			t->colors[TW_COLOR_DIM], PD_LEFT);
		free(text);
	} else if (t->cls->draw) {
		cairo_t *cr = ctx->cairo;
		cairo_save(cr);
		cairo_translate(cr, b.x, b.y);
		cairo_rectangle(cr, 0, 0, b.width, b.height);
		cairo_clip(cr);
		CALL(t, t->cls->draw(t, t->state, cr, b.width, b.height));
		cairo_restore(cr);
	}
	psurface_add_hotspot(ctx->surface, b.x, b.y, b.width, b.height, w, 0, 0, NULL);
}

static bool code_draw_gadget(struct widget *w, struct gadget_ctx *ctx,
		const struct gadget_palette *pal) {
	struct tw_widget *t = w->data;
	if (!ctx->style || strcmp(ctx->style, "own") != 0) {
		return false; // compact: as on the taskbar
	}
	t->desktop = true;
	t->scale = ctx->scale > 0 ? ctx->scale : 1;
	t->colors[TW_COLOR_TEXT] = pal->fg;
	t->colors[TW_COLOR_DIM] = pal->dim;
	t->colors[TW_COLOR_ACCENT] = pal->accent;
	t->colors[TW_COLOR_TRACK] = pal->track;
	t->colors[TW_COLOR_WARNING] = pal->warning;
	t->colors[TW_COLOR_CRITICAL] = pal->critical;
	cairo_t *cr = ctx->cairo;
	if (!t->cls) {
		char *text = placeholder(t);
		char font[200];
		snprintf(font, sizeof(font), "%s %dpx", pal->family, (int)(13 * t->scale));
		pd_text(cr, font, text, 10 * t->scale, 0, ctx->width - 20 * t->scale, ctx->height,
			pal->dim, PD_CENTER);
		free(text);
		return true;
	}
	if (t->cls->draw) {
		cairo_save(cr);
		cairo_rectangle(cr, 0, 0, ctx->width, ctx->height);
		cairo_clip(cr);
		CALL(t, t->cls->draw(t, t->state, cr, ctx->width, ctx->height));
		cairo_restore(cr);
	}
	return true;
}

static bool code_click(struct widget *w, struct psurface *s, struct hotspot *hs,
		uint32_t button, double x, double y) {
	struct tw_widget *t = w->data;
	if (!t->cls || !t->cls->click) {
		return false;
	}
	int b = button == BTN_LEFT ? TW_BUTTON_LEFT : button == BTN_MIDDLE ? TW_BUTTON_MIDDLE :
		button == BTN_RIGHT ? TW_BUTTON_RIGHT : 0;
	if (!b) {
		return false;
	}
	bool took = false;
	CALL(t, took = t->cls->click(t, t->state, b, x - hs->box.x, y - hs->box.y));
	if (took) {
		widget_set_dirty(w);
	}
	return took;
}

static bool code_scroll(struct widget *w, struct psurface *s, struct hotspot *hs,
		int direction) {
	struct tw_widget *t = w->data;
	if (!t->cls || !t->cls->scroll) {
		return false;
	}
	CALL(t, t->cls->scroll(t, t->state, direction < 0 ? -1 : 1));
	widget_set_dirty(w);
	return true;
}

/* A build for api 1 has a shorter class: what api 2 added is not there to read. */
static bool has_menu(const struct tw_widget *t) {
	return t->cls && t->cls->api >= 2 && t->cls->menu;
}

struct tw_menu {
	struct tw_widget *t;
	list_t *items;
};

static list_t *code_menu_items(struct widget *w) {
	struct tw_widget *t = w->data;
	if (!t || !has_menu(t)) {
		return NULL;
	}
	struct tw_menu menu = { .t = t, .items = create_list() };
	CALL(t, t->cls->menu(t, t->state, &menu));
	return menu.items;
}

void code_widget_command(struct panel *panel, int argc, char **argv) {
	if (argc < 3 || strcmp(argv[1], "menu") != 0) {
		return;
	}
	int id = atoi(argv[2]);
	// the same name can be on the taskbar and the desktop: the menu says which
	// of them it was opened on; without that (typed by hand) it is the first
	unsigned serial = argc > 3 ? strtoul(argv[3], NULL, 10) : 0;
	struct tw_widget *t;
	wl_list_for_each(t, &cw.instances, link) {
		if (strcmp(t->w->name, argv[0]) == 0 && has_menu(t) &&
				(!serial || t->serial == serial)) {
			if (t->cls->menu_chosen) {
				CALL(t, t->cls->menu_chosen(t, t->state, id));
			}
			widget_set_dirty(t->w);
			return;
		}
	}
}

static char *code_tooltip(struct widget *w, struct hotspot *hs) {
	struct tw_widget *t = w->data;
	if (!t->cls) {
		if (t->m && t->m->error) {
			return format_str("%s: %s", short_name(t), t->m->error);
		}
		return format_str("%s is being compiled", short_name(t));
	}
	char *text = NULL;
	if (t->cls->tooltip) {
		CALL(t, text = t->cls->tooltip(t, t->state));
	}
	if (t->m->error) {
		// a new build that failed, the one before shown: say so under its own
		char *both = format_str("%s%s%s", text ? text : "", text ? "\n\n" : "", t->m->error);
		free(text);
		return both;
	}
	return text;
}

const struct widget_impl widget_code = {
	.type = "code",
	.init = code_init,
	.destroy = code_destroy,
	.measure = code_measure,
	.render = code_render,
	.click = code_click,
	.scroll = code_scroll,
	.tooltip = code_tooltip,
	.set_active = code_set_active,
	.draw_gadget = code_draw_gadget,
	.menu_items = code_menu_items,
};

/* ---------- what a widget's code can ask of tileWin (tilewin-widget.h) ---------- */

#define API __attribute__((visibility("default")))

API void tw_widget_redraw(struct tw_widget *t) {
	if (t && t->w) {
		widget_set_dirty(t->w);
	}
}

API const char *tw_widget_name(struct tw_widget *t) {
	const char *colon = t ? strchr(t->w->name, ':') : NULL;
	return colon ? colon + 1 : t ? t->w->name : "";
}

API bool tw_widget_on_desktop(struct tw_widget *t) {
	return t && t->desktop;
}

API double tw_widget_scale(struct tw_widget *t) {
	return t ? t->scale : 1;
}

API uint32_t tw_widget_color(struct tw_widget *t, enum tw_color color) {
	if (!t || (int)color < 0 || color > TW_COLOR_CRITICAL) {
		return 0x000000ff;
	}
	return t->colors[color];
}

API void tw_widget_set_source(struct tw_widget *t, cairo_t *cr, enum tw_color color) {
	uint32_t c = tw_widget_color(t, color);
	cairo_set_source_rgba(cr, (c >> 24 & 0xff) / 255.0, (c >> 16 & 0xff) / 255.0,
		(c >> 8 & 0xff) / 255.0, (c & 0xff) / 255.0);
}

static PangoLayout *layout_for(struct tw_widget *t, cairo_t *cr, const char *text, double size,
		int flags) {
	PangoLayout *layout = pango_cairo_create_layout(cr);
	PangoFontDescription *font = pango_font_description_from_string(
		t && cw.panel ? bar_font(cw.panel) : "Sans 9");
	if (size > 0) {
		pango_font_description_set_absolute_size(font, size * PANGO_SCALE);
	}
	if (flags & TW_TEXT_BOLD) {
		pango_font_description_set_weight(font, PANGO_WEIGHT_BOLD);
	}
	pango_layout_set_font_description(layout, font);
	pango_font_description_free(font);
	pango_layout_set_text(layout, text ? text : "", -1);
	return layout;
}

API void tw_widget_text(struct tw_widget *t, cairo_t *cr, const char *text, double x, double y,
		double width, double height, double size, int flags) {
	if (!text || !*text || width <= 0) {
		return;
	}
	PangoLayout *layout = layout_for(t, cr, text, size, flags);
	pango_layout_set_width(layout, (int)(width * PANGO_SCALE));
	pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
	pango_layout_set_alignment(layout, flags & TW_TEXT_CENTER ? PANGO_ALIGN_CENTER :
		flags & TW_TEXT_RIGHT ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
	int lw, lh;
	pango_layout_get_pixel_size(layout, &lw, &lh);
	double top = flags & TW_TEXT_TOP ? y : y + (height - lh) / 2;
	cairo_move_to(cr, x, top);
	pango_cairo_show_layout(cr, layout);
	g_object_unref(layout);
}

API double tw_widget_text_width(struct tw_widget *t, cairo_t *cr, const char *text, double size,
		int flags) {
	PangoLayout *layout = layout_for(t, cr, text, size, flags);
	int lw, lh;
	pango_layout_get_pixel_size(layout, &lw, &lh);
	g_object_unref(layout);
	return lw;
}

API const char *tw_widget_option(struct tw_widget *t, const char *key, const char *fallback) {
	return t && key ? widget_conf(t->w, key, fallback) : fallback;
}

API void tw_menu_add(struct tw_menu *menu, const char *label, int id, bool checked) {
	if (!menu || !label || !menu->t->w) {
		return;
	}
	char *cmd = format_str("panel codewidget %s menu %d %u", menu->t->w->name, id,
		menu->t->serial);
	struct menu_item *item = menu_item_new(label, cmd);
	free(cmd);
	item->checked = checked;
	list_add(menu->items, item);
}

API void tw_menu_separator(struct tw_menu *menu) {
	if (menu) {
		list_add(menu->items, menu_item_separator());
	}
}

API void tw_widget_command(struct tw_widget *t, const char *command) {
	if (t && command && cw.panel) {
		bar_run_command(cw.panel, command, NULL);
	}
}
