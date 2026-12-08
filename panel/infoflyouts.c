#define _GNU_SOURCE
#include "tw_claude_usage.h"
#include "claudecharts.h"
#include "tw_kernel_auto.h"
#include "tw_ports.h"
#include "portguard.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <glib.h>
#include <ifaddrs.h>
#include <json.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include "keyboards.h"
#include "draw.h"
#include "flyout.h"
#include "ipc.h"
#include "popup.h"
#include "stringop.h"
#include "tw_disks.h"
#include "tw_netusage.h"
#include "tw_paths.h"

/*
 * The flyouts of the widgets that had none: a click on the disk lamp, the GPU,
 * network usage, disk space, power draw, keyboard layout, window title, git
 * and script widgets opens one. They share one shape, like the CPU and memory
 * flyouts: a headline with the reading, the last minute as a chart where that
 * means something, a list of rows (some of which can be clicked) and links at
 * the bottom. Each widget type only says where its figures come from.
 *
 * Nothing runs while no flyout is open, but for the widgets whose flyout has
 * a chart (disk activity, GPU, network usage, power draw): those keep reading
 * in the background, as long as the widget is on the taskbar, so the chart
 * shows the last minute the moment it opens rather than starting empty. An
 * open flyout reads its figures again every second or so.
 */

#define WIDTH 360
#define PAD 16
#define HEADER 66
#define GRAPH 112
#define ROWS_TITLE 30
#define ROW 28
#define BAR_ROW 36
#define FOOTER 44
#define HISTORY 60
#define MAX_ROWS 256 // more than there is room for scroll
#define MAX_ACTIONS 3

enum info_hotspot {
	HS_ROW = 1,
	HS_ACTION,
	HS_SCROLLBAR,
};

struct info_flyout;

struct info_row {
	char label[128], value[96];
	double bar;    // 0 to 1, below 0 for none
	bool full_is_bad; // the bar turns red when nearly full (disk space, video memory)
	char *command; // run when the row is clicked, NULL when it cannot be
	bool marked;   // the one in use, e.g. the active keyboard layout
	bool heading;  // names the rows below it
	// a word in a pill at the right end, in a color of its kind (the ports' scopes)
	char badge[16];
	enum { BADGE_NONE, BADGE_GOOD, BADGE_WARN, BADGE_BAD } badge_kind;
	// a click opens a menu the source makes from this (source->row_menu), "" for none
	char menu_key[96];
	int pick; // above 0: a click hands it to source->row_pick, the flyout stays open
};

struct info_action {
	char label[48];
	char *command;
	void (*run)(struct info_flyout *f);
};

struct info_source {
	const char *type;
	int interval_ms; // how often the figures are read again, 0 for never
	void (*sample)(struct info_flyout *f);
	void (*free_state)(void *state);
	int width; // of the flyout, 0 for WIDTH
	// the menu of a row with a menu_key, made when it is clicked (menu_items_free)
	list_t *(*row_menu)(struct info_flyout *f, const struct info_row *row);
	// drawings of its own under the headline (the Claude Code charts): how high, and how
	int (*extra_height)(struct info_flyout *f);
	void (*draw_extra)(struct info_flyout *f, cairo_t *cr, const struct fly_style *st,
		struct pbox box);
	void (*row_pick)(struct info_flyout *f, const struct info_row *row);
	// the wheel over its drawings: true when they took it (the charts go back in time)
	bool (*extra_axis)(struct info_flyout *f, double x, double y, int direction);
};

struct info_flyout {
	struct panel *panel;
	struct popup *popup;
	struct popup_anchor anchor;
	struct widget *widget;
	const struct info_source *source;
	double px, py;
	bool inside;

	char big[32], title[160], subtitle[200];
	bool graph, two_series;
	double history[2][HISTORY];
	int history_len;
	double graph_max; // 0 scales to the highest reading
	// what the values of the chart are, for the labels of its scale
	enum { AXIS_PLAIN, AXIS_PERCENT, AXIS_RATE, AXIS_WATTS } axis;
	char graph_note[64], series_names[2][24];

	char rows_title[64];
	struct info_row rows[MAX_ROWS];
	int row_count;
	struct info_action actions[MAX_ACTIONS];
	int action_count;
	int scroll;            // the first row shown, when there are more than there is room for
	bool dragging;         // the thumb of the scrollbar is held
	struct pbox scroll_track;

	struct loop_timer *tick;
	void *state;
};

static struct info_flyout *current;
static list_t *recorders; // struct info_flyout *: kept reading while closed, one a widget

/* Whether the flyout still exists: open, or recording in the background. */
static bool alive(struct info_flyout *f) {
	if (f == current) {
		return true;
	}
	for (int i = 0; recorders && i < recorders->length; i++) {
		if (recorders->items[i] == f) {
			return true;
		}
	}
	return false;
}

static struct info_flyout *recorder_of(struct widget *w) {
	for (int i = 0; recorders && i < recorders->length; i++) {
		struct info_flyout *f = recorders->items[i];
		if (f->widget == w) {
			return f;
		}
	}
	return NULL;
}

static void refill(struct info_flyout *f);

/* ---------- filling one in ---------- */

static void clear_content(struct info_flyout *f) {
	for (int i = 0; i < f->row_count; i++) {
		free(f->rows[i].command);
	}
	for (int i = 0; i < f->action_count; i++) {
		free(f->actions[i].command);
	}
	f->row_count = f->action_count = 0;
	f->big[0] = f->title[0] = f->subtitle[0] = f->rows_title[0] = '\0';
}

static struct info_row *add_row(struct info_flyout *f, const char *label, const char *value) {
	if (f->row_count == MAX_ROWS) {
		return NULL;
	}
	struct info_row *row = &f->rows[f->row_count++];
	memset(row, 0, sizeof(*row));
	// cut to the room of a row, as the drawing would cut them anyway
	snprintf(row->label, sizeof(row->label), "%.*s", (int)sizeof(row->label) - 1,
		label ? label : "");
	snprintf(row->value, sizeof(row->value), "%.*s", (int)sizeof(row->value) - 1,
		value ? value : "");
	row->bar = -1;
	return row;
}

static void add_heading(struct info_flyout *f, const char *text) {
	struct info_row *row = add_row(f, text, NULL);
	if (row) {
		row->heading = true;
	}
}

static void add_action(struct info_flyout *f, const char *label, const char *command,
		void (*run)(struct info_flyout *f)) {
	if (f->action_count == MAX_ACTIONS) {
		return;
	}
	struct info_action *a = &f->actions[f->action_count++];
	snprintf(a->label, sizeof(a->label), "%s", label);
	a->command = command ? strdup(command) : NULL;
	a->run = run;
}

static void push_history(struct info_flyout *f, double first, double second) {
	if (f->history_len == HISTORY) {
		memmove(f->history[0], f->history[0] + 1, (HISTORY - 1) * sizeof(double));
		memmove(f->history[1], f->history[1] + 1, (HISTORY - 1) * sizeof(double));
		f->history_len--;
	}
	f->history[0][f->history_len] = first;
	f->history[1][f->history_len] = second;
	f->history_len++;
}

static void format_bytes(char *out, size_t size, double bytes) {
	static const char *const units[] = { "B", "kB", "MB", "GB", "TB" };
	int unit = 0;
	while (bytes >= 1000 && unit < 4) {
		bytes /= 1000;
		unit++;
	}
	snprintf(out, size, unit == 0 || bytes >= 100 ? "%.0f %s" : "%.1f %s", bytes, units[unit]);
}

static void format_rate(char *out, size_t size, double bytes_per_second) {
	char amount[16]; // "999.9 MB" and the like
	format_bytes(amount, sizeof(amount), bytes_per_second);
	snprintf(out, size, "%s/s", amount);
}

static bool read_line(const char *path, char *out, size_t size) {
	FILE *file = fopen(path, "r");
	if (!file) {
		return false;
	}
	bool ok = fgets(out, size, file) != NULL;
	fclose(file);
	if (ok) {
		out[strcspn(out, "\n")] = '\0';
	}
	return ok;
}

static long long read_number(const char *path, long long fallback) {
	char line[64];
	return read_line(path, line, sizeof(line)) ? atoll(line) : fallback;
}

