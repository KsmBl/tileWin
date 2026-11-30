#define _GNU_SOURCE // struct ucred
#include <errno.h>
#include <glib-unix.h>
#include <json.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include "ipc.h"
#include "settings.h"

static const char ipc_magic[] = { 'i', '3', '-', 'i', 'p', 'c' };

/*
 * Only talks to tileWin: SWAYSOCK is used as a fallback only when it points
 * at a tileWin socket, so commands never reach a plain sway session.
 */
static char *socket_path(void) {
	const char *path = g_getenv("TILEWINSOCK");
	if (path && *path) {
		return g_strdup(path);
	}
	path = g_getenv("SWAYSOCK");
	if (path && strstr(path, "tilewin")) {
		return g_strdup(path);
	}
	return NULL;
}

static bool write_all(int fd, const void *data, size_t len) {
	const char *p = data;
	while (len > 0) {
		ssize_t n = write(fd, p, len);
		if (n < 0 && errno == EINTR) {
			continue;
		}
		if (n <= 0) {
			return false;
		}
		p += n;
		len -= n;
	}
	return true;
}

static bool read_all(int fd, void *data, size_t len) {
	char *p = data;
	while (len > 0) {
		ssize_t n = read(fd, p, len);
		if (n < 0 && errno == EINTR) {
			continue;
		}
		if (n <= 0) {
			return false;
		}
		p += n;
		len -= n;
	}
	return true;
}

int tw_ipc_can_nice(void) {
	char *path = socket_path();
	if (!path) {
		return -1;
	}
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	g_strlcpy(addr.sun_path, path, sizeof(addr.sun_path));
	g_free(path);
	struct ucred cred = { 0 };
	socklen_t len = sizeof(cred);
	if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
			getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) < 0) {
		if (fd >= 0) {
			close(fd);
		}
		return -1;
	}
	close(fd);
	// the capabilities it has in effect: CAP_SYS_NICE is bit 23
	char *status_path = g_strdup_printf("/proc/%d/status", (int)cred.pid), *status = NULL;
	int result = -1;
	if (g_file_get_contents(status_path, &status, NULL, NULL)) {
		const char *line = strstr(status, "\nCapEff:");
		if (line) {
			unsigned long long caps = g_ascii_strtoull(line + 9, NULL, 16);
			result = (caps >> 23) & 1;
		}
	}
	g_free(status);
	g_free(status_path);
	return result;
}

char *tw_ipc_request(uint32_t type, const char *payload) {
	char *path = socket_path();
	if (!path) {
		return NULL;
	}
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0) {
		g_free(path);
		return NULL;
	}
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	g_strlcpy(addr.sun_path, path, sizeof(addr.sun_path));
	g_free(path);
	struct timeval tv = { .tv_sec = 3 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		close(fd);
		return NULL;
	}
	uint32_t len = payload ? strlen(payload) : 0;
	char header[14];
	memcpy(header, ipc_magic, sizeof(ipc_magic));
	memcpy(header + 6, &len, 4);
	memcpy(header + 10, &type, 4);
	char *reply = NULL;
	if (write_all(fd, header, sizeof(header)) && write_all(fd, payload, len) &&
			read_all(fd, header, sizeof(header))) {
		uint32_t reply_len;
		memcpy(&reply_len, header + 6, 4);
		reply = g_malloc(reply_len + 1);
		if (read_all(fd, reply, reply_len)) {
			reply[reply_len] = '\0';
		} else {
			g_free(reply);
			reply = NULL;
		}
	}
	close(fd);
	return reply;
}

struct ipc_watch {
	int fd;
	void (*changed)(gpointer data);
	gpointer data;
};

static void watch_free(gpointer data) {
	struct ipc_watch *watch = data;
	close(watch->fd);
	g_free(watch);
}

