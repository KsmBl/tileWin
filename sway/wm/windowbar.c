#define _GNU_SOURCE
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "list.h"
#include "log.h"
#include "sway/config.h"
#include "sway/desktop/transaction.h"
#include "sway/ipc-server.h"
#include "sway/tilewin.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "sway/tree/view.h"
#include "sway/xdg_decoration.h"
#include "tw_paths.h"

/*
 * The tileWin window bar for apps that draw their own (client-side
 * decorations, as AyuGram, Telegram or GTK's header bars): "window_bar
 * tilewin|app|toggle" on a window (the taskbar's window menu, "Use the tileWin
 * window bar") puts its app_id on ~/.config/tileWin/window-bar, one a line, or
 * takes it off. The windows of an app on it are told to leave their frame to
 * the compositor (xdg-decoration) and get tileWin's title bar and borders,
 * floating or not, the ones open now and every one after. An app that draws
 * its own frame whatever it is told shows both: taking it off the list again
 * gives it back its own.
 */

static struct {
	list_t *ids;
	struct timespec mtime;
	bool read;
} wb;

static char *list_path(void) {
	char *dir = tw_config_dir();
	char *path = NULL;
	if (dir && asprintf(&path, "%s/window-bar", dir) < 0) {
		path = NULL;
	}
	free(dir);
	return path;
}

static void free_ids(void) {
	if (wb.ids) {
		list_free_items_and_destroy(wb.ids);
		wb.ids = NULL;
	}
}

/* The list, read again when the file changed (or was edited by hand). */
static list_t *ids(void) {
	char *path = list_path();
	struct stat st;
	bool exists = path && stat(path, &st) == 0;
	if (wb.read && (exists ? st.st_mtim.tv_sec == wb.mtime.tv_sec &&
			st.st_mtim.tv_nsec == wb.mtime.tv_nsec : !wb.ids->length)) {
		free(path);
		return wb.ids;
	}
	free_ids();
	wb.ids = create_list();
	wb.read = true;
	wb.mtime = exists ? st.st_mtim : (struct timespec){0};
	FILE *f = exists ? fopen(path, "r") : NULL;
	free(path);
	char line[512];
	while (f && fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = '\0';
		char *id = line;
		while (isspace((unsigned char)*id)) {
			id++;
		}
		char *end = id + strlen(id);
		while (end > id && isspace((unsigned char)end[-1])) {
			*--end = '\0';
		}
		if (*id && *id != '#') {
			list_add(wb.ids, strdup(id));
		}
	}
	if (f) {
		fclose(f);
	}
	return wb.ids;
}

static int find(list_t *list, const char *id) {
	for (int i = 0; list && i < list->length; i++) {
		if (strcmp(list->items[i], id) == 0) {
			return i;
		}
	}
	return -1;
}

static const char *app_of(struct sway_view *view) {
	const char *id = view ? view_get_app_id(view) : NULL;
	if (!id || !*id) {
		id = view ? view_get_class(view) : NULL; // an X11 app
	}
	return id && *id ? id : NULL;
}

bool tw_windowbar_forced(struct sway_view *view) {
	const char *id = app_of(view);
	return id && find(ids(), id) >= 0;
}

static bool write_ids(list_t *list) {
	char *path = list_path();
	if (!path) {
		return false;
	}
	char *dir = strdup(path);
	char *slash = strrchr(dir, '/');
	if (slash) {
		*slash = '\0';
		mkdir(dir, 0755);
	}
	free(dir);
	char *tmp = NULL;
	if (asprintf(&tmp, "%s.new", path) < 0) {
		free(path);
		return false;
	}
	FILE *f = fopen(tmp, "w");
	bool ok = f != NULL;
	if (f) {
		fprintf(f, "# apps that get the tileWin window bar instead of their own, an app_id a line\n");
		for (int i = 0; i < list->length; i++) {
			fprintf(f, "%s\n", (char *)list->items[i]);
		}
		ok = fclose(f) == 0 && rename(tmp, path) == 0;
	}
	free(tmp);
	free(path);
	wb.read = false; // read again, with the new mtime
	return ok;
}

/* What the window gets now: tileWin's frame, or its own if it asks for it. */
static void apply(struct sway_container *con, void *data) {
	const char *id = data;
	struct sway_view *view = con->view;
	const char *app = app_of(view);
	if (!app || strcmp(app, id) != 0 || !view->wants_csd) {
		return;
	}
	if (tw_windowbar_forced(view)) {
		view_update_csd_from_client(view, true); // forced: tileWin's
	} else {
		view_set_csd_from_server(view, true); // given back its own
		view_update_csd_from_client(view, true);
	}
	if (con->pending.border == B_CSD && !view->using_csd) {
		con->pending.border = con->saved_border != B_CSD ?
			con->saved_border : config->floating_border;
	}
	tw_container_update_deco_state(con);
	arrange_container(con);
	ipc_event_window(con, "decoration");
}

bool tw_windowbar_set(struct sway_view *view, int want, char **error) {
	const char *app = app_of(view);
	if (!app) {
		*error = strdup("The window has no app_id to remember");
		return false;
	}
	char *id = strdup(app);
	list_t *list = create_list();
	list_t *now = ids();
	for (int i = 0; i < now->length; i++) {
		list_add(list, strdup(now->items[i]));
	}
	int at = find(list, id);
	bool on = want < 0 ? at < 0 : want > 0;
	if (on && at < 0) {
		list_add(list, strdup(id));
	} else if (!on && at >= 0) {
		free(list->items[at]);
		list_del(list, at);
	}
	bool ok = write_ids(list);
	list_free_items_and_destroy(list);
	if (!ok) {
		*error = strdup("Could not write ~/.config/tileWin/window-bar");
		free(id);
		return false;
	}
	root_for_each_container(apply, id);
	free(id);
	transaction_commit_dirty();
	return true;
}