static double seconds_now(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

/* ---------- disk activity ---------- */

#define DISK_MAX 16

struct disk_state {
	int count;
	struct {
		char name[32], label[128];
		unsigned long long read, written; // sectors at the last reading
		double read_rate, write_rate;     // bytes per second
	} disks[DISK_MAX];
	double sampled;
};

static void disk_sample(struct info_flyout *f) {
	struct disk_state *s = f->state;
	if (!s) {
		s = f->state = calloc(1, sizeof(*s));
		struct tw_disk *disks;
		size_t count = tw_disks_list(TW_BLOCK_DIR, &disks);
		for (size_t i = 0; i < count && s->count < DISK_MAX; i++) {
			snprintf(s->disks[s->count].name, sizeof(s->disks[0].name), "%s", disks[i].name);
			char *label = tw_disk_label(&disks[i]);
			snprintf(s->disks[s->count].label, sizeof(s->disks[0].label), "%s", label);
			free(label);
			s->count++;
		}
		tw_disks_free(disks, count);
	}
	double now = seconds_now(), elapsed = s->sampled > 0 ? now - s->sampled : 0;
	FILE *file = fopen("/proc/diskstats", "r");
	char line[512];
	unsigned long long total_read = 0, total_written = 0;
	while (file && fgets(line, sizeof(line), file)) {
		char name[32];
		unsigned long long v[7];
		if (sscanf(line, "%*u %*u %31s %llu %llu %llu %llu %llu %llu %llu", name, &v[0], &v[1],
				&v[2], &v[3], &v[4], &v[5], &v[6]) != 8) {
			continue;
		}
		for (int i = 0; i < s->count; i++) {
			if (strcmp(s->disks[i].name, name) != 0) {
				continue;
			}
			unsigned long long read = v[2], written = v[6];
			if (elapsed > 0) {
				s->disks[i].read_rate = (read - s->disks[i].read) * 512.0 / elapsed;
				s->disks[i].write_rate = (written - s->disks[i].written) * 512.0 / elapsed;
			}
			s->disks[i].read = read;
			s->disks[i].written = written;
			total_read += read;
			total_written += written;
		}
	}
	if (file) {
		fclose(file);
	}
	s->sampled = now;

	double reading = 0, writing = 0;
	for (int i = 0; i < s->count; i++) {
		reading += s->disks[i].read_rate;
		writing += s->disks[i].write_rate;
	}
	push_history(f, reading, writing);
	char read_text[32], write_text[32], text[96];
	format_rate(read_text, sizeof(read_text), reading);
	format_rate(write_text, sizeof(write_text), writing);
	format_rate(f->big, sizeof(f->big), reading + writing);
	snprintf(f->title, sizeof(f->title), "Disk activity");
	snprintf(f->subtitle, sizeof(f->subtitle), "Reading %s, writing %s", read_text, write_text);
	f->graph = f->two_series = true;
	snprintf(f->graph_note, sizeof(f->graph_note), "60 seconds");
	f->axis = AXIS_RATE;
	snprintf(f->series_names[0], sizeof(f->series_names[0]), "Read");
	snprintf(f->series_names[1], sizeof(f->series_names[1]), "Written");
	snprintf(f->rows_title, sizeof(f->rows_title), "Disks");
	for (int i = 0; i < s->count; i++) {
		format_rate(read_text, sizeof(read_text), s->disks[i].read_rate);
		format_rate(write_text, sizeof(write_text), s->disks[i].write_rate);
		snprintf(text, sizeof(text), "↓ %s  ↑ %s", read_text, write_text);
		add_row(f, s->disks[i].label, text);
	}
	if (s->count == 0) {
		add_row(f, "No disk found", NULL);
	}
	format_bytes(read_text, sizeof(read_text), total_read * 512.0);
	format_bytes(write_text, sizeof(write_text), total_written * 512.0);
	snprintf(text, sizeof(text), "%s read, %s written", read_text, write_text);
	add_row(f, "Since the computer started", text);
	add_action(f, "Open Task Manager", "exec $taskmanager", NULL);
}

/* ---------- graphics card ---------- */

struct gpu_state {
	char card[256]; // /sys/class/drm/cardN/device, empty when none reports
	char nvidia[256]; // the last answer of nvidia-smi
	struct proc *proc;
};

static void gpu_find(struct info_flyout *f, struct gpu_state *s) {
	const char *wanted = widget_conf(f->widget, "device", NULL);
	DIR *dir = opendir("/sys/class/drm");
	struct dirent *entry;
	while (dir && (entry = readdir(dir))) {
		if (strncmp(entry->d_name, "card", 4) != 0 || strchr(entry->d_name, '-') ||
				(wanted && strcmp(entry->d_name, wanted) != 0)) {
			continue;
		}
		char path[256];
		snprintf(path, sizeof(path), "/sys/class/drm/%.200s/device", entry->d_name);
		char probe[320];
		snprintf(probe, sizeof(probe), "%s/gpu_busy_percent", path);
		bool reports = access(probe, R_OK) == 0;
		snprintf(probe, sizeof(probe), "/sys/class/drm/%s/gt_cur_freq_mhz", entry->d_name);
		reports = reports || access(probe, R_OK) == 0;
		if (reports || (wanted && !s->card[0])) {
			snprintf(s->card, sizeof(s->card), "%s", path);
			if (reports) {
				break;
			}
		}
	}
	if (dir) {
		closedir(dir);
	}
}

static void gpu_nvidia_done(void *data, const char *output) {
	struct info_flyout *f = data;
	if (!alive(f) || !f->state) {
		return;
	}
	struct gpu_state *s = f->state;
	s->proc = NULL;
	snprintf(s->nvidia, sizeof(s->nvidia), "%s", output ? output : "");
}

/* The first file of the card's hwmon folder with that name. */
static long long gpu_hwmon(struct gpu_state *s, const char *file) {
	char path[320];
	snprintf(path, sizeof(path), "%s/hwmon", s->card);
	DIR *dir = opendir(path);
	struct dirent *entry;
	long long value = -1;
	while (dir && value < 0 && (entry = readdir(dir))) {
		if (entry->d_name[0] != '.') {
			char full[600];
			snprintf(full, sizeof(full), "%s/%s/%s", path, entry->d_name, file);
			value = read_number(full, -1);
		}
	}
	if (dir) {
		closedir(dir);
	}
	return value;
}

static void gpu_sample(struct info_flyout *f) {
	struct gpu_state *s = f->state;
	if (!s) {
		s = f->state = calloc(1, sizeof(*s));
		gpu_find(f, s);
	}
	char path[400], text[96], line[256];
	int usage = -1;
	snprintf(f->title, sizeof(f->title), "Graphics card");
	f->graph = true;
	f->graph_max = 100;
	f->axis = AXIS_PERCENT;
	snprintf(f->graph_note, sizeof(f->graph_note), "60 seconds");
	if (s->card[0]) {
		snprintf(path, sizeof(path), "%s/gpu_busy_percent", s->card);
		usage = (int)read_number(path, -1);
		char driver[256] = "";
		snprintf(path, sizeof(path), "%s/driver", s->card);
		ssize_t n = readlink(path, driver, sizeof(driver) - 1);
		driver[n > 0 ? n : 0] = '\0';
		const char *slash = strrchr(driver, '/');
		char vendor[16] = "", device[16] = "";
		snprintf(path, sizeof(path), "%s/vendor", s->card);
		read_line(path, vendor, sizeof(vendor));
		snprintf(path, sizeof(path), "%s/device", s->card);
		read_line(path, device, sizeof(device));
		snprintf(f->subtitle, sizeof(f->subtitle), "%s · %s:%s", slash ? slash + 1 : "card",
			vendor[0] ? vendor + 2 : "?", device[0] ? device + 2 : "?");
		snprintf(path, sizeof(path), "%s/mem_info_vram_used", s->card);
		long long used = read_number(path, -1);
		snprintf(path, sizeof(path), "%s/mem_info_vram_total", s->card);
		long long total = read_number(path, -1);
		if (used >= 0 && total > 0) {
			char a[32], b[32];
			format_bytes(a, sizeof(a), used);
			format_bytes(b, sizeof(b), total);
			snprintf(text, sizeof(text), "%s of %s", a, b);
			struct info_row *row = add_row(f, "Video memory", text);
			if (row) {
				row->bar = (double)used / total;
				row->full_is_bad = true;
			}
		}
		long long temp = gpu_hwmon(s, "temp1_input");
		if (temp > 0) {
			snprintf(text, sizeof(text), "%.0f °C", temp / 1000.0);
			add_row(f, "Temperature", text);
		}
		long long power = gpu_hwmon(s, "power1_average");
		if (power < 0) {
			power = gpu_hwmon(s, "power1_input");
		}
		if (power > 0) {
			snprintf(text, sizeof(text), "%.1f W", power / 1e6);
			add_row(f, "Power", text);
		}
		// Intel reports its clock instead of a load
		const char *card_dir = s->card;
		char gt[400];
		snprintf(gt, sizeof(gt), "%s/../gt_cur_freq_mhz", card_dir);
		long long freq = read_number(gt, -1);
		if (freq < 0) {
			char base[256];
			snprintf(base, sizeof(base), "%s", card_dir);
			char *dev = strrchr(base, '/');
			if (dev) {
				*dev = '\0';
			}
			snprintf(gt, sizeof(gt), "%s/gt_cur_freq_mhz", base);
			freq = read_number(gt, -1);
			snprintf(gt, sizeof(gt), "%s/gt_max_freq_mhz", base);
		} else {
			snprintf(gt, sizeof(gt), "%s/../gt_max_freq_mhz", card_dir);
		}
		long long max = read_number(gt, -1);
		if (freq > 0) {
			snprintf(text, sizeof(text), max > 0 ? "%lld of %lld MHz" : "%lld MHz", freq, max);
			add_row(f, "Clock", text);
			if (usage < 0 && max > 0) {
				usage = (int)(freq * 100 / max);
			}
		}
	}
	if (usage < 0 && tw_in_path("nvidia-smi")) {
		// cards that tell /sys nothing: ask their tool, in the background
		if (!s->proc) {
			s->proc = proc_run(f->panel, "nvidia-smi --query-gpu=name,utilization.gpu,"
				"memory.used,memory.total,temperature.gpu,power.draw --format=csv,noheader,nounits",
				false, NULL, gpu_nvidia_done, f);
		}
		char name[128];
		double load, mem_used, mem_total, temp, watts;
		snprintf(line, sizeof(line), "%s", s->nvidia);
		if (sscanf(line, "%127[^,], %lf, %lf, %lf, %lf, %lf", name, &load, &mem_used, &mem_total,
				&temp, &watts) >= 4) {
			usage = (int)load;
			snprintf(f->subtitle, sizeof(f->subtitle), "%s", name);
			snprintf(text, sizeof(text), "%.0f of %.0f MiB", mem_used, mem_total);
			struct info_row *row = add_row(f, "Video memory", text);
			if (row && mem_total > 0) {
				row->bar = mem_used / mem_total;
				row->full_is_bad = true;
			}
			snprintf(text, sizeof(text), "%.0f °C", temp);
			add_row(f, "Temperature", text);
			snprintf(text, sizeof(text), "%.1f W", watts);
			add_row(f, "Power", text);
		}
	}
	if (usage >= 0) {
		snprintf(f->big, sizeof(f->big), "%d%%", usage);
		push_history(f, usage, 0);
	} else {
		snprintf(f->big, sizeof(f->big), "–");
		if (!f->subtitle[0]) {
			snprintf(f->subtitle, sizeof(f->subtitle), "No card reports its load");
		}
		f->graph = false;
	}
	add_action(f, "Open Task Manager", "exec $taskmanager", NULL);
}

static void gpu_free(void *data) {
	struct gpu_state *s = data;
	if (s->proc) {
		proc_cancel(s->proc);
	}
	free(s);
}

/* ---------- network usage ---------- */

#define NET_MAX 12

struct net_state {
	int count;
	struct {
		char name[IF_NAMESIZE + 1];
		unsigned long long rx, tx;
		double down, up;
	} ifaces[NET_MAX];
	double sampled;
	struct tw_net_ledger ledger; // what went in and out since the machine came up
	char *ledger_path;
	double ledger_saved;
};

static void net_save(struct net_state *s) {
	tw_net_ledger_save(&s->ledger, s->ledger_path);
	s->ledger_saved = seconds_now();
}

static void net_free(void *state) {
	struct net_state *s = state;
	net_save(s);
	free(s->ledger_path);
	free(s);
}

static void net_address(const char *iface, char *out, size_t size) {
	out[0] = '\0';
	struct ifaddrs *list;
	if (getifaddrs(&list) != 0) {
		return;
	}
	for (struct ifaddrs *a = list; a; a = a->ifa_next) {
		if (a->ifa_addr && a->ifa_addr->sa_family == AF_INET && strcmp(a->ifa_name, iface) == 0) {
			inet_ntop(AF_INET, &((struct sockaddr_in *)a->ifa_addr)->sin_addr, out, size);
			break;
		}
	}
	freeifaddrs(list);
}

static void net_sample(struct info_flyout *f) {
	struct net_state *s = f->state;
	if (!s) {
		s = f->state = calloc(1, sizeof(*s));
		char *boot_id = tw_read_first_line(TW_BOOT_ID_FILE);
		s->ledger_path = tw_net_ledger_path();
		tw_net_ledger_load(&s->ledger, s->ledger_path, boot_id);
		free(boot_id);
	}
	double now = seconds_now(), elapsed = s->sampled > 0 ? now - s->sampled : 0;
	DIR *dir = opendir("/sys/class/net");
	struct dirent *entry;
	double down = 0, up = 0;
	while (dir && (entry = readdir(dir))) {
		if (entry->d_name[0] == '.' || strcmp(entry->d_name, "lo") == 0) {
			continue;
		}
		char path[512], state[32] = "";
		snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", entry->d_name);
		read_line(path, state, sizeof(state));
		if (strcmp(state, "up") != 0 && strcmp(state, "unknown") != 0) {
			continue;
		}
		snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/rx_bytes", entry->d_name);
		unsigned long long rx = read_number(path, 0);
		snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/tx_bytes", entry->d_name);
		unsigned long long tx = read_number(path, 0);
		int index = -1;
		for (int i = 0; i < s->count; i++) {
			if (strcmp(s->ifaces[i].name, entry->d_name) == 0) {
				index = i;
			}
		}
		if (index < 0 && s->count < NET_MAX) {
			index = s->count++;
			snprintf(s->ifaces[index].name, sizeof(s->ifaces[index].name), "%.*s", IF_NAMESIZE,
				entry->d_name);
			s->ifaces[index].rx = rx;
			s->ifaces[index].tx = tx;
		}
		if (index < 0) {
			continue;
		}
		if (elapsed > 0) {
			s->ifaces[index].down = rx >= s->ifaces[index].rx ?
				(rx - s->ifaces[index].rx) / elapsed : 0;
			s->ifaces[index].up = tx >= s->ifaces[index].tx ?
				(tx - s->ifaces[index].tx) / elapsed : 0;
		}
		s->ifaces[index].rx = rx;
		s->ifaces[index].tx = tx;
		down += s->ifaces[index].down;
		up += s->ifaces[index].up;
	}
	if (dir) {
		closedir(dir);
	}
	s->sampled = now;
	// every interface, also those down now: their counters still hold this boot's traffic
	tw_net_ledger_scan(&s->ledger, TW_NET_DIR);
	if (now - s->ledger_saved >= 60) {
		net_save(s); // a restarted panel picks it up from here
	}
	unsigned long long all_rx, all_tx;
	tw_net_ledger_totals(&s->ledger, &all_rx, &all_tx);
	push_history(f, down, up);

	char down_text[32], up_text[32], text[128], address[INET_ADDRSTRLEN];
	format_rate(down_text, sizeof(down_text), down);
	format_rate(up_text, sizeof(up_text), up);
	snprintf(f->big, sizeof(f->big), "↓ %.24s", down_text);
	snprintf(f->title, sizeof(f->title), "Network usage");
	snprintf(f->subtitle, sizeof(f->subtitle), "↑ %s going out", up_text);
	f->graph = f->two_series = true;
	snprintf(f->graph_note, sizeof(f->graph_note), "60 seconds");
	f->axis = AXIS_RATE;
	snprintf(f->series_names[0], sizeof(f->series_names[0]), "Down");
	snprintf(f->series_names[1], sizeof(f->series_names[1]), "Up");
	snprintf(f->rows_title, sizeof(f->rows_title), "Connections");
	for (int i = 0; i < s->count; i++) {
		net_address(s->ifaces[i].name, address, sizeof(address));
		char label[64];
		snprintf(label, sizeof(label), address[0] ? "%s · %s" : "%s", s->ifaces[i].name,
			address);
		format_rate(down_text, sizeof(down_text), s->ifaces[i].down);
		format_rate(up_text, sizeof(up_text), s->ifaces[i].up);
		snprintf(text, sizeof(text), "↓ %s  ↑ %s", down_text, up_text);
		add_row(f, label, text);
	}
	if (s->count == 0) {
		add_row(f, "Not connected", NULL);
	}
	format_bytes(down_text, sizeof(down_text), all_rx);
	format_bytes(up_text, sizeof(up_text), all_tx);
	snprintf(text, sizeof(text), "%s in, %s out", down_text, up_text);
	add_row(f, "Since the system started", text);
	add_action(f, "Network settings", TW_NETWORK_SETTINGS, NULL);
}

/* ---------- disk space ---------- */

static bool storage_type(const char *type) {
	static const char *const real[] = { "ext2", "ext3", "ext4", "btrfs", "xfs", "f2fs", "vfat",
		"exfat", "ntfs", "ntfs3", "fuseblk", "zfs", "bcachefs", "jfs", "reiserfs" };
	for (size_t i = 0; i < sizeof(real) / sizeof(real[0]); i++) {
		if (strcmp(type, real[i]) == 0) {
			return true;
		}
	}
	return false;
}

/* /proc/mounts writes spaces in paths as \040. */
static void unescape_mount(char *path) {
	char *out = path;
	for (char *in = path; *in; in++) {
		if (in[0] == '\\' && isdigit((unsigned char)in[1]) && isdigit((unsigned char)in[2]) &&
				isdigit((unsigned char)in[3])) {
			*out++ = (char)((in[1] - '0') * 64 + (in[2] - '0') * 8 + (in[3] - '0'));
			in += 3;
		} else {
			*out++ = *in;
		}
	}
	*out = '\0';
}

static void storage_sample(struct info_flyout *f) {
	const char *watched = widget_conf(f->widget, "path", "/");
	FILE *mounts = fopen("/proc/mounts", "r");
	char line[1024], devices[MAX_ROWS][256];
	int device_count = 0;
	snprintf(f->title, sizeof(f->title), "Disk space");
	snprintf(f->rows_title, sizeof(f->rows_title), "Drives");
	while (mounts && fgets(line, sizeof(line), mounts) && f->row_count < MAX_ROWS - 1) {
		char device[256], mount[512], type[64];
		if (sscanf(line, "%255s %511s %63s", device, mount, type) != 3 || !storage_type(type)) {
			continue;
		}
		bool seen = false;
		for (int i = 0; i < device_count && !seen; i++) {
			seen = strcmp(devices[i], device) == 0; // btrfs subvolumes of one drive
		}
		if (seen) {
			continue;
		}
		snprintf(devices[device_count++], sizeof(devices[0]), "%s", device);
		unescape_mount(mount);
		struct statvfs st;
		if (statvfs(mount, &st) != 0 || st.f_blocks == 0) {
			continue;
		}
		double total = (double)st.f_blocks * st.f_frsize;
		double free_space = (double)st.f_bavail * st.f_frsize;
		char free_text[32], total_text[32], value[96];
		format_bytes(free_text, sizeof(free_text), free_space);
		format_bytes(total_text, sizeof(total_text), total);
		snprintf(value, sizeof(value), "%s free of %s", free_text, total_text);
		const char *base = strrchr(device, '/');
		char label[160];
		snprintf(label, sizeof(label), "%.100s · %.50s", mount, base ? base + 1 : device);
		struct info_row *row = add_row(f, label, value);
		row->bar = 1 - free_space / total;
		row->full_is_bad = true;
		char *quoted = g_shell_quote(mount);
		row->command = format_str("exec xdg-open %s", quoted);
		g_free(quoted);
		if (strcmp(mount, watched) == 0) {
			row->marked = true;
			snprintf(f->big, sizeof(f->big), "%.0f%%", row->bar * 100);
			snprintf(f->subtitle, sizeof(f->subtitle), "%.100s: %.90s", mount, value);
		}
	}
	if (mounts) {
		fclose(mounts);
	}
	if (!f->big[0]) {
		struct statvfs st;
		if (statvfs(watched, &st) == 0 && st.f_blocks > 0) {
			snprintf(f->big, sizeof(f->big), "%.0f%%",
				100 - 100.0 * st.f_bavail / st.f_blocks);
			snprintf(f->subtitle, sizeof(f->subtitle), "In use on %s", watched);
		}
	}
	add_action(f, "Open the home folder", "exec xdg-open ~", NULL);
}

/* ---------- power draw ---------- */

struct power_state {
	char battery[256]; // /sys/class/power_supply/BATn, empty when there is none
	long long energy;  // µJ of RAPL at the last reading, for machines without a battery
	double sampled;
};

/*
 * energy_<what> of a battery in µWh; batteries that count charge instead
 * (charge_<what> in µAh) are converted with their design voltage.
 */
static long long battery_energy(const char *battery, const char *what) {
	char path[400];
	snprintf(path, sizeof(path), "%s/energy_%s", battery, what);
	long long energy = read_number(path, -1);
	if (energy >= 0) {
		return energy;
	}
	snprintf(path, sizeof(path), "%s/charge_%s", battery, what);
	long long charge = read_number(path, -1);
	snprintf(path, sizeof(path), "%s/voltage_min_design", battery);
	long long voltage = read_number(path, -1);
	return charge >= 0 && voltage > 0 ? charge * voltage / 1000000 : -1;
}

static void power_sample(struct info_flyout *f) {
	struct power_state *s = f->state;
	if (!s) {
		s = f->state = calloc(1, sizeof(*s));
		const char *wanted = widget_conf(f->widget, "device", NULL);
		DIR *dir = opendir("/sys/class/power_supply");
		struct dirent *entry;
		while (dir && (entry = readdir(dir))) {
			char type[32] = "", path[512];
			snprintf(path, sizeof(path), "/sys/class/power_supply/%s/type", entry->d_name);
			read_line(path, type, sizeof(type));
			if (strcmp(type, "Battery") == 0 && (!wanted || strcmp(wanted, entry->d_name) == 0)) {
				snprintf(s->battery, sizeof(s->battery), "/sys/class/power_supply/%.200s",
					entry->d_name);
				break;
			}
		}
		if (dir) {
			closedir(dir);
		}
	}
	char path[400], text[96];
	double watts = -1;
	snprintf(f->title, sizeof(f->title), "Power draw");
	if (s->battery[0]) {
		snprintf(path, sizeof(path), "%s/power_now", s->battery);
		long long power = read_number(path, -1);
		if (power < 0) {
			snprintf(path, sizeof(path), "%s/current_now", s->battery);
			long long current = read_number(path, -1);
			snprintf(path, sizeof(path), "%s/voltage_now", s->battery);
			long long voltage = read_number(path, -1);
			if (current >= 0 && voltage > 0) {
				power = current * voltage / 1000000;
			}
		}
		if (power >= 0) {
			watts = power / 1e6;
		}
		char status[32] = "";
		snprintf(path, sizeof(path), "%s/status", s->battery);
		read_line(path, status, sizeof(status));
		snprintf(path, sizeof(path), "%s/capacity", s->battery);
		long long capacity = read_number(path, -1);
		if (capacity >= 0) {
			snprintf(text, sizeof(text), "%lld%%", capacity);
			struct info_row *row = add_row(f, "Charge", text);
			row->bar = capacity / 100.0;
		}
		add_row(f, "State", status[0] ? status : "Unknown");
		long long now = battery_energy(s->battery, "now");
		long long full = battery_energy(s->battery, "full");
		long long design = battery_energy(s->battery, "full_design");
		if (now >= 0 && full > 0) {
			snprintf(text, sizeof(text), "%.1f of %.1f Wh", now / 1e6, full / 1e6);
			add_row(f, "Energy", text);
			if (watts > 0.5) {
				double hours = strcmp(status, "Charging") == 0 ? (full - now) / 1e6 / watts :
					now / 1e6 / watts;
				snprintf(text, sizeof(text), "%d h %02d min", (int)hours,
					(int)((hours - (int)hours) * 60));
				add_row(f, strcmp(status, "Charging") == 0 ? "Until full" : "Left", text);
			}
		}
		if (full > 0 && design > 0) {
			snprintf(text, sizeof(text), "%.0f%% of what it held new", 100.0 * full / design);
			add_row(f, "Health", text);
		}
		snprintf(path, sizeof(path), "%s/cycle_count", s->battery);
		long long cycles = read_number(path, -1);
		if (cycles > 0) {
			snprintf(text, sizeof(text), "%lld", cycles);
			add_row(f, "Charge cycles", text);
		}
	}
	if (s->battery[0]) {
		snprintf(f->subtitle, sizeof(f->subtitle), "Drawn from the battery or the charger");
	}
	if (watts <= 0) {
		// no battery to ask, or one that rests on the charger: what the processor
		// package used, from RAPL, where it may be read
		long long energy = read_number("/sys/class/powercap/intel-rapl:0/energy_uj", -1);
		double now = seconds_now();
		if (energy >= 0 && s->energy > 0 && energy >= s->energy && now > s->sampled) {
			watts = (energy - s->energy) / 1e6 / (now - s->sampled);
			snprintf(f->subtitle, sizeof(f->subtitle), "The processor package, measured by RAPL");
		}
		s->energy = energy;
		s->sampled = now;
	}
	if (watts >= 0) {
		snprintf(f->big, sizeof(f->big), "%.1f W", watts);
		push_history(f, watts, 0);
		f->graph = true;
		f->axis = AXIS_WATTS;
		snprintf(f->graph_note, sizeof(f->graph_note), "60 seconds");
	} else {
		snprintf(f->big, sizeof(f->big), "–");
		snprintf(f->subtitle, sizeof(f->subtitle), "This computer does not report it");
	}
	add_action(f, "Power and screen settings", "exec tilewin-settings --page screen", NULL);
}

/* ---------- keyboard layout ---------- */

static void keyboard_sample(struct info_flyout *f) {
	json_object *inputs = ipc_panel_request(f->panel, IPC_GET_INPUTS);
	snprintf(f->title, sizeof(f->title), "Keyboard layout");
	snprintf(f->rows_title, sizeof(f->rows_title), "Pick a layout");
	// the main keyboard: a virtual one types for a tool, always in English
	json_object *input = keyboards_main(inputs), *names, *active;
	if (input && json_object_object_get_ex(input, "xkb_layout_names", &names)) {
		int active_index = json_object_object_get_ex(input, "xkb_active_layout_index", &active) ?
			json_object_get_int(active) : 0;
		for (size_t n = 0; n < json_object_array_length(names); n++) {
			const char *name = json_object_get_string(json_object_array_get_idx(names, n));
			struct info_row *row = add_row(f, name, (int)n == active_index ? "In use" : NULL);
			if (!row) {
				break;
			}
			row->marked = (int)n == active_index;
			row->command = format_str("input type:keyboard xkb_switch_layout %zu", n);
			if (row->marked) {
				snprintf(f->subtitle, sizeof(f->subtitle), "%s", name);
			}
		}
	}
	json_object_put(inputs);
	if (f->row_count == 0) {
		add_row(f, "No keyboard reports its layouts", NULL);
	}
	add_action(f, "Keyboard settings", "exec tilewin-settings --page keyboard", NULL);
}

/* ---------- the focused window ---------- */

static void title_sample(struct info_flyout *f) {
	struct pwindow *win = panel_find_window(f->panel, f->panel->state.focused_window);
	if (!win) {
		snprintf(f->title, sizeof(f->title), "No window has the focus");
		return;
	}
	snprintf(f->title, sizeof(f->title), "%s", win->title && *win->title ? win->title : "Untitled");
	const char *app = win->app_id && *win->app_id ? apps_display_name(win->app_id) : NULL;
	snprintf(f->subtitle, sizeof(f->subtitle), "%s", app ? app : win->app_id ? win->app_id : "");
	char text[64];
	add_row(f, "Desktop", win->workspace);
	add_row(f, "Screen", win->output);
	if (win->pid > 0) {
		snprintf(text, sizeof(text), "%d", win->pid);
		add_row(f, "Process", text);
	}
	add_row(f, "State", win->maximized ? "Maximized" : win->floating ? "A window" : "Tiled");
	char *command = format_str("[con_id=%lld] minimize enable", (long long)win->id);
	add_action(f, "Minimize", command, NULL);
	free(command);
	command = format_str("[con_id=%lld] maximize toggle", (long long)win->id);
	add_action(f, win->maximized ? "Restore" : "Maximize", command, NULL);
	free(command);
	command = format_str("[con_id=%lld] kill", (long long)win->id);
	add_action(f, "Close", command, NULL);
	free(command);
}

/* ---------- script widgets ---------- */

static void custom_again(struct info_flyout *f) {
	custom_run_now(f->widget);
}

static void add_text_rows(struct info_flyout *f, const char *text) {
	char *copy = strdup(text ? text : "");
	char *save = NULL;
	for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		add_row(f, line, NULL);
	}
	free(copy);
}