static gboolean on_watch_readable(gint fd, GIOCondition condition, gpointer data) {
	struct ipc_watch *watch = data;
	char header[14];
	if ((condition & (G_IO_HUP | G_IO_ERR)) || !read_all(fd, header, sizeof(header))) {
		return G_SOURCE_REMOVE; // tileWin ended
	}
	uint32_t len, type;
	memcpy(&len, header + 6, 4);
	memcpy(&type, header + 10, 4);
	char *payload = g_malloc(len + 1);
	bool ok = read_all(fd, payload, len);
	g_free(payload);
	if (!ok) {
		return G_SOURCE_REMOVE;
	}
	if (type & 0x80000000u) { // an event, not the reply to subscribing
		watch->changed(watch->data);
	}
	return G_SOURCE_CONTINUE;
}

guint tw_ipc_watch(const char *events, void (*changed)(gpointer data), gpointer data) {
	char *path = socket_path();
	if (!path) {
		return 0;
	}
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	g_strlcpy(addr.sun_path, path, sizeof(addr.sun_path));
	g_free(path);
	if (fd < 0) {
		return 0;
	}
	uint32_t len = strlen(events), type = IPC_SUBSCRIBE;
	char header[14];
	memcpy(header, ipc_magic, sizeof(ipc_magic));
	memcpy(header + 6, &len, 4);
	memcpy(header + 10, &type, 4);
	struct timeval tv = { .tv_sec = 3 }; // an event that stops halfway does not hang the window
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
			!write_all(fd, header, sizeof(header)) || !write_all(fd, events, len)) {
		close(fd);
		return 0;
	}
	struct ipc_watch *watch = g_new0(struct ipc_watch, 1);
	watch->fd = fd;
	watch->changed = changed;
	watch->data = data;
	return g_unix_fd_add_full(G_PRIORITY_DEFAULT, fd, G_IO_IN | G_IO_HUP | G_IO_ERR,
		on_watch_readable, watch, watch_free);
}

bool tw_ipc_available(void) {
	char *reply = tw_ipc_request(IPC_GET_TILEWIN, "");
	g_free(reply);
	return reply != NULL;
}

bool tw_ipc_command(const char *command, char **error) {
	char *reply = tw_ipc_request(IPC_COMMAND, command);
	if (!reply) {
		if (error) {
			*error = g_strdup("tileWin is not running");
		}
		return false;
	}
	bool ok = true;
	json_object *obj = json_tokener_parse(reply);
	g_free(reply);
	int n = obj && json_object_is_type(obj, json_type_array) ?
		(int)json_object_array_length(obj) : 0;
	for (int i = 0; i < n; i++) {
		json_object *result = json_object_array_get_idx(obj, i);
		json_object *success, *err;
		if (json_object_object_get_ex(result, "success", &success) &&
				!json_object_get_boolean(success)) {
			ok = false;
			if (error && !*error && json_object_object_get_ex(result, "error", &err)) {
				*error = g_strdup(json_object_get_string(err));
			}
		}
	}
	json_object_put(obj);
	if (!ok && error && !*error) {
		*error = g_strdup("command failed");
	}
	return ok;
}

char *tw_ipc_state(const char *key) {
	char *reply = tw_ipc_request(IPC_GET_TILEWIN, "");
	if (!reply) {
		return NULL;
	}
	char *value = NULL;
	json_object *obj = json_tokener_parse(reply);
	g_free(reply);
	json_object *field;
	if (obj && json_object_object_get_ex(obj, key, &field) && field) {
		value = g_strdup(json_object_get_string(field));
	}
	json_object_put(obj);
	return value;
}

static void screen_free(gpointer data) {
	struct tw_screen *screen = data;
	g_free(screen->name);
	g_free(screen->id);
	g_free(screen->label);
	g_free(screen);
}

static const char *field(json_object *obj, const char *key) {
	json_object *value;
	const char *s = json_object_object_get_ex(obj, key, &value) && value ?
		json_object_get_string(value) : NULL;
	return s && *s ? s : "Unknown";
}