static void custom_sample(struct info_flyout *f) {
	const char *colon = strchr(f->widget->name, ':');
	snprintf(f->title, sizeof(f->title), "%s", colon ? colon + 1 : f->widget->name);
	const char *command = widget_conf(f->widget, "exec", NULL);
	if (!command) {
		command = widget_conf(f->widget, "exec_listen", "");
	}
	snprintf(f->subtitle, sizeof(f->subtitle), "%s", command);
	snprintf(f->rows_title, sizeof(f->rows_title), "What it said last");
	add_text_rows(f, custom_output(f->widget));
	struct hotspot none = { 0 };
	char *tooltip = f->widget->impl->tooltip ? f->widget->impl->tooltip(f->widget, &none) : NULL;
	if (tooltip && (!custom_output(f->widget) || strcmp(tooltip, custom_output(f->widget)) != 0)) {
		add_text_rows(f, tooltip);
	}
	free(tooltip);
	if (f->row_count == 0) {
		add_row(f, "Nothing yet", NULL);
	}
	add_action(f, "Run it again", NULL, custom_again);
	char *settings = widget_settings_command(f->widget); // this script's own
	add_action(f, "Settings", settings, NULL);
	free(settings);
}

/* ---------- git ---------- */

struct git_state {
	char *log;  // the latest commits, once git has told
	struct proc *proc;
	char *repo; // the repository the log is of
};

static void git_log_done(void *data, const char *output) {
	struct info_flyout *f = data;
	if (!alive(f) || !f->state) {
		return;
	}
	struct git_state *s = f->state;
	s->proc = NULL;
	free(s->log);
	s->log = strdup(output ? output : "");
	refill(f); // everything once more, now with the log
}

static void git_sample(struct info_flyout *f) {
	struct git_state *s = f->state;
	if (!s) {
		s = f->state = calloc(1, sizeof(*s));
	}
	const char *repo = git_widget_repo(f->widget);
	if (!repo) {
		snprintf(f->title, sizeof(f->title), "No repository");
		return;
	}
	struct hotspot none = { 0 };
	char *tooltip = f->widget->impl->tooltip(f->widget, &none);
	// the tooltip says the repository, the branch and then how the work stands
	char *copy = strdup(tooltip ? tooltip : "");
	char *save = NULL;
	int n = 0;
	for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save), n++) {
		if (n == 0) {
			snprintf(f->subtitle, sizeof(f->subtitle), "%s", line);
		} else if (n == 1) {
			snprintf(f->title, sizeof(f->title), "%s", line);
		} else {
			add_row(f, line, NULL);
		}
	}
	free(copy);
	free(tooltip);
	char *quoted = g_shell_quote(repo);
	if ((!s->repo || strcmp(s->repo, repo) != 0) && !s->proc) {
		free(s->repo);
		s->repo = strdup(repo);
		char *command = format_str("git -C %s log -5 --format='%%h %%s' 2>/dev/null", quoted);
		s->proc = proc_run(f->panel, command, false, NULL, git_log_done, f);
		free(command);
	}
	if (s->log && *s->log) {
		add_heading(f, "Latest commits");
		add_text_rows(f, s->log);
	}
	char *command = format_str("exec cd %s && exec $term", quoted);
	add_action(f, "Open a terminal here", command, NULL);
	free(command);
	command = format_str("exec xdg-open %s", quoted);
	add_action(f, "Open the folder", command, NULL);
	free(command);
	g_free(quoted);
}

static void git_free(void *data) {
	struct git_state *s = data;
	if (s->proc) {
		proc_cancel(s->proc);
	}
	free(s->log);
	free(s->repo);
	free(s);
}

/* ---------- Claude Code and Codex usage ---------- */

/* One window: its share with a bar, when it resets and how long it lasts. */
static void claude_window(struct info_flyout *f, const struct tw_claude_window *win,
		long length, const char *name, time_t now) {
	double used = tw_claude_window_now(win, now);
	if (used < 0) {
		return;
	}
	add_heading(f, name);
	char value[128], span[48];
	snprintf(value, sizeof(value), "%.0f%%", used);
	struct info_row *row = add_row(f, "Used", value);
	if (row) {
		row->bar = used / 100.0;
		row->full_is_bad = true;
	}
	if (win->resets_at > now) {
		char when[32];
		struct tm tm;
		localtime_r(&win->resets_at, &tm);
		strftime(when, sizeof(when), win->resets_at - now < 24 * 3600 ? "%H:%M" : "%a %H:%M", &tm);
		tw_claude_format_span(win->resets_at - now, false, span, sizeof(span));
		snprintf(value, sizeof(value), "%s, in %s", when, span);
		add_row(f, "Resets", value);
	} else {
		add_row(f, "Resets", "has reset");
	}
	bool known = false;
	long left = length > 0 ? tw_claude_window_left(win, length, now, &known) : -1;
	if (known) { // (a length of 0: no window of a known length to tell a pace from)
		if (left > 0) {
			tw_claude_format_span(left, false, span, sizeof(span));
			snprintf(value, sizeof(value), "used up in about %s", span);
		} else {
			snprintf(value, sizeof(value), left == 0 ? "used up" : "lasts until it resets");
		}
		add_row(f, "At this pace", value);
	}
}

/*
 * The charts: the last three 5-hour windows side by side, each from its start
 * to its reset, and the week from its start to its reset, with the line of
 * now going across it like the chart of copying files on Windows: what is
 * behind is shaded, the usage drawn up to now, and a dashed line on from
 * there at the pace it was used at, to where the week ends or runs out.
 */

/*
 * What the flyout keeps: the charts of the account it shows and, for a group
 * of Antigravity's models, those of all its groups, a line each.
 */
#define AGY_LINES 6
struct agents_flyout {
	struct claude_charts one; // its back_* and box_* are the flyout's
	struct claude_charts groups[AGY_LINES];
	struct claude_line lines[AGY_LINES];
	char names[AGY_LINES][48];
	int count;
};

static void claude_free(void *state) {
	struct agents_flyout *a = state;
	if (a) {
		free(a->one.points);
		for (int i = 0; i < AGY_LINES; i++) {
			free(a->groups[i].points);
		}
		free(a);
	}
}

/* Antigravity's groups of models, each with readings: the lines of its charts. */
static void load_groups(struct info_flyout *f, struct agents_flyout *a, time_t now) {
	int count = agents_widget_accounts(f->widget);
	a->count = 0;
	for (int i = 0; i < count && a->count < AGY_LINES; i++) {
		struct agents_view o;
		if (!agents_widget_view(f->widget, i, &o) || !o.group || !o.points) {
			continue;
		}
		struct claude_charts *c = &a->groups[a->count];
		claude_charts_set(c, o.points, o.point_count, o.chart_usage, now);
		if (!c->have) {
			continue;
		}
		const char *agent = "Antigravity ";
		snprintf(a->names[a->count], sizeof(a->names[0]), "%s",
			strncmp(o.name, agent, strlen(agent)) == 0 ? o.name + strlen(agent) : o.name);
		a->lines[a->count] = (struct claude_line){ c, a->names[a->count],
			claude_agent_color(o.agent, a->count) };
		a->count++;
	}
}

/* Whether the charts are those of Antigravity's groups, a line each. */
static bool by_groups(const struct agents_flyout *a) {
	return a && a->count > 1;
}

#define CHART_FIVE 96
#define CHART_WEEK 132

/* At the right of a chart's title: how far back it is, or that it goes back. */
static void charts_scroll_hint(cairo_t *cr, const struct fly_style *st, struct pbox box, int y,
		int back, int max) {
	if (max <= 0) {
		return;
	}
	char hint[48];
	if (back > 0) {
		snprintf(hint, sizeof(hint), "%d back · scroll", back);
	} else {
		snprintf(hint, sizeof(hint), "scroll for older");
	}
	pd_text(cr, st->font, hint, box.x, y, box.width, 18, st->dim, PD_RIGHT);
}

static int claude_charts_height(struct info_flyout *f) {
	struct agents_flyout *a = f->state;
	if (by_groups(a)) {
		return 22 + 22 + CHART_FIVE + 8 + 22 + CHART_WEEK + 8; // (a legend of one row)
	}
	return a && a->one.have ? 22 + CHART_FIVE + 8 + 22 + CHART_WEEK + 8 : 0;
}

static void claude_charts_draw(struct info_flyout *f, cairo_t *cr, const struct fly_style *st,
		struct pbox box) {
	struct agents_flyout *a = f->state;
	struct claude_charts *c = a ? &a->one : NULL;
	if (!c || (!c->have && !by_groups(a))) {
		return;
	}
	struct claude_look look = {
		.fg = st->fg, .dim = st->dim, .chart_bg = st->chart_bg, .chart_grid = st->chart_grid,
		.chart_line = st->chart_line, .label_bg = st->dark ? 0x2b2b2bff : 0xffffffff,
		.chart_radius = st->chart_radius, .dark = st->dark, .sunken = st->style == PS_CLASSIC,
		.font = st->font, .bold = st->bold,
	};
	struct claude_hover hover = { f->inside, f->px, f->py };
	int y = box.y + 4;
	// scrolled back: the time it shows; else, when there is more, that it scrolls
	char span[96];
	if (by_groups(a)) {
		// Antigravity's groups of models: a line each, from the start of its window to its reset
		claude_lines_legend(cr, &look, a->lines, a->count, c->now, box.x, y, box.width, true);
		y += 22;
		for (int week = 0; week < 2; week++) {
			int back = week ? c->back_week : c->back_five;
			claude_lines_span(week, CLAUDE_SCALE_RELATIVE, back, c->now, span, sizeof(span));
			pd_text(cr, st->bold, span, box.x, y, box.width, 18, st->fg, PD_LEFT);
			charts_scroll_hint(cr, st, box, y, back, claude_lines_back_max(a->lines, a->count,
				week, CLAUDE_SCALE_RELATIVE, c->now));
			y += 22;
			int height = week ? CHART_WEEK : CHART_FIVE;
			struct pbox *at = week ? &c->box_week : &c->box_five;
			*at = (struct pbox){ box.x, y, box.width, height };
			claude_chart_lines(&hover, a->lines, a->count, week, CLAUDE_SCALE_RELATIVE, back,
				c->now, cr, &look, *at);
			y += height + 8;
		}
		return;
	}
	if (c->back_five > 0) {
		claude_charts_span(c, false, span, sizeof(span));
		pd_text(cr, st->bold, span, box.x, y, box.width, 18, st->fg, PD_LEFT);
	} else {
		pd_text(cr, st->bold, "The last three 5-hour windows", box.x, y, box.width, 18, st->fg,
			PD_LEFT);
	}
	charts_scroll_hint(cr, st, box, y, c->back_five, claude_charts_back_max(c, false));
	y += 22;
	c->box_five = (struct pbox){ box.x, y, box.width, CHART_FIVE };
	claude_chart_five_hours(&hover, c, cr, &look, c->box_five);
	y += CHART_FIVE + 8;
	char title[96] = "This week";
	if (c->back_week > 0) {
		claude_charts_span(c, true, span, sizeof(span));
		snprintf(title, sizeof(title), "The week %s", span);
	} else if (c->seven_day.resets_at > 0) {
		char when[32];
		struct tm tm;
		time_t r = c->seven_day.resets_at;
		localtime_r(&r, &tm);
		strftime(when, sizeof(when), "%a %H:%M", &tm);
		snprintf(title, sizeof(title), "This week, until it resets %s", when);
	}
	pd_text(cr, st->bold, title, box.x, y, box.width, 18, st->fg, PD_LEFT);
	charts_scroll_hint(cr, st, box, y, c->back_week, claude_charts_back_max(c, true));
	y += 22;
	c->box_week = (struct pbox){ box.x, y, box.width, CHART_WEEK };
	claude_chart_week(&hover, c, cr, &look, c->box_week);
}