GPtrArray *tw_ipc_screens(void) {
	GPtrArray *screens = g_ptr_array_new_with_free_func(screen_free);
	char *reply = tw_ipc_request(IPC_GET_OUTPUTS, "");
	json_object *obj = reply ? json_tokener_parse(reply) : NULL;
	g_free(reply);
	int n = obj && json_object_is_type(obj, json_type_array) ?
		(int)json_object_array_length(obj) : 0;
	for (int i = 0; i < n; i++) {
		json_object *o = json_object_array_get_idx(obj, i), *active;
		if (!json_object_object_get_ex(o, "active", &active) ||
				!json_object_get_boolean(active)) {
			continue;
		}
		struct tw_screen *screen = g_new0(struct tw_screen, 1);
		screen->name = g_strdup(field(o, "name"));
		char *id = g_strdup_printf("%s %s %s", field(o, "make"), field(o, "model"),
			field(o, "serial"));
		// screens that do not say what they are go by their connector
		screen->id = strcmp(id, "Unknown Unknown Unknown") == 0 ? g_strdup(screen->name) : id;
		if (screen->id != id) {
			g_free(id);
		}
		const char *model = field(o, "model");
		screen->label = g_strdup_printf("%u: %s (%s)", screens->len + 1,
			strcmp(model, "Unknown") != 0 ? model : screen->name, screen->name);
		g_ptr_array_add(screens, screen);
	}
	json_object_put(obj);
	return screens;
}

static void open_app_free(gpointer data) {
	struct tw_open_app *app = data;
	g_free(app->id);
	g_free(app->title);
	g_free(app);
}

static void collect_apps(json_object *node, GPtrArray *apps) {
	json_object *value;
	const char *id = NULL;
	bool x11 = false;
	if (json_object_object_get_ex(node, "app_id", &value) && value) {
		id = json_object_get_string(value);
	}
	if ((!id || !*id) && json_object_object_get_ex(node, "window_properties", &value)) {
		json_object *cls;
		if (json_object_object_get_ex(value, "class", &cls) && cls) {
			id = json_object_get_string(cls);
			x11 = true;
		}
	}
	if (id && *id) {
		bool known = false;
		for (guint i = 0; i < apps->len && !known; i++) {
			known = strcmp(((struct tw_open_app *)apps->pdata[i])->id, id) == 0;
		}
		if (!known) {
			struct tw_open_app *app = g_new0(struct tw_open_app, 1);
			app->id = g_strdup(id);
			const char *title = json_object_object_get_ex(node, "name", &value) && value ?
				json_object_get_string(value) : NULL;
			app->title = g_strdup(title && *title ? title : id);
			app->x11 = x11;
			g_ptr_array_add(apps, app);
		}
	}
	const char *lists[] = { "nodes", "floating_nodes" };
	for (size_t l = 0; l < G_N_ELEMENTS(lists); l++) {
		json_object *children;
		if (json_object_object_get_ex(node, lists[l], &children) &&
				json_object_is_type(children, json_type_array)) {
			for (size_t i = 0; i < json_object_array_length(children); i++) {
				collect_apps(json_object_array_get_idx(children, i), apps);
			}
		}
	}
}

static gint open_app_cmp(gconstpointer a, gconstpointer b) {
	const struct tw_open_app *x = *(struct tw_open_app **)a, *y = *(struct tw_open_app **)b;
	return g_utf8_collate(x->title, y->title);
}

GPtrArray *tw_ipc_open_apps(void) {
	GPtrArray *apps = g_ptr_array_new_with_free_func(open_app_free);
	char *reply = tw_ipc_request(IPC_GET_TREE, "");
	json_object *tree = reply ? json_tokener_parse(reply) : NULL;
	g_free(reply);
	if (tree) {
		collect_apps(tree, apps);
		json_object_put(tree);
	}
	g_ptr_array_sort(apps, open_app_cmp);
	return apps;
}