/*
 * The wheel over a chart: up (or left) to older windows, down (or right) back
 * to newer ones, as far as the history goes.
 */
static bool claude_charts_axis(struct info_flyout *f, double x, double y, int direction) {
	struct agents_flyout *a = f->state;
	struct claude_charts *c = a ? &a->one : NULL;
	if (!c || (!c->have && !by_groups(a))) {
		return false;
	}
	int *back = pbox_contains(&c->box_five, x, y) ? &c->back_five :
		pbox_contains(&c->box_week, x, y) ? &c->back_week : NULL;
	if (!back) {
		return false;
	}
	bool week = back == &c->back_week;
	int max = by_groups(a) ? claude_lines_back_max(a->lines, a->count, week,
		CLAUDE_SCALE_RELATIVE, c->now) : claude_charts_back_max(c, week);
	*back -= direction;
	*back = *back < 0 ? 0 : *back > max ? max : *back;
	return true;
}

/* "12 min ago", "just now". */
static void ago_text(time_t now, time_t at, char *out, size_t size) {
	long ago = (long)(now - at);
	if (ago < 90) {
		snprintf(out, size, "just now");
	} else {
		char span[48];
		tw_claude_format_span(ago, false, span, sizeof(span));
		snprintf(out, size, "%s ago", span);
	}
}

/* "31% · 74%": an account's windows in short, for its row among the accounts. */
static void account_summary(const struct agents_view *v, time_t now, char *out, size_t size) {
	double five = v->usage ? tw_claude_window_now(&v->usage->five_hour, now) : -1;
	double week = v->usage ? tw_claude_window_now(&v->usage->seven_day, now) : -1;
	if (v->connect) {
		snprintf(out, size, "not connected");
	} else if (five >= 0 && week >= 0) {
		snprintf(out, size, "%.0f%% · %.0f%% of the week", five, week);
	} else if (five >= 0 || week >= 0) {
		snprintf(out, size, "%.0f%%%s", five >= 0 ? five : week, five >= 0 ? "" : " of the week");
	} else {
		snprintf(out, size, "nothing known yet");
	}
}

/*
 * The flyout of the AI agent usage widget: the account it shows in full (its
 * big number, the charts of its windows, a row for each limit), the others
 * as rows to switch to; what of it runs here and what came from elsewhere.
 */
static void claude_sample(struct info_flyout *f) {
	int count = agents_widget_accounts(f->widget);
	int current = agents_widget_current(f->widget);
	struct agents_view v = { 0 };
	bool have = agents_widget_view(f->widget, current, &v);
	const struct tw_claude_usage *u = have ? v.usage : NULL;
	time_t now = time(NULL);
	struct agents_flyout *flyout = f->state;
	if (!flyout) {
		flyout = f->state = calloc(1, sizeof(*flyout));
	}
	if (flyout) {
		struct claude_charts *charts = &flyout->one;
		// Claude Code and Codex keep a history; the others' windows have none here
		if (!v.tool && v.points) {
			claude_charts_set(charts, v.points, v.point_count, v.chart_usage, now); // Antigravity's
		} else {
			claude_charts_load(charts, v.tool ? u : NULL, now);
		}
		flyout->count = 0;
		if (have && v.group) {
			load_groups(f, flyout, now); // (all its groups, a line each)
		}
	}
	const char *name = have ? v.name : "AI agents";
	snprintf(f->subtitle, sizeof(f->subtitle), "%s%s%s", name, u && u->account ? " · " : "",
		u && u->account ? u->account : "");
	double five = u ? tw_claude_window_now(&u->five_hour, now) : -1;
	double seven = u ? tw_claude_window_now(&u->seven_day, now) : -1;
	if (!have) {
		snprintf(f->title, sizeof(f->title), "No account to show");
	} else if (v.connect) {
		snprintf(f->title, sizeof(f->title), "Not connected");
	} else if (five < 0 && seven < 0) {
		if (v.allowance && !v.checks) {
			snprintf(f->title, sizeof(f->title), "Its allowance shows when the accounts are asked");
		} else {
			snprintf(f->title, sizeof(f->title), "The limits come with the next answer of %s",
				name);
		}
	} else if (v.allowance) {
		snprintf(f->big, sizeof(f->big), "%.0f%%", five);
		snprintf(f->title, sizeof(f->title), "of its %s", v.allowance);
	} else {
		if (five >= 0) {
			snprintf(f->big, sizeof(f->big), "%.0f%%", five);
		}
		snprintf(f->title, sizeof(f->title), five < 0 ? "of the week" : seven >= 0 ?
			"of the 5-hour limit, %.0f%% of the week" : "of the 5-hour limit", seven);
	}
	// the other accounts: a click shows one of them instead (not in the flyout of one alone)
	if (count > 1 && !agents_widget_alone(f->widget)) {
		add_heading(f, "Accounts");
		for (int i = 0; i < count; i++) {
			struct agents_view o;
			if (!agents_widget_view(f->widget, i, &o)) {
				continue;
			}
			char label[128], value[96];
			snprintf(label, sizeof(label), "%s", o.name);
			if (o.usage && o.usage->account && *o.usage->account) {
				snprintf(label, sizeof(label), "%s · %s", o.name, o.usage->account);
			}
			account_summary(&o, now, value, sizeof(value));
			struct info_row *row = add_row(f, label, value);
			if (row) {
				row->marked = i == current;
				row->pick = i + 1;
			}
		}
	}
	if (u && v.allowance) {
		claude_window(f, &u->five_hour, 0, v.allowance, now);
	} else if (u) {
		claude_window(f, &u->five_hour, TW_CLAUDE_FIVE_HOURS, "5-hour limit", now);
		claude_window(f, &u->seven_day, TW_CLAUDE_SEVEN_DAYS, "Weekly limit", now);
	}
	if (have && (v.running > 0 || v.elsewhere || v.resume_enabled || (u && u->updated))) {
		add_heading(f, "From");
		char value[160];
		if (v.running > 0) {
			snprintf(value, sizeof(value), "%d %s%s%s", v.running,
				v.running == 1 ? "session" : "sessions", v.models[0] ? " · " : "", v.models);
			add_row(f, "Running here", value);
		}
		if (v.resume_enabled) {
			if (v.resume_deferred) {
				struct info_row *row = add_row(f, "Auto-resume", "Waiting for unlock");
				if (row) {
					snprintf(row->badge, sizeof(row->badge), "Locked");
					row->badge_kind = BADGE_WARN;
				}
			} else if (v.resume_scheduled && v.resume_fire_at > now) {
				long left = (long)(v.resume_fire_at - now);
				char span[48];
				if (left < 60) {
					snprintf(span, sizeof(span), "%ld s", left);
				} else {
					tw_claude_format_span(left, false, span, sizeof(span));
				}
				snprintf(value, sizeof(value), "In %s · %d %s", span, v.resume_terminals,
					v.resume_terminals == 1 ? "limited terminal" : "limited terminals");
				add_row(f, "Auto-resume", value);
			} else {
				snprintf(value, sizeof(value), "%d s after reset · %d %s",
					v.resume_delay, v.resume_terminals,
					v.resume_terminals == 1 ? "limited terminal" : "limited terminals");
				add_row(f, "Auto-resume", value);
			}
		}
		if (v.elsewhere) {
			char when[48];
			ago_text(now, v.elsewhere_at, when, sizeof(when));
			snprintf(value, sizeof(value), "+%.0f%% while nothing ran here, %s",
				v.elsewhere_share, when);
			struct info_row *row = add_row(f, "Used elsewhere", value);
			if (row) {
				snprintf(row->badge, sizeof(row->badge), "?");
				row->badge_kind = BADGE_WARN;
			}
		}
		if (u && u->updated) {
			char shown[64];
			ago_text(now, u->updated, value, sizeof(value));
			snprintf(shown, sizeof(shown), "%s showed them", name);
			add_row(f, shown, value);
		}
	}
	if (u && u->dir) {
		const char *home = getenv("HOME");
		size_t hl = home ? strlen(home) : 0;
		char folder[128];
		if (home && strncmp(u->dir, home, hl) == 0 && u->dir[hl] == '/') {
			snprintf(folder, sizeof(folder), "~%s", u->dir + hl);
		} else {
			snprintf(folder, sizeof(folder), "%s", u->dir);
		}
		add_row(f, "Folder", folder);
	}
	if (v.tool) {
		char usage_label[64], *usage_command = format_str("exec xdg-open %s", v.tool->usage_url);
		snprintf(usage_label, sizeof(usage_label), "Usage on %s", v.tool->usage_site);
		add_action(f, usage_label, usage_command, NULL);
		free(usage_command);
	}
	if (u && u->dir && v.tool && v.tool->connects) {
		char *quoted = g_shell_quote(u->dir);
		char *command = format_str("exec tilewin-claude-usage %s %s",
			u->connected ? "disconnect" : "connect", quoted);
		add_action(f, u->connected ? "Disconnect" : "Connect", command, NULL);
		free(command);
		g_free(quoted);
	}
	// the settings of this very widget, for the place it is on
	char *settings = widget_settings_command(f->widget);
	add_action(f, "Settings", settings, NULL);
	free(settings);
}

/* A click on another account's row shows that one. */
static void claude_pick(struct info_flyout *f, const struct info_row *row) {
	struct agents_flyout *a = f->state;
	if (a) {
		a->one.back_five = a->one.back_week = 0; // another account: its newest windows
	}
	agents_widget_pick(f->widget, row->pick - 1);
}

/* ---------- the kernel updates ---------- */

static void kernel_sample(struct info_flyout *f) {
	struct tw_kernel_auto_summary sum;
	const struct tw_kernel_auto *ka = kernel_widget_state(f->widget, &sum);
	if (!ka) {
		return;
	}
	time_t now = time(NULL);
	if (sum.percent >= 0) {
		snprintf(f->big, sizeof(f->big), "%d%%", sum.percent);
	}
	snprintf(f->title, sizeof(f->title), "%s", sum.title);
	const char *sub;
	switch (sum.kind) {
	case TW_KA_OFF: sub = "Switch them on on the Kernel page"; break;
	case TW_KA_OK: sub = "Fixes go in live; nothing waits for a restart"; break;
	case TW_KA_FIXED: sub = "Applied live: every program went on as it was"; break;
	case TW_KA_RESTART: sub = "Restart whenever it suits you"; break;
	case TW_KA_WAITING: sub = "New kernels wait for the charger"; break;
	case TW_KA_PENDING: sub = "The first kernel is built at the next check"; break;
	case TW_KA_ERROR: sub = sum.detail; break;
	default: sub = "In the background, at the lowest priority"; break;
	}
	snprintf(f->subtitle, sizeof(f->subtitle), "%.*s", (int)sizeof(f->subtitle) - 1, sub);
	if (!ka->configured || !ka->enabled) {
		char *settings = format_str("exec tilewin-settings --page kernel");
		add_action(f, "Switch on…", settings, NULL);
		free(settings);
		return;
	}
	char value[96], rel[64];
	struct info_row *row;
	if (sum.percent >= 0) {
		snprintf(value, sizeof(value), "%d%%", sum.percent);
		row = add_row(f, sum.kind == TW_KA_DOWNLOADING ? "Downloaded" : "Compiled", value);
		if (row) {
			row->bar = sum.percent / 100.0;
		}
	}
	tw_kernel_auto_release(ka->running, rel, sizeof(rel));
	snprintf(value, sizeof(value), "Linux %s%s", rel, ka->running_auto ? "" : " (distribution)");
	add_row(f, "Running", rel[0] ? value : "–");
	if (ka->fixes[0]) {
		snprintf(value, sizeof(value), "Linux %s", ka->fixes);
	}
	add_row(f, "Live fixes", ka->fixes[0] ? value : sum.kind == TW_KA_FIXING ? "being made" :
		ka->running_auto ? "none needed" : "–");
	if (ka->fixes_left > 0) {
		snprintf(value, sizeof(value), "%d changed file%s", ka->fixes_left,
			ka->fixes_left == 1 ? "" : "s");
		add_row(f, "Need a restart", value);
	}
	tw_kernel_auto_release(ka->next, rel, sizeof(rel));
	snprintf(value, sizeof(value), "Linux %s", rel);
	add_row(f, "Next start", rel[0] ? value : "the same kernel");
	if (ka->checked) {
		tw_kernel_auto_ago(ka->checked, now, value, sizeof(value));
	}
	add_row(f, "Checked", ka->busy ? "now" : ka->checked ? value : "not yet");
	tw_kernel_auto_schedule_words(ka, value, sizeof(value));
	add_row(f, "Runs", value);
	if (ka->log_count > 0) {
		add_heading(f, "Recent");
		for (int i = 0; i < ka->log_count && i < 5; i++) {
			tw_kernel_auto_ago(ka->log[i].when, now, value, sizeof(value));
			add_row(f, ka->log[i].text, value);
		}
	}
	if (ka->busy) {
		add_action(f, "Stop", "exec systemctl stop tilewin-kernel-auto.service "
			"tilewin-kernel-auto-now.service tilewin-kernel-auto-build@fixes.service "
			"tilewin-kernel-auto-build@kernel.service", NULL);
	} else if (sum.kind == TW_KA_RESTART) {
		add_action(f, "Restart…", "exec tilewinmsg panel shutdown", NULL);
	} else {
		add_action(f, "Update now", "exec systemctl start --no-block "
			"tilewin-kernel-auto-now.service", NULL);
	}
	add_action(f, "Kernel page", "exec tilewin-settings --page kernel", NULL);
	char *settings = widget_settings_command(f->widget);
	add_action(f, "Settings", settings, NULL);
	free(settings);
}

/* ---------- the system updates ---------- */

static void bytes_words(long long bytes, char *out, size_t size) {
	const char *units[] = { "bytes", "KB", "MB", "GB", "TB" };
	double v = (double)bytes;
	int u = 0;
	while (v >= 1000 && u < 4) {
		v /= 1000;
		u++;
	}
	if (u == 0) {
		snprintf(out, size, "%lld bytes", bytes);
	} else {
		snprintf(out, size, v < 10 ? "%.1f %s" : "%.0f %s", v, units[u]);
	}
}

static void updates_sample(struct info_flyout *f) {
	const struct updates_view *v = updates_widget_state(f->widget);
	if (!v) {
		return;
	}
	bool busy = v->state == UPDATES_CHECKING || v->state == UPDATES_INSTALLING ||
		v->state == UPDATES_CLEANING;
	if (v->state == UPDATES_INSTALLING && v->total > 0) {
		snprintf(f->big, sizeof(f->big), "%d%%", v->done * 100 / v->total);
	} else if (v->count > 0 && !busy) {
		snprintf(f->big, sizeof(f->big), "%d", v->count);
	}
	updates_widget_words(v, f->title, sizeof(f->title), f->subtitle, sizeof(f->subtitle));
	char value[96];
	struct info_row *row;
	if (v->state == UPDATES_INSTALLING && v->total > 0) {
		snprintf(value, sizeof(value), "%d of %d", v->done, v->total);
		row = add_row(f, "Installed", value);
		if (row) {
			row->bar = (double)v->done / v->total;
		}
	}
	if (v->count > 0) {
		add_heading(f, "Updates");
		for (int i = 0; i < v->count_listed; i++) {
			const struct updates_item *it = &v->list[i];
			if (it->old[0]) {
				snprintf(value, sizeof(value), "%s → %s", it->old, it->new);
			} else {
				snprintf(value, sizeof(value), "%s", it->new);
			}
			add_row(f, it->name, value);
		}
	}
	add_heading(f, "This computer");
	if (v->checked) {
		tw_kernel_auto_ago(v->checked, time(NULL), value, sizeof(value));
	}
	add_row(f, "Checked", v->state == UPDATES_CHECKING ? "now" : v->checked ? value : "not yet");
	add_row(f, "Installed automatically", v->auto_install ? "Yes" : "No");
	if (v->installed) {
		tw_kernel_auto_ago(v->installed, time(NULL), value, sizeof(value));
		add_row(f, "Last installed", value);
	}
	if (v->cache >= 0) {
		bytes_words(v->cache, value, sizeof(value));
		add_row(f, "Package cache", value);
	}
	if (v->weekly != 0) {
		// a click switches it: the password is asked
		row = add_row(f, "Clean the cache every week", v->weekly > 0 ? "On" : "Off");
		if (row) {
			row->command = strdup(v->weekly > 0 ? "exec tilewin-updates weekly off" :
				"exec tilewin-updates weekly on");
		}
	}
	if (busy) {
		return;
	}
	if (v->count > 0) {
		add_action(f, "Install updates", "exec tilewin-updates install", NULL);
	} else if (v->restart) {
		add_action(f, "Restart…", "exec tilewinmsg panel shutdown", NULL);
	}
	add_action(f, "Check now", "exec tilewin-updates check", NULL);
	if (v->cache > 0) {
		add_action(f, "Clean up", "exec tilewin-updates clean", NULL);
	}
	// when it checks and whether it installs by itself: the settings page
	add_action(f, "Settings", "exec tilewin-settings --page updates", NULL);
}

/* ---------- the ports ---------- */

static void ports_sample(struct info_flyout *f) {
	const struct tw_ports *p = ports_widget_state(f->widget);
	if (!p) {
		return;
	}
	int open = p->public_ + p->lan;
	snprintf(f->big, sizeof(f->big), "%d", open);
	if (open) {
		snprintf(f->title, sizeof(f->title), "Port%s open to the network", open == 1 ? "" : "s");
	} else {
		snprintf(f->title, sizeof(f->title), "Nothing open to the network");
	}
	snprintf(f->subtitle, sizeof(f->subtitle), "%d more only for this computer", p->local);
	if (p->count == 0) {
		snprintf(f->subtitle, sizeof(f->subtitle), "No program listens on a port");
	}
	for (int group = 0; group < 2; group++) {
		bool network = group == 0;
		bool heading = false;
		for (int i = 0; i < p->count; i++) {
			const struct tw_port *e = &p->items[i];
			if ((e->scope != TW_PORT_LOCAL) != network) {
				continue;
			}
			if (!heading) {
				add_heading(f, network ? "Reachable from other computers" :
					"Only from this computer");
				heading = true;
			}
			char name[64], label[128], value[96];
			tw_port_name(e, name, sizeof(name));
			snprintf(label, sizeof(label), "%u  %s", e->port, name);
			if (!e->program[0] && e->user[0] && e->uid != getuid() && p->programs) {
				// another user's program: whose it is is all there is to see
				snprintf(label, sizeof(label), "%u  %s (%s)", e->port, name, e->user);
			}
			snprintf(value, sizeof(value), "%s %s", tw_port_protocols(e),
				e->any ? "all addresses" : e->address);
			struct info_row *row = add_row(f, label, value);
			if (row) {
				// port, protocol, process (0: not ours), address, how far, program
				snprintf(row->menu_key, sizeof(row->menu_key), "%u %s %d %s %d %s", e->port,
					e->tcp ? "tcp" : "udp", e->uid == getuid() ? e->pid : 0,
					e->any || !e->address[0] ? "-" : e->address, (int)e->scope, name);
				snprintf(row->badge, sizeof(row->badge), "%s", tw_port_scope_name(e->scope));
				row->badge_kind = e->scope == TW_PORT_PUBLIC ? BADGE_BAD :
					e->scope == TW_PORT_LAN ? BADGE_WARN : BADGE_GOOD;
				// the guard keeps other computers out until the program is allowed
				enum portguard_verdict v = network ? portguard_verdict(e->port, e->tcp) :
					PG_NONE;
				if (v == PG_BLOCKED || v == PG_ASKING) {
					snprintf(row->badge, sizeof(row->badge), "%s",
						v == PG_ASKING ? "Asking" : "Blocked");
					row->badge_kind = BADGE_GOOD;
				}
			}
		}
	}
	if (p->temporary) {
		char text[96];
		snprintf(text, sizeof(text), "%d UDP port%s of programs' own requests", p->temporary,
			p->temporary == 1 ? "" : "s");
		add_heading(f, text);
	}
	if (portguard_active()) {
		// the answers given, to change or forget one
		add_action(f, "Allowed programs", "exec sh -c 'f=${XDG_CONFIG_HOME:-$HOME/.config}/tileWin/"
			"ports.conf; [ -e \"$f\" ] || printf \"guard yes\\n\" > \"$f\"; xdg-open \"$f\"'", NULL);
	}
	char *settings = widget_settings_command(f->widget);
	add_action(f, "Settings", settings, NULL);
	free(settings);
}

static void menu_add(list_t *items, const char *label, const char *command) {
	list_add(items, menu_item_new(label, command));
}

static void menu_separator(list_t *items) {
	struct menu_item *sep = menu_item_new(NULL, NULL);
	sep->separator = true;
	list_add(items, sep);
}

/* What can be done with a port: open, copy, allow or block, end its program. */
static list_t *ports_row_menu(struct info_flyout *f, const struct info_row *row) {
	unsigned port = 0;
	char proto[8] = "", address[64] = "", name[64] = "";
	int pid = 0, scope = 0;
	if (sscanf(row->menu_key, "%u %7s %d %63s %d %63[^\n]", &port, proto, &pid, address,
			&scope, name) < 5) {
		return NULL;
	}
	bool tcp = strcmp(proto, "tcp") == 0;
	bool v6 = strchr(address, ':') != NULL;
	char host[80];
	snprintf(host, sizeof(host), strcmp(address, "-") == 0 ? "localhost" : v6 ? "[%s]" : "%s",
		address);
	list_t *items = create_list();
	char cmd[256], label[128];
	if (tcp) {
		snprintf(cmd, sizeof(cmd), "exec xdg-open http://%s:%u/", host, port);
		menu_add(items, "Open in browser", cmd);
	}
	snprintf(cmd, sizeof(cmd), "panel ports copy %s:%u", host, port);
	menu_add(items, "Copy address", cmd);
	enum portguard_verdict v = scope != TW_PORT_LOCAL ? portguard_verdict(port, tcp) : PG_NONE;
	if (v != PG_NONE) {
		menu_separator(items);
		snprintf(cmd, sizeof(cmd), "panel ports allow %u %s", port, proto);
		menu_add(items, "Allow everywhere", cmd);
		const char *network = portguard_network_name();
		if (network && *network) {
			snprintf(label, sizeof(label), "Allow only on “%s”", network);
			snprintf(cmd, sizeof(cmd), "panel ports network %u %s", port, proto);
			menu_add(items, label, cmd);
		}
		snprintf(cmd, sizeof(cmd), "panel ports once %u %s", port, proto);
		menu_add(items, "Allow this time only", cmd);
		snprintf(cmd, sizeof(cmd), "panel ports block %u %s", port, proto);
		menu_add(items, "Block", cmd);
		snprintf(cmd, sizeof(cmd), "panel ports forget %u %s", port, proto);
		menu_add(items, "Ask again", cmd);
	}
	if (pid > 0) {
		menu_separator(items);
		snprintf(label, sizeof(label), "End %s", name);
		snprintf(cmd, sizeof(cmd), "exec kill %d", pid);
		menu_add(items, label, cmd);
	}
	return items;
}

static const struct info_source sources[] = {
	{ "disk", 1000, disk_sample, free, 0, NULL, NULL, NULL, NULL, NULL },
	{ "gpu", 1000, gpu_sample, gpu_free, 0, NULL, NULL, NULL, NULL, NULL },
	{ "net", 1000, net_sample, net_free, 0, NULL, NULL, NULL, NULL, NULL },
	{ "storage", 5000, storage_sample, free, 0, NULL, NULL, NULL, NULL, NULL },
	{ "power", 1000, power_sample, free, 0, NULL, NULL, NULL, NULL, NULL },
	{ "keyboard", 0, keyboard_sample, free, 0, NULL, NULL, NULL, NULL, NULL },
	{ "title", 1000, title_sample, free, 0, NULL, NULL, NULL, NULL, NULL },
	{ "custom", 1000, custom_sample, free, 0, NULL, NULL, NULL, NULL, NULL },
	{ "git", 2000, git_sample, git_free, 0, NULL, NULL, NULL, NULL, NULL },
	// the AI agent usage widget, and the claude and codex widget of older configs; the
	// charts want the room
	{ "agents", 5000, claude_sample, claude_free, 440, NULL, claude_charts_height,
		claude_charts_draw, claude_pick, claude_charts_axis },
	{ "claude", 5000, claude_sample, claude_free, 440, NULL, claude_charts_height,
		claude_charts_draw, claude_pick, claude_charts_axis },
	{ "codex", 5000, claude_sample, claude_free, 440, NULL, claude_charts_height,
		claude_charts_draw, claude_pick, claude_charts_axis },
	{ "kernel", 2000, kernel_sample, free, 0, NULL, NULL, NULL, NULL, NULL },
	{ "ports", 3000, ports_sample, free, 400, ports_row_menu, NULL, NULL, NULL, NULL }, // the addresses want the room
	// the package names and their versions want the room
	{ "updates", 1000, updates_sample, free, 440, NULL, NULL, NULL, NULL, NULL },
};

/* ---------- drawing ---------- */

static bool hovered(struct info_flyout *f, struct pbox b) {
	return f->inside && pbox_contains(&b, f->px, f->py);
}

static int row_height(const struct info_row *row) {
	return row->heading ? ROWS_TITLE : row->bar >= 0 ? BAR_ROW : ROW;
}

static int rows_height(struct info_flyout *f, int from) {
	int h = 0;
	for (int i = from; i < f->row_count; i++) {
		h += row_height(&f->rows[i]);
	}
	return h;
}

static int extra_height(struct info_flyout *f) {
	return f->source && f->source->extra_height && f->source->draw_extra ?
		f->source->extra_height(f) : 0;
}

/* The height of the list of rows: all of them, or what there is room for on the screen. */
static int rows_area(struct info_flyout *f) {
	int all = rows_height(f, 0);
	const struct popup_anchor *a = &f->anchor;
	if (!a->output) {
		return all;
	}
	int room = a->above ? a->y : a->output->height - a->y;
	room -= HEADER + (f->graph ? GRAPH : 0) + extra_height(f) + 12 +
		(f->rows_title[0] ? ROWS_TITLE : 0) +
		(f->action_count > 0 ? FOOTER : 0) + 2 * popup_shadow_margin(f->panel) + 16;
	room = room < 4 * ROW ? 4 * ROW : room;
	return all < room ? all : room;
}

/* The first row the list can start at and still be full to its bottom. */
static int max_scroll(struct info_flyout *f, int area) {
	int s = f->row_count;
	int h = 0;
	while (s > 0 && h + row_height(&f->rows[s - 1]) <= area) {
		h += row_height(&f->rows[--s]);
	}
	return s;
}

/* How many rows show from the first one on. */
static int rows_shown(struct info_flyout *f, int area) {
	int n = 0, h = 0;
	for (int i = f->scroll; i < f->row_count && h + row_height(&f->rows[i]) <= area; i++) {
		h += row_height(&f->rows[i]);
		n++;
	}
	return n;
}

static int content_height(struct info_flyout *f) {
	int h = HEADER;
	if (f->graph) {
		h += GRAPH;
	}
	h += extra_height(f);
	if (f->row_count > 0) {
		h += 6 + (f->rows_title[0] ? ROWS_TITLE : 0);
		h += rows_area(f);
		h += 6;
	}
	if (f->action_count > 0) {
		h += FOOTER;
	}
	return h;
}

static void axis_percent(char *out, size_t size, double v) {
	snprintf(out, size, "%.0f%%", v);
}

static void axis_watts(char *out, size_t size, double v) {
	snprintf(out, size, v > 0 && v < 10 && fabs(v - round(v)) > 0.05 ? "%.1f W" : "%.0f W", v);
}

static void axis_plain(char *out, size_t size, double v) {
	snprintf(out, size, "%g", v);
}

static void draw_graph(struct info_flyout *f, cairo_t *cr, const struct fly_style *st,
		struct pbox g) {
	fly_draw_chart_bg(cr, st, g);
	// the scale: a fixed top (percentages), or the highest reading rounded up
	// to 1, 2 or 5 of its power of ten, so the labels are round numbers
	double max = f->graph_max;
	if (max <= 0) {
		double highest = 0;
		for (int k = 0; k < (f->two_series ? 2 : 1); k++) {
			for (int i = 0; i < f->history_len; i++) {
				highest = fmax(highest, f->history[k][i]);
			}
		}
		max = pd_nice_ceiling(fmax(highest, f->axis == AXIS_RATE ? 1000 : 1));
	}
	void (*format)(char *, size_t, double) = f->axis == AXIS_RATE ? pd_format_axis_rate :
		f->axis == AXIS_PERCENT ? axis_percent : f->axis == AXIS_WATTS ? axis_watts : axis_plain;
	pd_chart_axis(cr, st->font, g.x, g.y, g.width, g.height, max, format,
		(st->fg & 0xffffff00) | 0x30, st->dim);
	double step = (double)g.width / (HISTORY - 1);
	double first_x = g.x + g.width - (f->history_len - 1) * step;
	uint32_t colors[2] = { st->chart_line, st->dark ? 0xf0a060ff : 0xc0602aff };
	for (int s = (f->two_series ? 1 : 0); s >= 0 && f->history_len > 1; s--) {
		cairo_new_path(cr);
		cairo_move_to(cr, first_x, g.y + g.height);
		for (int i = 0; i < f->history_len; i++) {
			cairo_line_to(cr, first_x + i * step,
				g.y + g.height - g.height * fmin(f->history[s][i] / max, 1));
		}
		cairo_line_to(cr, g.x + g.width, g.y + g.height);
		cairo_close_path(cr);
		pd_color(cr, (colors[s] & 0xffffff00) | 0x40);
		cairo_fill(cr);
		cairo_new_path(cr);
		for (int i = 0; i < f->history_len; i++) {
			double x = first_x + i * step;
			double y = g.y + g.height - g.height * fmin(f->history[s][i] / max, 1);
			if (i == 0) {
				cairo_move_to(cr, x, y);
			} else {
				cairo_line_to(cr, x, y);
			}
		}
		pd_color(cr, colors[s]);
		cairo_set_line_width(cr, 1.5);
		cairo_stroke(cr);
	}
	// the reading under the pointer, and how long ago it was
	if (f->inside && f->history_len > 0 && pbox_contains(&g, f->px, f->py)) {
		int i = (int)lround((f->px - first_x) / step);
		i = i < 0 ? 0 : i >= f->history_len ? f->history_len - 1 : i;
		double hx = first_x + i * step;
		double ys[2] = { -1, -1 };
		char a[32], b[32], text[160];
		for (int k = 0; k < (f->two_series ? 2 : 1); k++) {
			ys[k] = g.y + g.height - g.height * fmin(f->history[k][i] / max, 1);
		}
		format(a, sizeof(a), f->history[0][i]);
		int ago = (int)lround((f->history_len - 1 - i) *
			(f->source && f->source->interval_ms > 0 ? f->source->interval_ms / 1000.0 : 1));
		char when[32];
		if (ago <= 0) {
			snprintf(when, sizeof(when), "now");
		} else {
			snprintf(when, sizeof(when), "%d s ago", ago);
		}
		if (f->two_series) {
			format(b, sizeof(b), f->history[1][i]);
			snprintf(text, sizeof(text), "%s %s · %s %s\n%s", f->series_names[0], a,
				f->series_names[1], b, when);
		} else {
			snprintf(text, sizeof(text), "%s\n%s", a, when);
		}
		if (hx >= g.x) {
			pd_chart_hover(cr, st->font, g.x, g.y, g.width, g.height, hx, ys, colors,
				f->two_series ? 2 : 1, text, st->fg, (st->dark ? 0x2b2b2bff : 0xffffffff), st->dim);
		}
	}
	int y = g.y + g.height + 2;
	pd_text(cr, st->font, f->graph_note, g.x, y, g.width, 22, st->dim, PD_LEFT);
	if (f->two_series) {
		// a key for the two lines
		int x = g.x + g.width;
		for (int s = 1; s >= 0; s--) {
			int tw = 0;
			pd_text_size(cr, st->font, f->series_names[s], &tw, NULL);
			x -= tw;
			pd_text(cr, st->font, f->series_names[s], x, y, tw, 22, st->dim, PD_LEFT);
			x -= 14;
			pd_rect(cr, x, y + 10, 10, 3, colors[s]);
			x -= 12;
		}
	}
}

/* The colors of a badge: its word, and the pill behind it. */
static void badge_colors(const struct fly_style *st, int kind, uint32_t *text, uint32_t *fill) {
	uint32_t c;
	switch (kind) {
	case BADGE_BAD: c = st->dark ? 0xff7b72ff : 0xc42b1cff; break;
	case BADGE_WARN: c = st->dark ? 0xf2b25cff : 0xb3600aff; break;
	default: c = st->dark ? 0x6ccf8aff : 0x1f7a3aff; break;
	}
	*text = c;
	*fill = (c & 0xffffff00) | (st->dark ? 0x2e : 0x24);
}

/* A word in a pill, right-aligned at x + w; returns the width it took. */
static int draw_badge(struct panel *panel, cairo_t *cr, const struct fly_style *st,
		const char *text, int kind, int right, int y, int h) {
	int tw = 0, th = 0;
	pd_text_size(cr, st->font, text, &tw, &th);
	int bh = th + 4 < h - 6 ? th + 4 : h - 6;
	int bw = tw + 14;
	int bx = right - bw, by = y + (h - bh) / 2;
	uint32_t fg, fill;
	badge_colors(st, kind, &fg, &fill);
	if (panel_atari(panel)) {
		// GEM: black and white, the public ones inverted
		bool inverted = kind == BADGE_BAD;
		uint32_t paper = tw_theme_color(panel->theme, "menu.bg", 0xffffffff);
		pd_atari_outline(cr, bx, by, bw, bh, st->fg, inverted ? st->fg : paper, false);
		pd_text(cr, st->font, text, bx, by, bw, bh, inverted ? paper : st->fg, PD_CENTER);
		return bw;
	}
	if (panel_console(panel)) {
		// a block of colour with round ends, the word in black
		pd_console_block(cr, bx, by, bw, bh, true, true, fg);
		pd_text(cr, st->bold, text, bx, by, bw, bh, 0x000000ff, PD_CENTER);
		return bw;
	}
	if (st->style == PS_CLASSIC) {
		// Windows 95: a flat field with a thin sunken edge
		pd_rect(cr, bx, by, bw, bh, fill);
		pd_border_sunken_thin(cr, bx, by, bw, bh);
	} else {
		pd_rounded(cr, bx, by, bw, bh, st->style == PS_LUNA ? 3 : bh / 2.0);
		pd_color(cr, fill);
		cairo_fill(cr);
	}
	pd_text(cr, st->font, text, bx, by, bw, bh, fg, PD_CENTER);
	return bw;
}

static void info_render(struct popup *p, cairo_t *cr) {
	struct info_flyout *f = p->data;
	struct fly_style st;
	fly_style_init(&st, p->panel);
	int M = popup_shadow_margin(p->panel);
	int W = p->surface->width;
	fly_draw_frame(p, cr, &st);
	int x0 = M + PAD, cw = W - 2 * M - 2 * PAD;
	int y = M;

	// the reading, what it is and the details
	int text_x = x0;
	if (f->big[0]) {
		int bw = 0;
		pd_text_size(cr, st.big, f->big, &bw, NULL);
		bw = bw < 86 ? 86 : bw + 12;
		pd_text(cr, st.big, f->big, x0, y + 12, bw, 36, st.fg, PD_LEFT);
		text_x = x0 + bw + 4;
	}
	pd_text(cr, st.bold, f->title, text_x, y + 12, x0 + cw - text_x, 20, st.fg, PD_LEFT);
	pd_text(cr, st.font, f->subtitle, text_x, y + 34, x0 + cw - text_x, 20, st.dim, PD_LEFT);
	y += HEADER;

	if (f->graph) {
		draw_graph(f, cr, &st, (struct pbox){ x0, y, cw, GRAPH - 26 });
		y += GRAPH;
	}
	int extra = extra_height(f);
	if (extra > 0) {
		f->source->draw_extra(f, cr, &st, (struct pbox){ x0, y, cw, extra });
		y += extra;
	}

	if (f->row_count > 0) {
		draw_line(cr, &st, p, y);
		y += 6;
		if (f->rows_title[0]) {
			pd_text(cr, st.font, f->rows_title, x0, y, cw, ROWS_TITLE - 6, st.dim, PD_LEFT);
			y += ROWS_TITLE;
		}
		// as many rows as there is room for, from the first one scrolled to
		int area = rows_area(f);
		int top = max_scroll(f, area);
		f->scroll = f->scroll < 0 ? 0 : f->scroll > top ? top : f->scroll;
		int list_top = y;
		int shown = rows_shown(f, area);
		for (int i = f->scroll; i < f->scroll + shown; i++) {
			struct info_row *row = &f->rows[i];
			int h = row_height(row);
			if (row->heading) {
				if (i > f->scroll) {
					draw_line(cr, &st, p, y + 2);
				}
				pd_text(cr, st.font, row->label, x0, y + 6, cw, h - 6, st.dim, PD_LEFT);
				y += h;
				continue;
			}
			struct pbox box = { x0 - 6, y, cw + 12, h };
			if (row->command || row->menu_key[0] || row->pick) {
				if (hovered(f, box)) {
					fill_hover(cr, &st, box);
				}
				psurface_add_hotspot(p->surface, box.x, box.y, box.width, box.height, NULL,
					HS_ROW, i, NULL);
			}
			if (row->marked) {
				pd_rect(cr, x0 - 6, y + 6, 3, h - 12, st.accent);
			}
			int vw = 0, lw = 0;
			int row_w = cw; // the badge takes the right end
			if (row->badge[0]) {
				int text_h = row->bar >= 0 ? 22 : h;
				int bw = draw_badge(p->panel, cr, &st, row->badge, row->badge_kind, x0 + cw, y,
					text_h);
				row_w = cw - bw - 8;
			}
			if (row->value[0]) {
				// the label keeps what it needs up to half the width, the value gets the rest
				pd_text_size(cr, st.font, row->value, &vw, NULL);
				pd_text_size(cr, row->marked ? st.bold : st.font, row->label, &lw, NULL);
				int room = row_w - (lw < row_w / 2 ? lw : row_w / 2) - 12;
				vw = vw > room ? room : vw;
			}
			int text_h = row->bar >= 0 ? 22 : h;
			pd_text(cr, row->marked ? st.bold : st.font, row->label, x0, y,
				row_w - vw - (vw ? 12 : 0), text_h, st.fg, PD_LEFT);
			if (row->value[0]) {
				pd_text(cr, st.font, row->value, x0 + row_w - vw, y, vw, text_h, st.dim, PD_RIGHT);
			}
			if (row->bar >= 0) {
				double share = fmin(fmax(row->bar, 0), 1);
				fly_draw_bar(cr, &st, x0, y + 24, cw, 6, share,
					row->full_is_bad && share > 0.9 ? st.error : st.bar);
			}
			y += h;
		}
		y = list_top + area;
		p->surface->touch_drag = shown < f->row_count ? (struct pbox){ W - M - 3 - FLY_SCROLLBAR,
			list_top, FLY_SCROLLBAR, area } : (struct pbox){ 0 };
		if (shown < f->row_count) {
			// the scrollbar, in the padding at the right of the rows
			f->scroll_track = (struct pbox){ W - M - 3 - FLY_SCROLLBAR, list_top, FLY_SCROLLBAR,
				area };
			fly_draw_scrollbar(cr, &st, p->panel, f->scroll_track, f->scroll, shown,
				f->row_count, f->dragging || hovered(f, f->scroll_track));
			psurface_add_hotspot(p->surface, f->scroll_track.x, f->scroll_track.y,
				f->scroll_track.width, f->scroll_track.height, NULL, HS_SCROLLBAR, 0, NULL);
		}
		y += 6;
	}

	if (f->action_count > 0) {
		draw_line(cr, &st, p, y);
		uint32_t color = st.link;
		int x = x0;
		for (int i = 0; i < f->action_count; i++) {
			int tw = 0;
			pd_text_size(cr, st.font, f->actions[i].label, &tw, NULL);
			struct pbox link = { x, y + 1, tw, FOOTER - 1 };
			// pressed: a shade behind it, the word a pixel in, as a link answers a click
			bool down = popup_press_at(link.x, link.y, link.width, link.height);
			if (down) {
				pd_rounded(cr, link.x - 4, link.y + link.height / 2.0 - 11, tw + 8, 22, 3);
				pd_color(cr, (color & 0xffffff00) | 0x30);
				cairo_fill(cr);
			}
			pd_text(cr, st.font, f->actions[i].label, link.x + (down ? 1 : 0),
				link.y + (down ? 1 : 0), link.width, link.height, color, PD_LEFT);
			if (hovered(f, link)) {
				pd_rect(cr, link.x, link.y + link.height / 2.0 + 9, tw, 1, color);
			}
			psurface_add_hotspot(p->surface, link.x, link.y, link.width, link.height, NULL,
				HS_ACTION, i, NULL);
			x += tw + 24;
		}
	}
}

/* ---------- life of a flyout ---------- */

static void geometry(struct info_flyout *f, int *x, int *y, int *width, int *height) {
	int M = popup_shadow_margin(f->panel);
	*width = (f->source->width ? f->source->width : WIDTH) + 2 * M;
	*height = content_height(f) + 2 * M;
	*x = f->anchor.right_align ? f->anchor.x - *width + M : f->anchor.x - M;
	*y = f->anchor.above ? f->anchor.y - *height : f->anchor.y;
}

static void refill(struct info_flyout *f) {
	clear_content(f);
	f->source->sample(f);
	if (!f->popup) {
		return;
	}
	int x, y, width, height;
	geometry(f, &x, &y, &width, &height);
	if (height != f->popup->height && height <= f->anchor.output->height) {
		popup_move_resize(f->popup, x, y, width, height);
	}
	popup_set_dirty(f->popup);
}

static void tick(void *data) {
	struct info_flyout *f = data;
	f->tick = NULL;
	// the battery saver stops the reading in the background; an open flyout
	// still reads what it shows
	if (!f->panel->state.battery_saver || (f->popup && f->panel->popup == f->popup)) {
		refill(f);
	}
	f->tick = loop_add_timer_lazy(f->panel->loop, f->source->interval_ms, tick, f);
}

static void scroll_to(struct info_flyout *f, double y) {
	int area = rows_area(f);
	f->scroll = fly_scrollbar_first(f->scroll_track, y, rows_shown(f, area), f->row_count);
	int top = max_scroll(f, area);
	f->scroll = f->scroll > top ? top : f->scroll;
}

/* Sideways: only its drawings take it (left to the older windows of a chart). */
static void info_axis_h(struct popup *p, double x, double y, int direction) {
	struct info_flyout *f = p->data;
	if (f->source && f->source->extra_axis && f->source->extra_axis(f, x, y, direction)) {
		popup_set_dirty(p);
	}
}

static void info_axis(struct popup *p, double x, double y, int direction) {
	struct info_flyout *f = p->data;
	if (f->source && f->source->extra_axis && f->source->extra_axis(f, x, y, direction)) {
		popup_set_dirty(p);
		return;
	}
	int top = max_scroll(f, rows_area(f));
	f->scroll += direction;
	f->scroll = f->scroll < 0 ? 0 : f->scroll > top ? top : f->scroll;
	popup_set_dirty(p);
}

static void info_motion(struct popup *p, double x, double y) {
	struct info_flyout *f = p->data;
	if (f->dragging) {
		scroll_to(f, y);
	}
	f->px = x;
	f->py = y;
	f->inside = true;
	popup_set_dirty(p);
}

static void info_leave(struct popup *p) {
	struct info_flyout *f = p->data;
	f->inside = false;
	popup_set_dirty(p);
}

static void info_button(struct popup *p, double x, double y, uint32_t button, bool pressed) {
	struct info_flyout *f = p->data;
	if (button != BTN_LEFT) {
		return;
	}
	if (pressed || f->dragging) {
		// the scrollbar is dragged from where it is pressed
		struct hotspot *hs = pressed ? psurface_hotspot_at(p->surface, x, y) : NULL;
		f->dragging = hs && hs->kind == HS_SCROLLBAR;
		if (f->dragging) {
			scroll_to(f, y);
		}
		popup_set_dirty(p);
		return;
	}
	struct hotspot *hs = psurface_hotspot_at(p->surface, x, y);
	if (!hs) {
		return;
	}
	if (hs->kind == HS_ROW && hs->id < f->row_count && f->rows[hs->id].menu_key[0] &&
			f->source->row_menu) {
		list_t *items = f->source->row_menu(f, &f->rows[hs->id]);
		if (items) {
			struct popup_anchor anchor = {
				.output = f->anchor.output,
				.x = p->x + (int)x,
				.y = p->y + (int)y,
			};
			menu_open(f->panel, items, true, anchor, NULL);
		}
	} else if (hs->kind == HS_ROW && hs->id < f->row_count && f->rows[hs->id].pick &&
			f->source->row_pick) {
		f->source->row_pick(f, &f->rows[hs->id]);
		refill(f);
	} else if (hs->kind == HS_ROW && hs->id < f->row_count && f->rows[hs->id].command) {
		bar_run_command(f->panel, f->rows[hs->id].command, NULL);
		popup_close_later(f->panel);
	} else if (hs->kind == HS_ACTION && hs->id < f->action_count) {
		struct info_action *a = &f->actions[hs->id];
		if (a->run) {
			a->run(f);
			refill(f);
		} else {
			bar_run_command(f->panel, a->command, NULL);
			popup_close_later(f->panel);
		}
	}
}

static void info_key(struct popup *p, xkb_keysym_t sym, const char *utf8, uint32_t mods) {
	if (sym == XKB_KEY_Escape) {
		popup_close_later(p->panel);
	}
}

static void info_free(struct info_flyout *f) {
	if (f->tick) {
		loop_remove_timer(f->panel->loop, f->tick);
	}
	clear_content(f);
	if (f->state) {
		f->source->free_state(f->state);
	}
	free(f);
}

static void info_destroy(struct popup *p) {
	struct info_flyout *f = p->data;
	if (current == f) {
		current = NULL;
	}
	f->popup = NULL;
	if (recorder_of(f->widget) == f) {
		return; // it goes on reading, for the chart the next time
	}
	if (f->tick) {
		loop_remove_timer(p->panel->loop, f->tick);
	}
	clear_content(f);
	if (f->state) {
		f->source->free_state(f->state);
	}
	free(f);
}

static const struct popup_vtable info_vtable = {
	.render = info_render,
	.motion = info_motion,
	.leave = info_leave,
	.button = info_button,
	.axis = info_axis,
	.axis_h = info_axis_h,
	.key = info_key,
	.destroy = info_destroy,
};

void info_flyout_toggle(struct widget *w, struct popup_anchor anchor) {
	struct panel *panel = w->panel;
	if (current && current->widget == w && popup_is_open(panel, POPUP_INFO)) {
		popup_close_all(panel);
		return;
	}
	const struct info_source *source = NULL;
	for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
		if (strcmp(sources[i].type, w->impl->type) == 0) {
			source = &sources[i];
		}
	}
	if (!source || !anchor.output) {
		return;
	}
	popup_close_all(panel);
	struct info_flyout *f = recorder_of(w);
	bool recording = f != NULL;
	if (!f) {
		f = calloc(1, sizeof(*f));
		f->panel = panel;
		f->widget = w;
		f->source = source;
	}
	f->anchor = anchor;
	f->inside = false;
	current = f;
	refill(f);
	int x, y, width, height;
	geometry(f, &x, &y, &width, &height);
	f->popup = popup_create(panel, POPUP_INFO, NULL, anchor.output, x, y, width, height,
		&info_vtable, f);
	if (!f->popup) {
		current = NULL;
		if (!recording) {
			info_free(f);
		}
		return;
	}
	if (source->interval_ms > 0 && !f->tick) {
		f->tick = loop_add_timer(panel->loop, source->interval_ms, tick, f);
	}
}

void info_flyout_record(struct widget *w) {
	if (recorder_of(w)) {
		return;
	}
	const struct info_source *source = NULL;
	for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
		if (strcmp(sources[i].type, w->impl->type) == 0) {
			source = &sources[i];
		}
	}
	if (!source || source->interval_ms <= 0) {
		return;
	}
	struct info_flyout *f = calloc(1, sizeof(*f));
	f->panel = w->panel;
	f->widget = w;
	f->source = source;
	if (!recorders) {
		recorders = create_list();
	}
	list_add(recorders, f);
	refill(f);
	f->tick = loop_add_timer_lazy(w->panel->loop, source->interval_ms, tick, f);
}

void info_flyout_forget(struct widget *w) {
	struct info_flyout *f = recorder_of(w);
	if (!f) {
		return;
	}
	for (int i = 0; i < recorders->length; i++) {
		if (recorders->items[i] == f) {
			list_del(recorders, i);
			break;
		}
	}
	if (f->popup) {
		popup_close_all(f->panel); // frees it, now that it is no recorder
	} else {
		info_free(f);
	}
}
