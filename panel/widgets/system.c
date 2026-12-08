#include <dirent.h>
#include <math.h>
#include <limits.h>
#include <ifaddrs.h>
#include <linux/input-event-codes.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include "draw.h"
#include "tw_battery.h"
#include "panel.h"
#include "stringop.h"
#include "tw_brightness.h"
#include "tw_volume.h"
#include "tw_disks.h"
#include "tw_widgets.h"

/*
 * System widgets read /proc and /sys directly at their configured interval
 * and only while they are part of the active layout.
 */

struct poll_data {
	struct loop_timer *timer;
	int interval_ms;
	void (*update)(struct widget *w);
	void *state;
	// the figures of the flyout's chart: the CPU and memory history, or a
	// recorder of infoflyouts.c; kept while the widget is shown
	enum { KEEP_NOTHING, KEEP_HISTORY, KEEP_RECORD } keep;
	bool keeping;
};

/* Opens the flyout of a widget that has no flyout of its own elsewhere. */
static bool info_click(struct widget *w, struct psurface *s, struct hotspot *hs,
		uint32_t button, double x, double y) {
	if (button != BTN_LEFT) {
		return false;
	}
	struct popup_anchor anchor = popup_anchor_for_bar(s, hs->box.x + hs->box.width, 0);
	anchor.right_align = true;
	info_flyout_toggle(w, anchor);
	return true;
}

static void poll_tick(void *data) {
	struct widget *w = data;
	struct poll_data *p = w->data;
	p->timer = NULL;
	if (!w->active) {
		return;
	}
	p->update(w);
	widget_set_dirty(w);
	p->timer = loop_add_timer_lazy(w->panel->loop, p->interval_ms, poll_tick, w);
}

static struct poll_data *poll_init(struct widget *w, int default_seconds,
		void (*update)(struct widget *w), size_t state_size) {
	struct poll_data *p = calloc(1, sizeof(*p));
	p->interval_ms = widget_conf_int(w, "interval", default_seconds) * 1000;
	if (p->interval_ms < 250) {
		p->interval_ms = 250;
	}
	p->update = update;
	p->state = calloc(1, state_size);
	w->data = p;
	update(w);
	return p;
}

/*
 * What the flyout of a widget shows as a chart is kept while the flyout is
 * closed, but only while the widget is on a taskbar in use: one of the other
 * mode's layout records nothing.
 */
static void poll_keep(struct widget *w, bool keep) {
	struct poll_data *p = w->data;
	if (keep == p->keeping || p->keep == KEEP_NOTHING) {
		return;
	}
	p->keeping = keep;
	if (p->keep == KEEP_HISTORY) {
		if (keep) {
			flyout_history_hold(w->panel);
		} else {
			flyout_history_release();
		}
	} else if (keep) {
		info_flyout_record(w);
	} else {
		info_flyout_forget(w);
	}
}

static void poll_set_active(struct widget *w, bool active) {
	struct poll_data *p = w->data;
	if (active && !p->timer) {
		poll_tick(w);
	} else if (!active && p->timer) {
		loop_remove_timer(w->panel->loop, p->timer);
		p->timer = NULL;
	}
	poll_keep(w, active);
}

static void poll_destroy(struct widget *w) {
	poll_keep(w, false);
	struct poll_data *p = w->data;
	if (p->timer) {
		loop_remove_timer(w->panel->loop, p->timer);
	}
	free(p->state);
	free(p);
}


static bool read_file(const char *path, char *buf, size_t size) {
	FILE *f = fopen(path, "r");
	if (!f) {
		return false;
	}
	size_t n = fread(buf, 1, size - 1, f);
	fclose(f);
	buf[n] = '\0';
	while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == ' ')) {
		buf[--n] = '\0';
	}
	return true;
}

/* Replaces {key} placeholders; values is a NULL-terminated key/value list. */
static char *format_text(const char *format, const char **values) {
	char *out = strdup(format);
	for (int i = 0; values[i]; i += 2) {
		char key[64];
		snprintf(key, sizeof(key), "{%s}", values[i]);
		char *pos;
		while ((pos = strstr(out, key))) {
			char *next = format_str("%.*s%s%s", (int)(pos - out), out, values[i + 1],
				pos + strlen(key));
			free(out);
			out = next;
		}
	}
	return out;
}

/* Windows 11: the network, Bluetooth, volume and battery icons open quick settings. */
static bool opens_quick_settings(struct widget *w) {
	bool theme = tw_theme_bool(w->panel->theme, "panel.quick_settings", false);
	if (w->parent) {
		// an icon of the status icons: what they say for all of them
		const char *popup = widget_conf(w->parent, "popup", "theme");
		return strcmp(popup, "one") == 0 ? true : strcmp(popup, "each") == 0 ? false : theme;
	}
	return widget_conf_bool(w, "quick_settings", theme);
}

static int glyph_size(struct render_ctx *ctx) {
	return ctx->height < 32 ? 16 : 18;
}

static int item_padding(struct render_ctx *ctx) {
	return tw_theme_int(ctx->panel->theme, "panel.item_padding", 6);
}

static bool has_icon(const char *format) {
	return format && strstr(format, "{icon}");
}

/* Picks the "{icon}" for a percentage from the widget's "icons" list (lowest first). */
static void level_icon(struct widget *w, int percent, char *buf, size_t size) {
	buf[0] = '\0';
	const char *list = widget_conf(w, "icons", NULL);
	if (!list) {
		return;
	}
	char *copy = strdup(list);
	int count = 0;
	char *save = NULL;
	for (char *tok = strtok_r(copy, " \t", &save); tok; tok = strtok_r(NULL, " \t", &save)) {
		count++;
	}
	free(copy);
	if (count == 0) {
		return;
	}
	int index = percent < 0 ? 0 : percent * count / 101;
	if (index >= count) {
		index = count - 1;
	}
	copy = strdup(list);
	save = NULL;
	char *tok = strtok_r(copy, " \t", &save);
	for (int i = 0; tok && i < index; i++) {
		tok = strtok_r(NULL, " \t", &save);
	}
	snprintf(buf, size, "%s", tok ? tok : "");
	free(copy);
}

/* Widgets with text icons ("{icon}" or an "icons" list) draw no glyph. */
static bool text_icons(struct widget *w, const char *format) {
	return has_icon(format) || widget_conf(w, "icons", NULL) != NULL;
}

static int text_item_measure(struct render_ctx *ctx, const char *text, bool glyph) {
	int width = glyph ? glyph_size(ctx) + 2 * item_padding(ctx) : 2 * item_padding(ctx);
	if (text && *text) {
		width += render_text_width(ctx, bar_font(ctx->panel), text) + (glyph ? 4 : 0);
	}
	return width;
}

static double render_item_start(struct render_ctx *ctx, struct pbox b) {
	if (ctx->style != PSV_CLASSIC && ctx->style != PSV_LUNA) {
		render_item_bg(ctx, b, false, render_hover(ctx, b), render_pressed(ctx, b));
	}
	return b.x + item_padding(ctx);
}

/* ---------- meters: text, a history chart or a bar ---------- */

#define METER_HISTORY WIDGET_HISTORY

enum meter_style {
	METER_TEXT,
	METER_GRAPH,
	METER_BAR,
};

/* Percentages of the last measurements, oldest at pos. */
struct meter_history {
	int values[METER_HISTORY];
	int pos;
};

static void meter_push(struct meter_history *h, int percent) {
	h->values[h->pos] = percent < 0 ? 0 : percent > 100 ? 100 : percent;
	h->pos = (h->pos + 1) % METER_HISTORY;
}

static enum meter_style meter_style_of(struct widget *w) {
	const char *style = widget_conf(w, "style", "text");
	if (strcasecmp(style, "graph") == 0) {
		return METER_GRAPH;
	}
	if (strcasecmp(style, "bar") == 0) {
		return METER_BAR;
	}
	return METER_TEXT;
}

/*
 * The color of a meter at that percentage. "warning" and "critical" are the
 * levels it changes at and "warning_fg"/"critical_fg" the colors, from the
 * widget itself or, where it says nothing, from the theme.
 */
/* 2 over the critical level, 1 over the warning level, 0 below both. */
static int meter_level(struct widget *w, int value, bool low_is_bad) {
	const struct tw_theme *t = w->panel->theme;
	const char *type = w->impl->type;
	char key[64];
	snprintf(key, sizeof(key), "%s.critical", type);
	int critical = widget_conf_int(w, "critical", tw_theme_int(t, key, -1));
	snprintf(key, sizeof(key), "%s.warning", type);
	int warning = widget_conf_int(w, "warning", tw_theme_int(t, key, -1));
	if (critical >= 0 && (low_is_bad ? value <= critical : value >= critical)) {
		return 2;
	}
	if (warning >= 0 && (low_is_bad ? value <= warning : value >= warning)) {
		return 1;
	}
	return 0;
}

static uint32_t meter_fg(struct widget *w, struct render_ctx *ctx, int value, bool low_is_bad) {
	const struct tw_theme *t = ctx->panel->theme;
	const char *type = w->impl->type;
	char key[64];
	int level = meter_level(w, value, low_is_bad);
	if (level == 2) {
		snprintf(key, sizeof(key), "%s.critical_fg", type);
		return widget_conf_color(w, "critical_fg", tw_theme_color(t, key, 0xf87171ff));
	}
	if (level == 1) {
		snprintf(key, sizeof(key), "%s.warning_fg", type);
		return widget_conf_color(w, "warning_fg", tw_theme_color(t, key, 0xfbbf24ff));
	}
	snprintf(key, sizeof(key), "%s.fg", type);
	return widget_conf_color(w, "fg", widget_fg(ctx->panel, type));
}

/* What a meter shows, for the desktop styles; history may be NULL. */
static void meter_sample(struct widget *w, struct widget_sample *out, int percent,
		const struct meter_history *history, bool low_is_bad) {
	out->percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
	if (history) {
		for (int i = 0; i < METER_HISTORY; i++) {
			out->history[i] = history->values[(history->pos + i) % METER_HISTORY];
		}
		out->has_history = true;
	}
	int level = meter_level(w, percent, low_is_bad);
	out->warning = level == 1;
	out->critical = level == 2;
}

static int meter_measure(struct widget *w, struct render_ctx *ctx, const char *text) {
	enum meter_style style = meter_style_of(w);
	if (style == METER_GRAPH) {
		return widget_conf_int(w, "width", 44);
	}
	if (style == METER_BAR) {
		return widget_conf_int(w, "width", 14) + 2 * item_padding(ctx);
	}
	return text_item_measure(ctx, text, false);
}

/* Draws the meter; text is used by the text style and may be NULL. */
static void meter_render(struct widget *w, struct render_ctx *ctx, struct pbox b,
		const char *text, int percent, const struct meter_history *history,
		bool low_is_bad) {
	double x = render_item_start(ctx, b);
	uint32_t fg = meter_fg(w, ctx, percent, low_is_bad);
	cairo_t *cr = ctx->cairo;
	switch (meter_style_of(w)) {
	case METER_GRAPH: {
		double gh = b.height * 0.6, gy = b.y + (b.height - gh) / 2;
		double gw = b.width - 8, step = gw / (METER_HISTORY - 1);
		cairo_new_path(cr);
		cairo_move_to(cr, x - 2, gy + gh);
		for (int i = 0; i < METER_HISTORY; i++) {
			int v = history ? history->values[(history->pos + i) % METER_HISTORY] : 0;
			cairo_line_to(cr, x - 2 + i * step, gy + gh - gh * v / 100.0);
		}
		cairo_line_to(cr, x - 2 + gw, gy + gh);
		cairo_close_path(cr);
		pd_color(cr, fg);
		cairo_fill(cr);
		break;
	}
	case METER_BAR: {
		double bw = widget_conf_int(w, "width", 14);
		double bh = b.height * 0.62, by = b.y + (b.height - bh) / 2;
		double filled = bh * (percent < 0 ? 0 : percent > 100 ? 100 : percent) / 100.0;
		pd_rect(cr, x, by, bw, bh, (fg & 0xffffff00) | 0x30);
		pd_rect(cr, x, by + bh - filled, bw, filled, fg);
		break;
	}
	case METER_TEXT:
		if (text && *text) {
			pd_text(cr, bar_font(ctx->panel), text, x, b.y, b.width - 12, b.height, fg, PD_LEFT);
		}
		break;
	}
	psurface_add_hotspot(ctx->surface, b.x, b.y, b.width, b.height, w, 0, 0, NULL);
}

/* ================= cpu ================= */

/* ---------- what the processor is made of ---------- */

#define CPU_MAX_CPUS 512

struct cpu_topology {
	bool loaded;
	int threads, cores;
	int perf_cores, perf_threads;
	int eff_cores, eff_threads;
	bool hybrid, smt;
};

/* "0-5,8,10-11" */
static bool cpulist_contains(const char *list, int cpu) {
	for (const char *p = list; p && *p;) {
		char *end = NULL;
		long low = strtol(p, &end, 10);
		if (end == p) {
			break;
		}
		long high = low;
		if (*end == '-') {
			p = end + 1;
			high = strtol(p, &end, 10);
		}
		if (cpu >= low && cpu <= high) {
			return true;
		}
		p = *end == ',' ? end + 1 : "";
	}
	return false;
}

static int cpulist_count(const char *list) {
	int n = 0;
	for (const char *p = list; p && *p;) {
		char *end = NULL;
		long low = strtol(p, &end, 10);
		if (end == p) {
			break;
		}
		long high = low;
		if (*end == '-') {
			p = end + 1;
			high = strtol(p, &end, 10);
		}
		n += (int)(high - low + 1);
		p = *end == ',' ? end + 1 : "";
	}
	return n;
}

/*
 * Reads which logical processors share a core (SMT) and which of them are the
 * slower efficiency ones, either from the classes the kernel names or, where
 * it does not, from the capacity it gives each of them.
 */
static void topology_load(struct cpu_topology *t) {
	t->loaded = true;
	char efficiency[1024] = "";
	DIR *types = opendir("/sys/devices/system/cpu/types");
	struct dirent *de;
	while (types && (de = readdir(types))) {
		if (de->d_name[0] == '.' || !strstr(de->d_name, "atom")) {
			continue;
		}
		char path[NAME_MAX + 64], buf[1024];
		snprintf(path, sizeof(path), "/sys/devices/system/cpu/types/%s/cpulist", de->d_name);
		if (read_file(path, buf, sizeof(buf))) {
			size_t len = strlen(efficiency);
			if (len + strlen(buf) + 2 > sizeof(efficiency)) {
				continue; // a list longer than this computer has CPUs
			}
			snprintf(efficiency + len, sizeof(efficiency) - len, "%s%.*s", len ? "," : "",
				(int)(sizeof(efficiency) - len - 2), buf);
		}
	}
	if (types) {
		closedir(types);
	}

	// without named classes, the capacity tells them apart
	long capacities[CPU_MAX_CPUS];
	long best = 0;
	bool have_capacity = false;
	for (int cpu = 0; cpu < CPU_MAX_CPUS; cpu++) {
		char path[256], buf[64];
		snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpu_capacity", cpu);
		capacities[cpu] = read_file(path, buf, sizeof(buf)) ? atol(buf) : 0;
		if (capacities[cpu] > 0) {
			have_capacity = true;
			best = capacities[cpu] > best ? capacities[cpu] : best;
		}
	}

	for (int cpu = 0; cpu < CPU_MAX_CPUS; cpu++) {
		char path[256], siblings[256];
		snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/topology/thread_siblings_list",
			cpu);
		if (!read_file(path, siblings, sizeof(siblings))) {
			continue;
		}
		t->threads++;
		int count = cpulist_count(siblings);
		if (count > 1) {
			t->smt = true;
		}
		// the lowest of a group of siblings stands for the core
		bool primary = strtol(siblings, NULL, 10) == cpu;
		bool slow = efficiency[0] ? cpulist_contains(efficiency, cpu) :
			(have_capacity && best > 0 && capacities[cpu] > 0 && capacities[cpu] < best);
		if (slow) {
			t->eff_threads++;
			t->eff_cores += primary;
		} else {
			t->perf_threads++;
			t->perf_cores += primary;
		}
		t->cores += primary;
	}
	t->hybrid = t->eff_cores > 0 && t->perf_cores > 0;
}


struct cpu_state {
	unsigned long long last_total, last_idle;
	int usage;
	struct meter_history history;
};

static void cpu_update(struct widget *w) {
	struct cpu_state *s = ((struct poll_data *)w->data)->state;
	FILE *f = fopen("/proc/stat", "r");
	if (!f) {
		return;
	}
	unsigned long long user, nice, system, idle, iowait, irq, softirq, steal;
	int n = fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
		&user, &nice, &system, &idle, &iowait, &irq, &softirq, &steal);
	fclose(f);
	if (n < 8) {
		return;
	}
	unsigned long long idle_all = idle + iowait;
	unsigned long long total = user + nice + system + idle_all + irq + softirq + steal;
	if (s->last_total && total > s->last_total) {
		unsigned long long dt = total - s->last_total;
		unsigned long long di = idle_all - s->last_idle;
		s->usage = (int)(100 * (dt - di) / dt);
	}
	s->last_total = total;
	s->last_idle = idle_all;
	meter_push(&s->history, s->usage);
}

static void cpu_init(struct widget *w) {
	poll_init(w, 2, cpu_update, sizeof(struct cpu_state))->keep = KEEP_HISTORY;
}

static char *cpu_text(struct widget *w) {
	struct cpu_state *s = ((struct poll_data *)w->data)->state;
	char usage[16];
	snprintf(usage, sizeof(usage), "%d", s->usage);
	const char *values[] = { "usage", usage, NULL };
	return format_text(widget_conf(w, "format", "CPU {usage}%"), values);
}

static int cpu_measure(struct widget *w, struct render_ctx *ctx) {
	char *text = cpu_text(w);
	int width = meter_measure(w, ctx, text);
	free(text);
	return width;
}

static void cpu_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct cpu_state *s = ((struct poll_data *)w->data)->state;
	char *text = cpu_text(w);
	meter_render(w, ctx, b, text, s->usage, &s->history, false);
	free(text);
}

static bool cpu_sample(struct widget *w, struct widget_sample *out) {
	struct cpu_state *s = ((struct poll_data *)w->data)->state;
	meter_sample(w, out, s->usage, &s->history, false);
	snprintf(out->value, sizeof(out->value), "%d%%", s->usage);
	return true;
}

static bool cpu_click(struct widget *w, struct psurface *s, struct hotspot *hs,
		uint32_t button, double x, double y) {
	if (button != BTN_LEFT) {
		return false;
	}
	struct popup_anchor anchor = popup_anchor_for_bar(s, hs->box.x + hs->box.width, 0);
	anchor.right_align = true;
	flyout_cpu_toggle(w->panel, anchor, widget_conf(w, "task_manager", NULL));
	return true;
}

static char *cpu_tooltip(struct widget *w, struct hotspot *hs) {
	struct cpu_state *s = ((struct poll_data *)w->data)->state;
	static struct cpu_topology topology;
	if (!topology.loaded) {
		topology_load(&topology);
	}
	if (topology.hybrid) {
		return format_str("CPU usage: %d%%\n%d performance core%s (%d thread%s)\n"
			"%d efficiency core%s (%d thread%s)", s->usage,
			topology.perf_cores, topology.perf_cores == 1 ? "" : "s",
			topology.perf_threads, topology.perf_threads == 1 ? "" : "s",
			topology.eff_cores, topology.eff_cores == 1 ? "" : "s",
			topology.eff_threads, topology.eff_threads == 1 ? "" : "s");
	}
	if (topology.cores > 0) {
		return format_str("CPU usage: %d%%\n%d core%s, %d thread%s%s", s->usage,
			topology.cores, topology.cores == 1 ? "" : "s",
			topology.threads, topology.threads == 1 ? "" : "s",
			topology.smt ? " (two per core)" : "");
	}
	return format_str("CPU usage: %d%%", s->usage);
}

const struct widget_impl widget_cpu = {
	.type = "cpu",
	.init = cpu_init,
	.destroy = poll_destroy,
	.measure = cpu_measure,
	.render = cpu_render,
	.click = cpu_click,
	.tooltip = cpu_tooltip,
	.set_active = poll_set_active,
	.sample = cpu_sample,
};

/* ================= memory ================= */

struct mem_state {
	long long total_kb, available_kb;
	struct meter_history history;
};

static void memory_update(struct widget *w) {
	struct mem_state *s = ((struct poll_data *)w->data)->state;
	FILE *f = fopen("/proc/meminfo", "r");
	if (!f) {
		return;
	}
	char line[256];
	while (fgets(line, sizeof(line), f)) {
		sscanf(line, "MemTotal: %lld kB", &s->total_kb);
		sscanf(line, "MemAvailable: %lld kB", &s->available_kb);
	}
	fclose(f);
	long long used = s->total_kb - s->available_kb;
	meter_push(&s->history, s->total_kb ? (int)(used * 100 / s->total_kb) : 0);
}

static void memory_init(struct widget *w) {
	poll_init(w, 5, memory_update, sizeof(struct mem_state))->keep = KEEP_HISTORY;
}

static char *memory_text(struct widget *w) {
	struct mem_state *s = ((struct poll_data *)w->data)->state;
	long long used = s->total_kb - s->available_kb;
	char percent[16], used_gb[32], total_gb[32];
	snprintf(percent, sizeof(percent), "%lld", s->total_kb ? used * 100 / s->total_kb : 0);
	snprintf(used_gb, sizeof(used_gb), "%.1f", used / 1048576.0);
	snprintf(total_gb, sizeof(total_gb), "%.1f", s->total_kb / 1048576.0);
	const char *values[] = { "used_percent", percent, "used", used_gb, "total", total_gb, NULL };
	return format_text(widget_conf(w, "format", "RAM {used_percent}%"), values);
}

static int memory_measure(struct widget *w, struct render_ctx *ctx) {
	char *text = memory_text(w);
	int width = meter_measure(w, ctx, text);
	free(text);
	return width;
}

static void memory_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct mem_state *s = ((struct poll_data *)w->data)->state;
	char *text = memory_text(w);
	int percent = s->total_kb ? (int)((s->total_kb - s->available_kb) * 100 / s->total_kb) : 0;
	meter_render(w, ctx, b, text, percent, &s->history, false);
	free(text);
}

static bool memory_sample(struct widget *w, struct widget_sample *out) {
	struct mem_state *s = ((struct poll_data *)w->data)->state;
	long long used = s->total_kb - s->available_kb;
	int percent = s->total_kb ? (int)(used * 100 / s->total_kb) : 0;
	meter_sample(w, out, percent, &s->history, false);
	snprintf(out->value, sizeof(out->value), "%d%%", percent);
	snprintf(out->detail, sizeof(out->detail), "%.1f of %.1f GiB", used / 1048576.0,
		s->total_kb / 1048576.0);
	return true;
}

static bool memory_click(struct widget *w, struct psurface *s, struct hotspot *hs,
		uint32_t button, double x, double y) {
	if (button != BTN_LEFT) {
		return false;
	}
	struct popup_anchor anchor = popup_anchor_for_bar(s, hs->box.x + hs->box.width, 0);
	anchor.right_align = true;
	flyout_memory_toggle(w->panel, anchor, widget_conf(w, "task_manager", NULL));
	return true;
}

static char *memory_tooltip(struct widget *w, struct hotspot *hs) {
	struct mem_state *s = ((struct poll_data *)w->data)->state;
	return format_str("Memory: %.1f GiB of %.1f GiB used",
		(s->total_kb - s->available_kb) / 1048576.0, s->total_kb / 1048576.0);
}

const struct widget_impl widget_memory = {
	.type = "memory",
	.init = memory_init,
	.destroy = poll_destroy,
	.measure = memory_measure,
	.render = memory_render,
	.click = memory_click,
	.tooltip = memory_tooltip,
	.set_active = poll_set_active,
	.sample = memory_sample,
};

/* ================= disk ================= */

/*
 * Disk activity, like the drive lamp of a PC: the lamp lights up while the
 * watched disks move more than "threshold" KiB per second. "devices" picks
 * which disks are watched; without it every whole disk is (no partitions, no
 * loop or ram devices).
 */

#define DISK_MAX 16
#define DISK_DEFAULT_THRESHOLD 50 // KiB per second

struct disk_dev {
	char name[32];
	unsigned long long sectors; // read and written together, at the last sample
};

struct disk_state {
	struct disk_dev devices[DISK_MAX];
	int count;
	double kbps; // read and written together
	double rates[WIDGET_HISTORY]; // the last ones, for the chart
	int rate_pos;
	struct timespec sampled;
	bool sampled_once;
	bool busy;
};

static bool disk_wanted(struct widget *w, const char *name) {
	const char *list = widget_conf(w, "devices", NULL);
	if (!list || !*list) {
		return tw_disk_is_whole(TW_BLOCK_DIR, name);
	}
	size_t len = strlen(name);
	for (const char *p = list; *p;) {
		size_t n = strcspn(p, " ,\t");
		if (n == len && strncmp(p, name, n) == 0) {
			return true;
		}
		p += n;
		p += strspn(p, " ,\t");
	}
	return false;
}

static void disk_update(struct widget *w) {
	struct disk_state *s = ((struct poll_data *)w->data)->state;
	FILE *f = fopen("/proc/diskstats", "r");
	if (!f) {
		return;
	}
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	double seconds = s->sampled_once ? (now.tv_sec - s->sampled.tv_sec) +
		(now.tv_nsec - s->sampled.tv_nsec) / 1e9 : 0;
	unsigned long long moved = 0; // sectors since the last sample
	char line[512];
	while (fgets(line, sizeof(line), f)) {
		char name[32];
		unsigned long long reads, rmerged, sread, rms, writes, wmerged, swritten;
		if (sscanf(line, "%*u %*u %31s %llu %llu %llu %llu %llu %llu %llu", name, &reads,
				&rmerged, &sread, &rms, &writes, &wmerged, &swritten) != 8) {
			continue;
		}
		if (!disk_wanted(w, name)) {
			continue;
		}
		struct disk_dev *dev = NULL;
		for (int i = 0; i < s->count && !dev; i++) {
			if (strcmp(s->devices[i].name, name) == 0) {
				dev = &s->devices[i];
			}
		}
		if (!dev) {
			if (s->count == DISK_MAX) {
				continue;
			}
			dev = &s->devices[s->count++];
			snprintf(dev->name, sizeof(dev->name), "%s", name);
			dev->sectors = sread + swritten;
			continue; // the first sample only sets the starting point
		}
		unsigned long long sectors = sread + swritten;
		if (seconds > 0 && sectors >= dev->sectors) {
			moved += sectors - dev->sectors;
		}
		dev->sectors = sectors;
	}
	fclose(f);
	if (seconds > 0) {
		// a sector is 512 bytes, so two of them make a KiB
		s->kbps = moved / 2.0 / seconds;
	}
	s->sampled = now;
	s->sampled_once = true;
	int threshold = widget_conf_int(w, "threshold", DISK_DEFAULT_THRESHOLD);
	s->busy = s->kbps >= threshold;
	s->rates[s->rate_pos] = s->kbps;
	s->rate_pos = (s->rate_pos + 1) % WIDGET_HISTORY;
}

static void disk_init(struct widget *w) {
	poll_init(w, 1, disk_update, sizeof(struct disk_state))->keep = KEEP_RECORD;
}

static void disk_rate_text(double kbps, char *buffer, size_t size) {
	if (kbps >= 1024 * 1024) {
		snprintf(buffer, size, "%.1f GB/s", kbps / (1024 * 1024));
	} else if (kbps >= 1024) {
		snprintf(buffer, size, "%.1f MB/s", kbps / 1024);
	} else {
		snprintf(buffer, size, "%.0f kB/s", kbps);
	}
}

static char *disk_text(struct widget *w) {
	struct disk_state *s = ((struct poll_data *)w->data)->state;
	char rate[32], kb[32];
	disk_rate_text(s->kbps, rate, sizeof(rate));
	snprintf(kb, sizeof(kb), "%.0f", s->kbps);
	const char *values[] = { "rate", rate, "kbps", kb, NULL };
	return format_text(widget_conf(w, "format", ""), values);
}

static int disk_measure(struct widget *w, struct render_ctx *ctx) {
	char *text = disk_text(w);
	int width = text_item_measure(ctx, text, !text_icons(w, text));
	free(text);
	return width;
}

static void disk_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct disk_state *s = ((struct poll_data *)w->data)->state;
	double x = render_item_start(ctx, b);
	char *text = disk_text(w);
	uint32_t fg = widget_fg(ctx->panel, "disk");
	if (!text_icons(w, text)) {
		double size = glyph_size(ctx);
		// the lamp uses the accent color while the disks are busy
		uint32_t on = tw_theme_color(ctx->panel->theme, "disk.active_fg",
			tw_theme_color(ctx->panel->theme, "taskbar.indicator", 0x0078d4ff));
		ti_disk(ctx->panel, ctx->cairo, x, b.y + (b.height - size) / 2, size, s->busy,
			s->busy ? on : fg);
		x += size + 4;
	}
	if (text && *text) {
		pd_text(ctx->cairo, bar_font(ctx->panel), text, x, b.y,
			b.width - (x - b.x) - item_padding(ctx), b.height, fg, PD_LEFT);
	}
	free(text);
	psurface_add_hotspot(ctx->surface, b.x, b.y, b.width, b.height, w, 0, 0, NULL);
}

/* The chart is drawn against the busiest moment it shows, so a quiet disk still moves it. */
static bool disk_sample(struct widget *w, struct widget_sample *out) {
	struct disk_state *s = ((struct poll_data *)w->data)->state;
	double top = widget_conf_int(w, "threshold", DISK_DEFAULT_THRESHOLD) * 4.0;
	for (int i = 0; i < WIDGET_HISTORY; i++) {
		top = s->rates[i] > top ? s->rates[i] : top;
	}
	for (int i = 0; i < WIDGET_HISTORY; i++) {
		out->history[i] = (int)(s->rates[(s->rate_pos + i) % WIDGET_HISTORY] * 100 / top);
	}
	out->has_history = true;
	out->percent = (int)(s->kbps * 100 / top);
	out->warning = s->busy;
	disk_rate_text(s->kbps, out->value, sizeof(out->value));
	for (int i = 0; i < s->count; i++) {
		size_t len = strlen(out->detail);
		snprintf(out->detail + len, sizeof(out->detail) - len, "%s%s", len ? ", " : "",
			s->devices[i].name);
	}
	return true;
}

static char *disk_tooltip(struct widget *w, struct hotspot *hs) {
	struct disk_state *s = ((struct poll_data *)w->data)->state;
	char rate[32];
	disk_rate_text(s->kbps, rate, sizeof(rate));
	if (s->count == 0) {
		return format_str("No disk is being watched");
	}
	char names[256] = "";
	for (int i = 0; i < s->count; i++) {
		size_t len = strlen(names);
		snprintf(names + len, sizeof(names) - len, "%s%s", len ? ", " : "", s->devices[i].name);
	}
	return format_str("Disk activity: %s (%s)", rate, names);
}

const struct widget_impl widget_disk = {
	.type = "disk",
	.init = disk_init,
	.destroy = poll_destroy,
	.measure = disk_measure,
	.render = disk_render,
	.tooltip = disk_tooltip,
	.set_active = poll_set_active,
	.sample = disk_sample,
	.click = info_click,
};

/* ================= gpu ================= */

/*
 * How busy a graphics card is. AMD and some others report it in sysfs as
 * gpu_busy_percent; for the rest the widget runs the command in "command"
 * (e.g. nvidia-smi) and reads a number from its output. "device card1" picks
 * the card, otherwise the first one that reports anything is taken.
 */

struct gpu_state {
	int percent;
	char card[32];
	struct meter_history history;
	struct proc *running;
	struct widget *widget;
};

static bool gpu_read_sysfs(const char *card, int *percent) {
	char path[256], buf[64];
	snprintf(path, sizeof(path), "/sys/class/drm/%s/device/gpu_busy_percent", card);
	if (!read_file(path, buf, sizeof(buf))) {
		return false;
	}
	*percent = atoi(buf);
	return true;
}

static void gpu_command_done(void *data, const char *output) {
	struct widget *w = data;
	struct gpu_state *s = ((struct poll_data *)w->data)->state;
	s->running = NULL;
	const char *p = output;
	while (*p && (*p < '0' || *p > '9')) {
		p++;
	}
	if (*p) {
		s->percent = atoi(p);
		s->percent = s->percent < 0 ? 0 : s->percent > 100 ? 100 : s->percent;
	}
	meter_push(&s->history, s->percent);
	widget_set_dirty(w);
}

static void gpu_update(struct widget *w) {
	struct gpu_state *s = ((struct poll_data *)w->data)->state;
	s->widget = w;
	const char *command = widget_conf(w, "command", NULL);
	if (command) {
		if (!s->running) {
			s->running = proc_run(w->panel, command, false, NULL, gpu_command_done, w);
		}
		return;
	}
	const char *device = widget_conf(w, "device", NULL);
	if (device) {
		snprintf(s->card, sizeof(s->card), "%s", device);
	} else if (!s->card[0]) {
		for (int i = 0; i < 8 && !s->card[0]; i++) {
			char card[32];
			int percent;
			snprintf(card, sizeof(card), "card%d", i);
			if (gpu_read_sysfs(card, &percent)) {
				snprintf(s->card, sizeof(s->card), "%s", card);
			}
		}
	}
	if (s->card[0]) {
		gpu_read_sysfs(s->card, &s->percent);
	}
	meter_push(&s->history, s->percent);
}

static void gpu_init(struct widget *w) {
	poll_init(w, 2, gpu_update, sizeof(struct gpu_state))->keep = KEEP_RECORD;
}

static char *gpu_text(struct widget *w) {
	struct gpu_state *s = ((struct poll_data *)w->data)->state;
	char usage[16];
	snprintf(usage, sizeof(usage), "%d", s->percent);
	const char *values[] = { "usage", usage, NULL };
	return format_text(widget_conf(w, "format", "GPU {usage}%"), values);
}

static int gpu_measure(struct widget *w, struct render_ctx *ctx) {
	char *text = gpu_text(w);
	int width = meter_measure(w, ctx, text);
	free(text);
	return width;
}

static void gpu_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct gpu_state *s = ((struct poll_data *)w->data)->state;
	char *text = gpu_text(w);
	meter_render(w, ctx, b, text, s->percent, &s->history, false);
	free(text);
}

static bool gpu_sample(struct widget *w, struct widget_sample *out) {
	struct gpu_state *s = ((struct poll_data *)w->data)->state;
	meter_sample(w, out, s->percent, &s->history, false);
	snprintf(out->value, sizeof(out->value), "%d%%", s->percent);
	snprintf(out->detail, sizeof(out->detail), "%s", s->card);
	return true;
}

static char *gpu_tooltip(struct widget *w, struct hotspot *hs) {
	struct gpu_state *s = ((struct poll_data *)w->data)->state;
	return format_str("Graphics: %d%%%s%s", s->percent, s->card[0] ? " on " : "", s->card);
}

const struct widget_impl widget_gpu = {
	.type = "gpu",
	.init = gpu_init,
	.destroy = poll_destroy,
	.measure = gpu_measure,
	.render = gpu_render,
	.tooltip = gpu_tooltip,
	.set_active = poll_set_active,
	.click = info_click,
	.sample = gpu_sample,
};

/* ================= net ================= */

/*
 * What goes through a network interface. "device wlan0" picks it, otherwise
 * the busiest one is followed. The graph and the bar are drawn against
 * "max_rate" (KiB per second) so they have a scale.
 */

struct nm_state {
	char device[32];
	unsigned long long rx, tx;
	double rx_rate, tx_rate; // KiB per second
	struct timespec sampled;
	bool sampled_once;
	struct meter_history history;
	double down[METER_HISTORY], up[METER_HISTORY]; // bytes per second, for the chart
	int rate_pos;
};

static bool nm_counters(const char *device, unsigned long long *rx, unsigned long long *tx) {
	char path[256], buf[64];
	if (snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/rx_bytes", device) >=
			(int)sizeof(path) || !read_file(path, buf, sizeof(buf))) {
		return false;
	}
	*rx = strtoull(buf, NULL, 10);
	snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/tx_bytes", device);
	*tx = read_file(path, buf, sizeof(buf)) ? strtoull(buf, NULL, 10) : 0;
	return true;
}

/* The interface carrying the most, ignoring loopback and down ones. */
static void nm_pick_device(struct nm_state *s) {
	DIR *dir = opendir("/sys/class/net");
	struct dirent *de;
	unsigned long long best = 0;
	while (dir && (de = readdir(dir))) {
		if (de->d_name[0] == '.' || strcmp(de->d_name, "lo") == 0) {
			continue;
		}
		char path[NAME_MAX + 64], buf[64];
		snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", de->d_name);
		if (read_file(path, buf, sizeof(buf)) && strcmp(buf, "up") != 0) {
			continue;
		}
		unsigned long long rx = 0, tx = 0;
		if (nm_counters(de->d_name, &rx, &tx) && rx + tx >= best) {
			best = rx + tx;
			snprintf(s->device, sizeof(s->device), "%.*s", (int)sizeof(s->device) - 1,
				de->d_name);
		}
	}
	if (dir) {
		closedir(dir);
	}
}

static void nm_update(struct widget *w) {
	struct nm_state *s = ((struct poll_data *)w->data)->state;
	const char *device = widget_conf(w, "device", NULL);
	if (device) {
		snprintf(s->device, sizeof(s->device), "%s", device);
	} else {
		nm_pick_device(s);
	}
	unsigned long long rx = 0, tx = 0;
	if (!s->device[0] || !nm_counters(s->device, &rx, &tx)) {
		return;
	}
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	double seconds = s->sampled_once ? (now.tv_sec - s->sampled.tv_sec) +
		(now.tv_nsec - s->sampled.tv_nsec) / 1e9 : 0;
	if (seconds > 0 && rx >= s->rx && tx >= s->tx) {
		s->rx_rate = (rx - s->rx) / 1024.0 / seconds;
		s->tx_rate = (tx - s->tx) / 1024.0 / seconds;
	}
	s->rx = rx;
	s->tx = tx;
	s->sampled = now;
	s->sampled_once = true;
	int max = widget_conf_int(w, "max_rate", 12500);
	double total = s->rx_rate + s->tx_rate;
	meter_push(&s->history, max > 0 ? (int)(total * 100 / max) : 0);
	s->down[s->rate_pos] = s->rx_rate * 1024;
	s->up[s->rate_pos] = s->tx_rate * 1024;
	s->rate_pos = (s->rate_pos + 1) % METER_HISTORY;
}

static void nm_init(struct widget *w) {
	poll_init(w, 2, nm_update, sizeof(struct nm_state))->keep = KEEP_RECORD;
}

static void nm_rate_text(double kbps, char *buffer, size_t size) {
	if (kbps >= 1024) {
		snprintf(buffer, size, "%.1f MB/s", kbps / 1024);
	} else {
		snprintf(buffer, size, "%.0f kB/s", kbps);
	}
}

static char *nm_text(struct widget *w) {
	struct nm_state *s = ((struct poll_data *)w->data)->state;
	char down[32], up[32], total[32];
	nm_rate_text(s->rx_rate, down, sizeof(down));
	nm_rate_text(s->tx_rate, up, sizeof(up));
	nm_rate_text(s->rx_rate + s->tx_rate, total, sizeof(total));
	const char *values[] = { "down", down, "up", up, "total", total,
		"device", s->device, NULL };
	return format_text(widget_conf(w, "format", "↓ {down} ↑ {up}"), values);
}

static int nm_measure(struct widget *w, struct render_ctx *ctx) {
	char *text = nm_text(w);
	int width = meter_measure(w, ctx, text);
	free(text);
	return width;
}

static void nm_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct nm_state *s = ((struct poll_data *)w->data)->state;
	char *text = nm_text(w);
	int max = widget_conf_int(w, "max_rate", 12500);
	double total = s->rx_rate + s->tx_rate;
	meter_render(w, ctx, b, text, max > 0 ? (int)(total * 100 / max) : 0, &s->history, false);
	free(text);
}

static bool nm_sample(struct widget *w, struct widget_sample *out) {
	struct nm_state *s = ((struct poll_data *)w->data)->state;
	int max = widget_conf_int(w, "max_rate", 12500);
	double total = s->rx_rate + s->tx_rate;
	meter_sample(w, out, max > 0 ? (int)(total * 100 / max) : 0, &s->history, false);
	char down[32], up[32];
	nm_rate_text(s->rx_rate, down, sizeof(down));
	nm_rate_text(s->tx_rate, up, sizeof(up));
	out->series_count = 2;
	out->series_rate = true;
	for (int i = 0; i < METER_HISTORY; i++) {
		out->series[0][i] = s->down[(s->rate_pos + i) % METER_HISTORY];
		out->series[1][i] = s->up[(s->rate_pos + i) % METER_HISTORY];
	}
	snprintf(out->series_name[0], sizeof(out->series_name[0]), "Down");
	snprintf(out->series_name[1], sizeof(out->series_name[1]), "Up");
	snprintf(out->value, sizeof(out->value), "↓ %s", down);
	snprintf(out->detail, sizeof(out->detail), "↑ %s%s%s", up, s->device[0] ? " · " : "",
		s->device);
	return true;
}

static char *nm_tooltip(struct widget *w, struct hotspot *hs) {
	struct nm_state *s = ((struct poll_data *)w->data)->state;
	char down[32], up[32];
	nm_rate_text(s->rx_rate, down, sizeof(down));
	nm_rate_text(s->tx_rate, up, sizeof(up));
	return format_str("%s\nDown %s\nUp %s", s->device[0] ? s->device : "No interface", down, up);
}

const struct widget_impl widget_net = {
	.type = "net",
	.init = nm_init,
	.destroy = poll_destroy,
	.measure = nm_measure,
	.render = nm_render,
	.tooltip = nm_tooltip,
	.set_active = poll_set_active,
	.click = info_click,
	.sample = nm_sample,
};

/* ================= storage ================= */

/* How full a file system is. "path /home" picks it, default is "/". */

struct storage_state {
	char path[256];
	int percent;
	double used_gb, total_gb;
	struct meter_history history;
};

static void storage_update(struct widget *w) {
	struct storage_state *s = ((struct poll_data *)w->data)->state;
	snprintf(s->path, sizeof(s->path), "%s", widget_conf(w, "path", "/"));
	struct statvfs st;
	if (statvfs(s->path, &st) != 0 || st.f_blocks == 0) {
		return;
	}
	double total = (double)st.f_blocks * st.f_frsize;
	double free_bytes = (double)st.f_bavail * st.f_frsize;
	s->total_gb = total / (1024.0 * 1024 * 1024);
	s->used_gb = (total - free_bytes) / (1024.0 * 1024 * 1024);
	s->percent = total > 0 ? (int)((total - free_bytes) * 100 / total) : 0;
	meter_push(&s->history, s->percent);
}

static void storage_init(struct widget *w) {
	poll_init(w, 30, storage_update, sizeof(struct storage_state));
}

static char *storage_text(struct widget *w) {
	struct storage_state *s = ((struct poll_data *)w->data)->state;
	char percent[16], used[32], total[32], freed[32];
	snprintf(percent, sizeof(percent), "%d", s->percent);
	snprintf(used, sizeof(used), "%.1f", s->used_gb);
	snprintf(total, sizeof(total), "%.1f", s->total_gb);
	snprintf(freed, sizeof(freed), "%.1f", s->total_gb - s->used_gb);
	const char *values[] = { "used_percent", percent, "used", used, "total", total,
		"free", freed, "path", s->path, NULL };
	return format_text(widget_conf(w, "format", "{path} {used_percent}%"), values);
}

static int storage_measure(struct widget *w, struct render_ctx *ctx) {
	char *text = storage_text(w);
	int width = meter_measure(w, ctx, text);
	free(text);
	return width;
}

static void storage_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct storage_state *s = ((struct poll_data *)w->data)->state;
	char *text = storage_text(w);
	meter_render(w, ctx, b, text, s->percent, &s->history, false);
	free(text);
}

static bool storage_sample(struct widget *w, struct widget_sample *out) {
	struct storage_state *s = ((struct poll_data *)w->data)->state;
	meter_sample(w, out, s->percent, &s->history, false);
	snprintf(out->value, sizeof(out->value), "%d%%", s->percent);
	snprintf(out->detail, sizeof(out->detail), "%.0f of %.0f GiB · %.40s", s->used_gb,
		s->total_gb, s->path);
	return true;
}

static char *storage_tooltip(struct widget *w, struct hotspot *hs) {
	struct storage_state *s = ((struct poll_data *)w->data)->state;
	return format_str("%s\n%.1f GiB of %.1f GiB used (%d%%)", s->path, s->used_gb,
		s->total_gb, s->percent);
}

const struct widget_impl widget_storage = {
	.type = "storage",
	.init = storage_init,
	.destroy = poll_destroy,
	.measure = storage_measure,
	.render = storage_render,
	.tooltip = storage_tooltip,
	.set_active = poll_set_active,
	.click = info_click,
	.sample = storage_sample,
};

/* ================= power ================= */

/*
 * What the computer is drawing, from the battery. Some report the power
 * straight away, others the current and the voltage it is drawn at.
 */

struct power_state {
	char device[32];
	double watts;
	bool charging;
	struct meter_history history;
};

static void power_update(struct widget *w) {
	struct power_state *s = ((struct poll_data *)w->data)->state;
	const char *device = widget_conf(w, "device", NULL);
	DIR *dir = opendir("/sys/class/power_supply");
	struct dirent *de;
	s->watts = 0;
	while (dir && (de = readdir(dir))) {
		if (de->d_name[0] == '.' || (device && strcmp(de->d_name, device) != 0)) {
			continue;
		}
		char path[512], buf[64];
		snprintf(path, sizeof(path), "/sys/class/power_supply/%s/type", de->d_name);
		if (!read_file(path, buf, sizeof(buf)) || strcmp(buf, "Battery") != 0) {
			continue;
		}
		double micro_watts = 0;
		snprintf(path, sizeof(path), "/sys/class/power_supply/%s/power_now", de->d_name);
		if (read_file(path, buf, sizeof(buf))) {
			micro_watts = atof(buf);
		} else {
			snprintf(path, sizeof(path), "/sys/class/power_supply/%s/current_now", de->d_name);
			double current = read_file(path, buf, sizeof(buf)) ? atof(buf) : 0;
			snprintf(path, sizeof(path), "/sys/class/power_supply/%s/voltage_now", de->d_name);
			double voltage = read_file(path, buf, sizeof(buf)) ? atof(buf) : 0;
			micro_watts = current * voltage / 1e6;
		}
		if (micro_watts <= 0) {
			continue;
		}
		s->watts = micro_watts / 1e6;
		snprintf(path, sizeof(path), "/sys/class/power_supply/%s/status", de->d_name);
		s->charging = read_file(path, buf, sizeof(buf)) && strcmp(buf, "Charging") == 0;
		snprintf(s->device, sizeof(s->device), "%.*s", (int)sizeof(s->device) - 1,
				de->d_name);
		break;
	}
	if (dir) {
		closedir(dir);
	}
	int max = widget_conf_int(w, "max_watts", 60);
	meter_push(&s->history, max > 0 ? (int)(s->watts * 100 / max) : 0);
}

static void power_init(struct widget *w) {
	poll_init(w, 5, power_update, sizeof(struct power_state))->keep = KEEP_RECORD;
}

static char *power_text(struct widget *w) {
	struct power_state *s = ((struct poll_data *)w->data)->state;
	char watts[32];
	snprintf(watts, sizeof(watts), "%.1f", s->watts);
	const char *values[] = { "watts", watts, NULL };
	return format_text(widget_conf(w, "format", "{watts} W"), values);
}

static int power_measure(struct widget *w, struct render_ctx *ctx) {
	char *text = power_text(w);
	int width = meter_measure(w, ctx, text);
	free(text);
	return width;
}

static void power_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct power_state *s = ((struct poll_data *)w->data)->state;
	char *text = power_text(w);
	int max = widget_conf_int(w, "max_watts", 60);
	meter_render(w, ctx, b, text, max > 0 ? (int)(s->watts * 100 / max) : 0, &s->history, false);
	free(text);
}

static bool power_sample(struct widget *w, struct widget_sample *out) {
	struct power_state *s = ((struct poll_data *)w->data)->state;
	int max = widget_conf_int(w, "max_watts", 60);
	meter_sample(w, out, max > 0 ? (int)(s->watts * 100 / max) : 0, &s->history, false);
	snprintf(out->value, sizeof(out->value), "%.1f W", s->watts);
	snprintf(out->detail, sizeof(out->detail), "%s", s->watts <= 0 ? "No reading" :
		s->charging ? "Charging" : "Drawn now");
	return true;
}

static char *power_tooltip(struct widget *w, struct hotspot *hs) {
	struct power_state *s = ((struct poll_data *)w->data)->state;
	if (s->watts <= 0) {
		return format_str("No power reading");
	}
	return format_str("%s %.1f W%s", s->charging ? "Charging at" : "Drawing", s->watts,
		s->device[0] ? "" : "");
}

const struct widget_impl widget_power = {
	.type = "power",
	.init = power_init,
	.destroy = poll_destroy,
	.measure = power_measure,
	.render = power_render,
	.tooltip = power_tooltip,
	.set_active = poll_set_active,
	.click = info_click,
	.sample = power_sample,
};

/* ================= battery ================= */

struct battery_state {
	bool present;
	int capacity;
	char status[32];
	char device[256];
};

static void battery_update(struct widget *w) {
	struct battery_state *s = ((struct poll_data *)w->data)->state;
	const char *device = widget_conf(w, "device", NULL);
	s->present = false;
	const char *root = tw_power_supply_dir();
	DIR *dir = opendir(root);
	if (!dir) {
		return;
	}
	struct dirent *de;
	while ((de = readdir(dir))) {
		if (de->d_name[0] == '.' || (device && strcmp(de->d_name, device) != 0)) {
			continue;
		}
		char path[512], buf[64];
		snprintf(path, sizeof(path), "%s/%s/type", root, de->d_name);
		if (!read_file(path, buf, sizeof(buf)) || strcmp(buf, "Battery") != 0) {
			continue;
		}
		snprintf(path, sizeof(path), "%s/%s/capacity", root, de->d_name);
		if (!read_file(path, buf, sizeof(buf))) {
			// batteries of wireless mice and keyboards report no percentage;
			// keep looking, the battery of the computer comes later
			continue;
		}
		s->capacity = atoi(buf);
		s->present = true;
		snprintf(path, sizeof(path), "%s/%s/status", root, de->d_name);
		if (!read_file(path, s->status, sizeof(s->status))) {
			s->status[0] = '\0';
		}
		snprintf(s->device, sizeof(s->device), "%.*s", (int)sizeof(s->device) - 1,
				de->d_name);
		break;
	}
	closedir(dir);
}

static void battery_init(struct widget *w) {
	poll_init(w, 30, battery_update, sizeof(struct battery_state));
}

static char *battery_text(struct widget *w, bool *icons_in_text) {
	struct battery_state *s = ((struct poll_data *)w->data)->state;
	const char *format = NULL;
	if (strcmp(s->status, "Charging") == 0) {
		format = widget_conf(w, "format_charging", NULL);
	} else if (strcmp(s->status, "Full") == 0) {
		format = widget_conf(w, "format_full", NULL);
	} else if (strcmp(s->status, "Not charging") == 0) {
		format = widget_conf(w, "format_plugged", NULL);
	}
	if (!format) {
		format = widget_conf(w, "format", NULL);
	}
	*icons_in_text = text_icons(w, format);
	if (!format) {
		return NULL;
	}
	char capacity[16], icon[64];
	snprintf(capacity, sizeof(capacity), "%d", s->capacity);
	level_icon(w, s->capacity, icon, sizeof(icon));
	const char *values[] = { "capacity", capacity, "status", s->status, "icon", icon, NULL };
	return format_text(format, values);
}

static int battery_measure(struct widget *w, struct render_ctx *ctx) {
	struct battery_state *s = ((struct poll_data *)w->data)->state;
	if (!s->present) {
		return 0;
	}
	bool icons_in_text;
	char *text = battery_text(w, &icons_in_text);
	int width = text_item_measure(ctx, text, !icons_in_text);
	free(text);
	return width;
}

static void battery_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct battery_state *s = ((struct poll_data *)w->data)->state;
	double x = render_item_start(ctx, b);
	uint32_t fg = meter_fg(w, ctx, s->capacity, true);
	bool icons_in_text;
	char *text = battery_text(w, &icons_in_text);
	if (!icons_in_text) {
		int g = glyph_size(ctx);
		ti_battery(ctx->panel, ctx->cairo, x, b.y + (b.height - g) / 2.0, g, s->capacity,
			strcmp(s->status, "Charging") == 0, fg);
		x += g + 4;
	}
	if (text) {
		pd_text(ctx->cairo, bar_font(ctx->panel), text, x, b.y, b.x + b.width - x,
			b.height, fg, PD_LEFT);
		free(text);
	}
	psurface_add_hotspot(ctx->surface, b.x, b.y, b.width, b.height, w, 0, 0, NULL);
}


/* Battery and brightness open the power flyout. */
static bool power_click(struct widget *w, struct psurface *s, struct hotspot *hs,
		uint32_t button, double x, double y) {
	if (button != BTN_LEFT) {
		return false;
	}
	struct popup_anchor anchor = popup_anchor_for_bar(s, hs->box.x + hs->box.width, 0);
	anchor.right_align = true;
	if (opens_quick_settings(w)) {
		quicksettings_toggle(w->panel, anchor);
		return true;
	}
	flyout_power_toggle(w->panel, anchor, widget_conf(w, "settings", NULL));
	return true;
}

static bool battery_sample(struct widget *w, struct widget_sample *out) {
	struct battery_state *s = ((struct poll_data *)w->data)->state;
	if (!s->present) {
		return false;
	}
	meter_sample(w, out, s->capacity, NULL, true);
	snprintf(out->value, sizeof(out->value), "%d%%", s->capacity);
	snprintf(out->detail, sizeof(out->detail), "%s", s->status);
	return true;
}

static char *battery_tooltip(struct widget *w, struct hotspot *hs) {
	struct battery_state *s = ((struct poll_data *)w->data)->state;
	return format_str("Battery: %d%% (%s)%s", s->capacity, s->status,
		w->panel->state.keep_awake ? ", kept awake" : "");
}

const struct widget_impl widget_battery = {
	.type = "battery",
	.init = battery_init,
	.destroy = poll_destroy,
	.measure = battery_measure,
	.render = battery_render,
	.click = power_click,
	.tooltip = battery_tooltip,
	.set_active = poll_set_active,
	.sample = battery_sample,
};

/* ================= network ================= */

struct net_state {
	bool connected;
	bool wireless;
	int quality; // 0..100
	char iface[256];
	char address[64];
};

static void network_update(struct widget *w) {
	struct net_state *s = ((struct poll_data *)w->data)->state;
	const char *wanted = widget_conf(w, "interface", NULL);
	memset(s, 0, sizeof(*s));
	DIR *dir = opendir("/sys/class/net");
	if (!dir) {
		return;
	}
	struct dirent *de;
	while ((de = readdir(dir))) {
		if (de->d_name[0] == '.' || strcmp(de->d_name, "lo") == 0) {
			continue;
		}
		if (wanted && strcmp(de->d_name, wanted) != 0) {
			continue;
		}
		char path[512], buf[64];
		snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", de->d_name);
		if (!read_file(path, buf, sizeof(buf))) {
			continue;
		}
		bool up = strcmp(buf, "up") == 0;
		snprintf(path, sizeof(path), "/sys/class/net/%s/wireless", de->d_name);
		bool wireless = access(path, F_OK) == 0;
		snprintf(path, sizeof(path), "/sys/class/net/%s/device", de->d_name);
		bool physical = access(path, F_OK) == 0;
		if (!physical && !wanted) {
			continue; // skip bridges, docker, veth...
		}
		if (!s->iface[0] || (up && !s->connected)) {
			snprintf(s->iface, sizeof(s->iface), "%s", de->d_name);
			s->connected = up;
			s->wireless = wireless;
		}
	}
	closedir(dir);
	if (s->wireless) {
		FILE *f = fopen("/proc/net/wireless", "r");
		char line[256];
		while (f && fgets(line, sizeof(line), f)) {
			char name[64];
			double quality;
			if (sscanf(line, " %63[^:]: %*d %lf", name, &quality) == 2 &&
					strcmp(name, s->iface) == 0) {
				s->quality = (int)(quality * 100 / 70);
			}
		}
		if (f) {
			fclose(f);
		}
	}
	struct ifaddrs *addrs;
	if (s->connected && getifaddrs(&addrs) == 0) {
		for (struct ifaddrs *a = addrs; a; a = a->ifa_next) {
			if (a->ifa_addr && a->ifa_addr->sa_family == AF_INET &&
					strcmp(a->ifa_name, s->iface) == 0) {
				inet_ntop(AF_INET, &((struct sockaddr_in *)a->ifa_addr)->sin_addr,
					s->address, sizeof(s->address));
				break;
			}
		}
		freeifaddrs(addrs);
	}
}

static void network_init(struct widget *w) {
	poll_init(w, 5, network_update, sizeof(struct net_state));
}

static char *network_text(struct widget *w, bool *icons_in_text) {
	struct net_state *s = ((struct poll_data *)w->data)->state;
	const char *format = NULL;
	if (!s->connected) {
		format = widget_conf(w, "format_disconnected", NULL);
	} else if (!s->wireless) {
		format = widget_conf(w, "format_ethernet", NULL);
	}
	if (!format) {
		format = widget_conf(w, "format", NULL);
	}
	*icons_in_text = text_icons(w, format);
	if (!format) {
		return NULL;
	}
	char quality[16], icon[64];
	snprintf(quality, sizeof(quality), "%d", s->quality);
	level_icon(w, s->connected ? s->quality : 0, icon, sizeof(icon));
	const char *values[] = { "quality", quality, "iface", s->iface, "address", s->address,
		"icon", icon, NULL };
	return format_text(format, values);
}

static int network_measure(struct widget *w, struct render_ctx *ctx) {
	struct net_state *s = ((struct poll_data *)w->data)->state;
	if (!s->iface[0]) {
		return 0;
	}
	bool icons_in_text;
	char *text = network_text(w, &icons_in_text);
	int width = text_item_measure(ctx, text, !icons_in_text);
	free(text);
	return width;
}

static void network_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct net_state *s = ((struct poll_data *)w->data)->state;
	double x = render_item_start(ctx, b);
	uint32_t fg = widget_fg(ctx->panel, "network");
	bool icons_in_text;
	char *text = network_text(w, &icons_in_text);
	if (!icons_in_text) {
		int g = glyph_size(ctx);
		int bars = s->quality > 75 ? 4 : s->quality > 50 ? 3 : s->quality > 25 ? 2 : 1;
		ti_network(ctx->panel, ctx->cairo, x, b.y + (b.height - g) / 2.0, g, bars, s->wireless,
			s->connected, fg);
		x += g + 4;
	}
	if (text) {
		pd_text(ctx->cairo, bar_font(ctx->panel), text, x, b.y, b.x + b.width - x, b.height,
			fg, PD_LEFT);
		free(text);
	}
	psurface_add_hotspot(ctx->surface, b.x, b.y, b.width, b.height, w, 0, 0, NULL);
}

static bool network_sample(struct widget *w, struct widget_sample *out) {
	struct net_state *s = ((struct poll_data *)w->data)->state;
	meter_sample(w, out, !s->connected ? 0 : s->wireless ? s->quality : 100, NULL, false);
	snprintf(out->value, sizeof(out->value), "%s", !s->connected ? "Offline" :
		s->wireless ? "Wi-Fi" : "Cable");
	snprintf(out->detail, sizeof(out->detail), "%.24s%s%.48s", s->iface,
		s->address[0] ? " · " : "", s->address);
	return true;
}

static char *network_tooltip(struct widget *w, struct hotspot *hs) {
	struct net_state *s = ((struct poll_data *)w->data)->state;
	if (!s->connected) {
		return format_str("%s: not connected", s->iface);
	}
	if (s->wireless) {
		return format_str("%s: %s (signal %d%%)", s->iface, s->address, s->quality);
	}
	return format_str("%s: %s", s->iface, s->address);
}

static bool network_click(struct widget *w, struct psurface *s, struct hotspot *hs,
		uint32_t button, double x, double y) {
	if (button != BTN_LEFT) {
		return false;
	}
	struct popup_anchor anchor = popup_anchor_for_bar(s, hs->box.x + hs->box.width, 0);
	anchor.right_align = true;
	if (opens_quick_settings(w)) {
		quicksettings_toggle(w->panel, anchor);
		return true;
	}
	flyout_network_toggle(w->panel, anchor, widget_conf(w, "settings", TW_NETWORK_SETTINGS));
	return true;
}

const struct widget_impl widget_network = {
	.type = "network",
	.init = network_init,
	.destroy = poll_destroy,
	.measure = network_measure,
	.render = network_render,
	.click = network_click,
	.tooltip = network_tooltip,
	.set_active = poll_set_active,
	.sample = network_sample,
};

/* ================= bluetooth ================= */

/*
 * What BlueZ says, kept by bluetooth.c, which draws the bars again when that
 * changes: nothing to poll here. Like the network icon without a network
 * device, the icon takes no room while there is no adapter or no bluetoothd.
 */

/* The number of connected devices; *name is the first one's, or NULL. */
static int bluetooth_connected(const char **name) {
	int count = 0;
	*name = NULL;
	list_t *devices = bt_devices();
	for (int i = 0; devices && i < devices->length; i++) {
		struct bt_device *d = devices->items[i];
		if (d->connected) {
			if (!*name) {
				*name = d->name ? d->name : d->address;
			}
			count++;
		}
	}
	return count;
}

static char *bluetooth_text(struct widget *w, bool *icons_in_text) {
	const char *device;
	int connected = bluetooth_connected(&device);
	const char *format = NULL;
	if (!bt_powered()) {
		format = widget_conf(w, "format_off", NULL);
	} else if (connected > 0) {
		format = widget_conf(w, "format_connected", NULL);
	}
	if (!format) {
		format = widget_conf(w, "format", NULL);
	}
	*icons_in_text = text_icons(w, format);
	if (!format) {
		return NULL;
	}
	char count[16], icon[64];
	snprintf(count, sizeof(count), "%d", connected);
	// the list goes off, on, connected
	level_icon(w, !bt_powered() ? 0 : connected > 0 ? 100 : 50, icon, sizeof(icon));
	const char *values[] = { "count", count, "device", device ? device : "", "icon", icon, NULL };
	return format_text(format, values);
}

static int bluetooth_measure(struct widget *w, struct render_ctx *ctx) {
	if (!bt_available()) {
		return 0;
	}
	bool icons_in_text;
	char *text = bluetooth_text(w, &icons_in_text);
	int width = text_item_measure(ctx, text, !icons_in_text);
	free(text);
	return width;
}

static void bluetooth_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	const char *device;
	int connected = bluetooth_connected(&device);
	double x = render_item_start(ctx, b);
	uint32_t fg = widget_fg(ctx->panel, "bluetooth");
	bool icons_in_text;
	char *text = bluetooth_text(w, &icons_in_text);
	if (!icons_in_text) {
		int g = glyph_size(ctx);
		ti_bluetooth(ctx->panel, ctx->cairo, x, b.y + (b.height - g) / 2.0, g, bt_powered(),
			connected > 0, fg);
		x += g + 4;
	}
	if (text) {
		pd_text(ctx->cairo, bar_font(ctx->panel), text, x, b.y, b.x + b.width - x, b.height,
			fg, PD_LEFT);
		free(text);
	}
	psurface_add_hotspot(ctx->surface, b.x, b.y, b.width, b.height, w, 0, 0, NULL);
}

static bool bluetooth_sample(struct widget *w, struct widget_sample *out) {
	if (!bt_available()) {
		return false;
	}
	const char *device;
	int connected = bluetooth_connected(&device);
	snprintf(out->value, sizeof(out->value), "%s", !bt_powered() ? "Off" :
		connected > 0 ? "Connected" : "On");
	if (bt_powered() && connected > 1) {
		snprintf(out->detail, sizeof(out->detail), "%d devices", connected);
	} else if (bt_powered() && device) {
		snprintf(out->detail, sizeof(out->detail), "%s", device);
	}
	return true;
}

static char *bluetooth_tooltip(struct widget *w, struct hotspot *hs) {
	const char *device;
	int connected = bluetooth_connected(&device);
	if (!bt_powered()) {
		return strdup("Bluetooth: off");
	}
	if (connected > 1) {
		return format_str("Bluetooth: %d devices connected", connected);
	}
	if (connected == 1 && device) {
		return format_str("Bluetooth: connected to %s", device);
	}
	return strdup("Bluetooth: on");
}

static bool bluetooth_click(struct widget *w, struct psurface *s, struct hotspot *hs,
		uint32_t button, double x, double y) {
	if (button != BTN_LEFT) {
		return false;
	}
	struct popup_anchor anchor = popup_anchor_for_bar(s, hs->box.x + hs->box.width, 0);
	anchor.right_align = true;
	if (opens_quick_settings(w)) {
		quicksettings_toggle(w->panel, anchor);
		return true;
	}
	flyout_bluetooth_toggle(w->panel, anchor);
	return true;
}

const struct widget_impl widget_bluetooth = {
	.type = "bluetooth",
	.measure = bluetooth_measure,
	.render = bluetooth_render,
	.click = bluetooth_click,
	.tooltip = bluetooth_tooltip,
	.sample = bluetooth_sample,
};

/* ================= brightness ================= */

struct brightness_state {
	bool present;
	int percent;
};

static void brightness_update(struct widget *w) {
	struct brightness_state *s = ((struct poll_data *)w->data)->state;
	s->present = false;
	DIR *dir = opendir("/sys/class/backlight");
	if (!dir) {
		return;
	}
	struct dirent *de;
	while ((de = readdir(dir))) {
		if (de->d_name[0] == '.') {
			continue;
		}
		char path[512], cur[32], max[32];
		snprintf(path, sizeof(path), "/sys/class/backlight/%s/brightness", de->d_name);
		bool ok = read_file(path, cur, sizeof(cur));
		snprintf(path, sizeof(path), "/sys/class/backlight/%s/max_brightness", de->d_name);
		ok = ok && read_file(path, max, sizeof(max));
		if (ok && atoi(max) > 0) {
			// with the backlight at full, the gamma boost of the night light up to 130
			s->percent = tw_brightness_shown(atoi(cur) * 100 / atoi(max));
			s->present = true;
			break;
		}
	}
	closedir(dir);
}

static void brightness_init(struct widget *w) {
	poll_init(w, 10, brightness_update, sizeof(struct brightness_state));
}

static char *brightness_text(struct widget *w, bool *icons_in_text) {
	struct brightness_state *s = ((struct poll_data *)w->data)->state;
	const char *format = widget_conf(w, "format", NULL);
	*icons_in_text = text_icons(w, format);
	if (!format) {
		return NULL;
	}
	char percent[16], icon[64];
	snprintf(percent, sizeof(percent), "%d", s->percent);
	level_icon(w, s->percent, icon, sizeof(icon));
	const char *values[] = { "percent", percent, "icon", icon, NULL };
	return format_text(format, values);
}

static int brightness_measure(struct widget *w, struct render_ctx *ctx) {
	struct brightness_state *s = ((struct poll_data *)w->data)->state;
	if (!s->present) {
		return 0;
	}
	bool icons_in_text;
	char *text = brightness_text(w, &icons_in_text);
	int width = text_item_measure(ctx, text, !icons_in_text);
	free(text);
	return width;
}

static void brightness_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	double x = render_item_start(ctx, b);
	uint32_t fg = widget_fg(ctx->panel, "brightness");
	bool icons_in_text;
	char *text = brightness_text(w, &icons_in_text);
	if (!icons_in_text) {
		int g = glyph_size(ctx);
		ti_brightness(ctx->panel, ctx->cairo, x, b.y + (b.height - g) / 2.0, g, fg);
		x += g + 4;
	}
	if (text) {
		pd_text(ctx->cairo, bar_font(ctx->panel), text, x, b.y, b.x + b.width - x, b.height,
			fg, PD_LEFT);
		free(text);
	}
	psurface_add_hotspot(ctx->surface, b.x, b.y, b.width, b.height, w, 0, 0, NULL);
}

static bool brightness_scroll(struct widget *w, struct psurface *s, struct hotspot *hs,
		int direction) {
	struct brightness_state *b = ((struct poll_data *)w->data)->state;
	// like the brightness keys: in steps of 5 from what is shown (0 at the lowest, never
	// off), on past 100% into the boost of the night light
	int max = tw_boost_available() ? TW_BOOST_MAX : 100;
	int target = b->percent + (direction < 0 ? 5 : -5);
	target = target < 0 ? 0 : target > max ? max : target;
	int backlight = tw_brightness_split(target);
	char cmd[64];
	snprintf(cmd, sizeof(cmd), "brightnessctl -q set %d%%", backlight);
	proc_spawn(cmd);
	brightness_update(w);
	widget_set_dirty(w);
	return true;
}

static bool brightness_sample(struct widget *w, struct widget_sample *out) {
	struct brightness_state *s = ((struct poll_data *)w->data)->state;
	if (!s->present) {
		return false;
	}
	meter_sample(w, out, s->percent, NULL, false);
	snprintf(out->value, sizeof(out->value), "%d%%", s->percent);
	return true;
}

static char *brightness_tooltip(struct widget *w, struct hotspot *hs) {
	struct brightness_state *s = ((struct poll_data *)w->data)->state;
	return format_str("Brightness: %d%%", s->percent);
}

const struct widget_impl widget_brightness = {
	.type = "brightness",
	.init = brightness_init,
	.destroy = poll_destroy,
	.measure = brightness_measure,
	.render = brightness_render,
	.click = power_click,
	.scroll = brightness_scroll,
	.tooltip = brightness_tooltip,
	.set_active = poll_set_active,
	.sample = brightness_sample,
};

/* ================= volume (PulseAudio / PipeWire via pactl) ================= */

struct volume_data {
	struct proc *query;
	bool available;
	bool muted;
	int volume;
	bool active;
	struct loop_timer *debounce;
	bool output_changed; // since the last query: not only the streams of apps
};

static void volume_query_done(void *data, const char *output) {
	struct widget *w = data;
	struct volume_data *d = w->data;
	d->query = NULL;
	const char *percent = strchr(output, '%');
	if (percent) {
		const char *start = percent;
		while (start > output && start[-1] >= '0' && start[-1] <= '9') {
			start--;
		}
		d->volume = atoi(start);
		d->available = true;
	}
	d->muted = strstr(output, "Mute: yes") != NULL;
	widget_set_dirty(w);
}

static void volume_query(struct widget *w) {
	struct volume_data *d = w->data;
	if (d->query) {
		return;
	}
	d->query = proc_run(w->panel, "pactl get-sink-volume @DEFAULT_SINK@; "
		"pactl get-sink-mute @DEFAULT_SINK@", false, NULL, volume_query_done, w);
}

static void volume_debounced(void *data) {
	struct widget *w = data;
	struct volume_data *d = w->data;
	d->debounce = NULL;
	if (d->output_changed) {
		d->output_changed = false;
		volume_query(w);
	}
	flyout_volume_changed(w->panel); // its sliders of apps follow their streams
}

static void volume_event_line(void *data, const char *line) {
	struct widget *w = data;
	struct volume_data *d = w->data;
	// "on sink-input #": an app's stream, many times a second while one plays
	// or pauses; the volume of the output has not changed for that
	bool output = strstr(line, " on sink #") || strstr(line, " on server");
	if (!output && !strstr(line, " on sink-input #")) {
		return;
	}
	d->output_changed |= output;
	if (!d->debounce) {
		d->debounce = loop_add_timer(w->panel->loop, 50, volume_debounced, w);
	}
}

/* The sound server came (back): what it has now. */
static void volume_started(void *data) {
	volume_query(data);
}

/* It went away: the query shows meanwhile that there is no sound. */
static void volume_lost(void *data) {
	volume_query(data);
}

static void volume_init(struct widget *w) {
	w->data = calloc(1, sizeof(struct volume_data));
}

static void volume_set_active(struct widget *w, bool active) {
	struct volume_data *d = w->data;
	if (active && !d->active) {
		d->active = true;
		pulse_listen(w->panel, volume_event_line, volume_started, volume_lost, w);
	} else if (!active && d->active) {
		d->active = false;
		pulse_unlisten(w);
		proc_cancel(d->query);
		d->query = NULL;
		if (d->debounce) {
			loop_remove_timer(w->panel->loop, d->debounce);
			d->debounce = NULL;
		}
	}
}

static void volume_destroy(struct widget *w) {
	volume_set_active(w, false);
	free(w->data);
}

static char *volume_text(struct widget *w, bool *icons_in_text) {
	struct volume_data *d = w->data;
	const char *format = d->muted ? widget_conf(w, "format_muted", NULL) : NULL;
	if (!format) {
		format = widget_conf(w, "format", NULL);
	}
	*icons_in_text = text_icons(w, format);
	if (!format) {
		return NULL;
	}
	char vol[16], icon[64];
	snprintf(vol, sizeof(vol), "%d", d->volume);
	level_icon(w, d->volume, icon, sizeof(icon));
	const char *values[] = { "volume", vol, "icon", icon, NULL };
	return format_text(format, values);
}

static int volume_measure(struct widget *w, struct render_ctx *ctx) {
	struct volume_data *d = w->data;
	if (!d->available) {
		return 0;
	}
	bool icons_in_text;
	char *text = volume_text(w, &icons_in_text);
	int width = text_item_measure(ctx, text, !icons_in_text);
	free(text);
	return width;
}

static void volume_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct volume_data *d = w->data;
	double x = render_item_start(ctx, b);
	uint32_t fg = widget_fg(ctx->panel, "volume");
	bool icons_in_text;
	char *text = volume_text(w, &icons_in_text);
	if (!icons_in_text) {
		int g = glyph_size(ctx);
		ti_speaker(ctx->panel, ctx->cairo, x, b.y + (b.height - g) / 2.0, g, d->volume, d->muted,
			fg);
		x += g + 4;
	}
	if (text) {
		pd_text(ctx->cairo, bar_font(ctx->panel), text, x, b.y, b.x + b.width - x, b.height,
			fg, PD_LEFT);
		free(text);
	}
	psurface_add_hotspot(ctx->surface, b.x, b.y, b.width, b.height, w, 0, 0, NULL);
}

static bool volume_click(struct widget *w, struct psurface *s, struct hotspot *hs,
		uint32_t button, double x, double y) {
	struct volume_data *d = w->data;
	if (button == BTN_LEFT) {
		struct popup_anchor anchor = popup_anchor_for_bar(s, hs->box.x + hs->box.width, 0);
		anchor.right_align = true;
		if (opens_quick_settings(w)) {
			quicksettings_toggle(w->panel, anchor);
			return true;
		}
		flyout_volume_toggle(w->panel, anchor, widget_conf(w, "mixer", "exec pavucontrol"));
		return true;
	}
	if (button == BTN_MIDDLE) {
		proc_spawn("pactl set-sink-mute @DEFAULT_SINK@ toggle");
		return true;
	}
	if (button == BTN_RIGHT && !w->menu) {
		list_t *items = create_list();
		list_add(items, menu_item_new(d->muted ? "Unmute" : "Mute",
			"exec pactl set-sink-mute @DEFAULT_SINK@ toggle"));
		list_add(items, menu_item_new("Open volume mixer",
			widget_conf(w, "mixer", "exec pavucontrol")));
		struct popup_anchor anchor = popup_anchor_for_bar(s, (int)x, 0);
		menu_open(w->panel, items, true, anchor, NULL);
		return true;
	}
	return false;
}

static bool volume_scroll(struct widget *w, struct psurface *s, struct hotspot *hs,
		int direction) {
	struct volume_data *d = w->data;
	int step = widget_conf_int(w, "step", 5);
	char cmd[128];
	if (d->available) {
		// on past 100 as the sliders, but no further than they go
		int value = d->volume + (direction < 0 ? step : -step);
		value = value < 0 ? 0 : value > TW_VOLUME_MAX ? TW_VOLUME_MAX : value;
		snprintf(cmd, sizeof(cmd), "pactl set-sink-volume @DEFAULT_SINK@ %d%%", value);
		d->volume = value;
	} else {
		snprintf(cmd, sizeof(cmd), "pactl set-sink-volume @DEFAULT_SINK@ %c%d%%",
			direction < 0 ? '+' : '-', step);
	}
	proc_spawn(cmd);
	return true;
}

static bool volume_sample(struct widget *w, struct widget_sample *out) {
	struct volume_data *d = w->data;
	if (!d->available) {
		return false;
	}
	out->percent = d->muted ? 0 : d->volume > 100 ? 100 : d->volume;
	if (d->muted) {
		snprintf(out->value, sizeof(out->value), "Muted");
	} else {
		snprintf(out->value, sizeof(out->value), "%d%%", d->volume);
	}
	return true;
}

static char *volume_tooltip(struct widget *w, struct hotspot *hs) {
	struct volume_data *d = w->data;
	return format_str("Volume: %d%%%s", d->volume, d->muted ? " (muted)" : "");
}

const struct widget_impl widget_volume = {
	.type = "volume",
	.init = volume_init,
	.destroy = volume_destroy,
	.measure = volume_measure,
	.render = volume_render,
	.click = volume_click,
	.scroll = volume_scroll,
	.tooltip = volume_tooltip,
	.set_active = volume_set_active,
	.sample = volume_sample,
};

/* ================= status icons ================= */

/*
 * Network, Bluetooth, volume, battery (and brightness) in one widget: the
 * icons it is to show, in their order ("show"), each a widget of its own inside
 * it with the settings of its own block (widget battery { format ... }), which
 * draws, tells and is clicked as on its own. "popup" says whether a click opens
 * quick settings for all or the icon's own flyout (opens_quick_settings).
 */
struct status_data {
	list_t *icons; // struct widget *, in the order shown
};

static void status_init(struct widget *w) {
	struct status_data *d = calloc(1, sizeof(*d));
	d->icons = create_list();
	w->data = d;
	const char *show = widget_conf(w, "show", TW_STATUS_SHOW);
	char *copy = strdup(show), *save = NULL;
	for (char *id = strtok_r(copy, " ,\t", &save); id; id = strtok_r(NULL, " ,\t", &save)) {
		bool known = false;
		for (size_t i = 0; i < tw_status_item_count; i++) {
			known |= strcmp(tw_status_items[i].id, id) == 0;
		}
		for (int i = 0; known && i < d->icons->length; i++) {
			known = strcmp(((struct widget *)d->icons->items[i])->name, id) != 0;
		}
		if (!known) {
			continue; // not one of them, or twice
		}
		struct widget *icon = widget_create_with(w->panel, id, widget_block(w->panel, id),
			w->desk);
		if (icon) {
			icon->parent = w;
			list_add(d->icons, icon);
		}
	}
	free(copy);
}

static void status_destroy(struct widget *w) {
	struct status_data *d = w->data;
	for (int i = 0; i < d->icons->length; i++) {
		widget_destroy(d->icons->items[i]);
	}
	list_free(d->icons);
	free(d);
}

static int status_measure(struct widget *w, struct render_ctx *ctx) {
	struct status_data *d = w->data;
	int width = 0;
	for (int i = 0; i < d->icons->length; i++) {
		struct widget *icon = d->icons->items[i];
		width += icon->impl->measure ? icon->impl->measure(icon, ctx) : 0;
	}
	return width;
}

/* Whether a click on any icon opens quick settings for all of them. */
static bool status_one_popup(struct widget *w) {
	const char *popup = widget_conf(w, "popup", "theme");
	return strcmp(popup, "one") == 0 || (strcmp(popup, "each") != 0 &&
		tw_theme_bool(w->panel->theme, "panel.quick_settings", false));
}

static void status_render(struct widget *w, struct render_ctx *ctx, struct pbox b) {
	struct status_data *d = w->data;
	int x = b.x;
	// one popup for all: they light up together as one button, as on Windows 11
	bool together = status_one_popup(w) && ctx->style != PSV_CLASSIC &&
		ctx->style != PSV_LUNA;
	bool pointer_inside = ctx->pointer_inside;
	if (together) {
		int width = status_measure(w, ctx);
		struct pbox all = { b.x, b.y, width < b.width ? width : b.width, b.height };
		render_item_bg(ctx, all, false, render_hover(ctx, all), render_pressed(ctx, all));
		ctx->pointer_inside = false; // none of them lights up on its own
	}
	for (int i = 0; i < d->icons->length; i++) {
		struct widget *icon = d->icons->items[i];
		int width = icon->impl->measure ? icon->impl->measure(icon, ctx) : 0;
		if (width <= 0) {
			continue; // no battery, no Bluetooth adapter
		}
		if (x + width > b.x + b.width) {
			width = b.x + b.width - x;
		}
		icon->impl->render(icon, ctx, (struct pbox){ x, b.y, width, b.height });
		x += width;
	}
	ctx->pointer_inside = pointer_inside;
}

static void status_set_active(struct widget *w, bool active) {
	struct status_data *d = w->data;
	w->active = active;
	for (int i = 0; i < d->icons->length; i++) {
		struct widget *icon = d->icons->items[i];
		icon->active = active;
		if (icon->impl->set_active) {
			icon->impl->set_active(icon, active);
		}
	}
}

static void status_state_changed(struct widget *w) {
	struct status_data *d = w->data;
	for (int i = 0; i < d->icons->length; i++) {
		struct widget *icon = d->icons->items[i];
		if (icon->impl->state_changed) {
			icon->impl->state_changed(icon);
		}
	}
}

/* The icon of one of them as large as asked, in the state it is in. */
static void status_icon(struct widget *icon, cairo_t *cr, double x, double y, double size,
		uint32_t color) {
	struct panel *panel = icon->panel;
	const char *type = icon->impl->type;
	if (strcmp(type, "network") == 0) {
		struct net_state *s = ((struct poll_data *)icon->data)->state;
		int bars = s->quality > 75 ? 4 : s->quality > 50 ? 3 : s->quality > 25 ? 2 : 1;
		ti_network(panel, cr, x, y, size, s->connected ? bars : 0, s->wireless, s->connected,
			color);
	} else if (strcmp(type, "bluetooth") == 0) {
		const char *device;
		ti_bluetooth(panel, cr, x, y, size, bt_powered(), bluetooth_connected(&device) > 0,
			color);
	} else if (strcmp(type, "volume") == 0) {
		struct volume_data *v = icon->data;
		ti_speaker(panel, cr, x, y, size, v->volume, v->muted, color);
	} else if (strcmp(type, "battery") == 0) {
		struct battery_state *s = ((struct poll_data *)icon->data)->state;
		ti_battery(panel, cr, x, y, size, s->capacity, strcmp(s->status, "Charging") == 0,
			color);
	} else if (strcmp(type, "brightness") == 0) {
		ti_brightness(panel, cr, x, y, size, color);
	}
}

static const char *status_name(struct widget *icon, const struct widget_sample *sample) {
	const char *type = icon->impl->type;
	if (strcmp(type, "network") == 0) {
		struct net_state *s = ((struct poll_data *)icon->data)->state;
		return s->connected && !s->wireless ? "Ethernet" : "Wi-Fi";
	}
	for (size_t i = 0; i < tw_status_item_count; i++) {
		if (strcmp(tw_status_items[i].id, type) == 0) {
			return strcmp(type, "bluetooth") == 0 ? "Bluetooth" : tw_status_items[i].title;
		}
	}
	return type;
}

/* What a card says of an icon: the sample, in words for people (no "Wi-Fi Wi-Fi"). */
static void status_words(struct widget *icon, struct widget_sample *sample) {
	const char *type = icon->impl->type;
	if (strcmp(type, "network") == 0) {
		struct net_state *s = ((struct poll_data *)icon->data)->state;
		if (s->connected && s->wireless) {
			snprintf(sample->value, sizeof(sample->value), "%d%%", s->quality);
		} else {
			snprintf(sample->value, sizeof(sample->value), "%s", s->connected ? "Online" :
				"Offline");
		}
		snprintf(sample->detail, sizeof(sample->detail), "%s", s->connected ? s->address : "");
	} else if (strcmp(type, "battery") == 0) {
		struct battery_state *s = ((struct poll_data *)icon->data)->state;
		const char *status = s->status;
		snprintf(sample->detail, sizeof(sample->detail), "%s",
			strcmp(status, "Discharging") == 0 ? "On battery" :
			strcmp(status, "Not charging") == 0 ? "Plugged in" : status);
	}
}

/* On the desktop: a line for each icon (list), or big icons in a row (row). */
static bool status_draw_gadget(struct widget *w, struct gadget_ctx *ctx,
		const struct gadget_palette *pal) {
	struct status_data *d = w->data;
	const char *style = ctx->style ? ctx->style : "list";
	bool row = strcmp(style, "row") == 0;
	if (!row && strcmp(style, "list") != 0) {
		return false;
	}
	cairo_t *cr = ctx->cairo;
	double sc = ctx->scale, pad = 12 * sc;
	char font[224], bold[224], small[224];
	double text = 13 * sc;
	snprintf(font, sizeof(font), "%s %dpx", pal->family, (int)(text + 0.5));
	snprintf(bold, sizeof(bold), "%s Bold %dpx", pal->family, (int)(text + 0.5));
	snprintf(small, sizeof(small), "%s %dpx", pal->family, (int)(text * 0.85 + 0.5));
	// the icons there are something to show of: a computer without a battery has none
	struct widget *shown[8];
	struct widget_sample samples[8];
	int n = 0;
	for (int i = 0; i < d->icons->length && n < 8; i++) {
		struct widget *icon = d->icons->items[i];
		samples[n] = (struct widget_sample){ .percent = -1 };
		if (icon->impl->sample && icon->impl->sample(icon, &samples[n])) {
			status_words(icon, &samples[n]);
			shown[n++] = icon;
		}
	}
	if (n == 0) {
		pd_text(cr, font, "Nothing to show", pad, 0, ctx->width - 2 * pad, ctx->height,
			pal->dim, PD_CENTER);
		return true;
	}
	uint32_t hover_bg = pal->dark ? 0xffffff1a : 0x00000012;
	if (row) {
		// a column each: the icon, what it is at, its name
		double cw = (ctx->width - 2 * pad) / n, icon = fmin(cw * 0.42, ctx->height * 0.36);
		for (int i = 0; i < n; i++) {
			double x = pad + i * cw;
			struct pbox b = { (int)x, 0, (int)cw, (int)ctx->height };
			if (ctx->pointer && pbox_contains(&b, ctx->px, ctx->py)) {
				cairo_new_path(cr);
				pd_rounded(cr, x + 2 * sc, 4 * sc, cw - 4 * sc, ctx->height - 8 * sc, 6 * sc);
				pd_color(cr, hover_bg);
				cairo_fill(cr);
			}
			double top = (ctx->height - icon - text * 2.6) / 2;
			status_icon(shown[i], cr, x + (cw - icon) / 2, top, icon, pal->fg);
			pd_text(cr, bold, samples[i].value, x, top + icon + 2 * sc, cw, text * 1.4, pal->fg,
				PD_CENTER);
			pd_text(cr, small, status_name(shown[i], &samples[i]), x, top + icon + text * 1.4,
				cw, text * 1.2, pal->dim, PD_CENTER);
			if (ctx->surface) {
				psurface_add_hotspot(ctx->surface, b.x, b.y, b.width, b.height, shown[i], 0, 0,
					NULL);
			}
		}
		return true;
	}
	// a line each: the icon, its name and what more there is to say, the value at the right
	double line = fmin((ctx->height - 2 * pad) / n, text * 3.2);
	double y = (ctx->height - line * n) / 2;
	double icon = fmin(line * 0.62, text * 1.9);
	for (int i = 0; i < n; i++) {
		struct pbox b = { (int)(pad / 2), (int)y, (int)(ctx->width - pad), (int)line };
		if (ctx->pointer && pbox_contains(&b, ctx->px, ctx->py)) {
			cairo_new_path(cr);
			pd_rounded(cr, b.x, b.y, b.width, b.height, 6 * sc);
			pd_color(cr, hover_bg);
			cairo_fill(cr);
		}
		status_icon(shown[i], cr, pad, y + (line - icon) / 2, icon, pal->fg);
		double tx = pad + icon + 10 * sc;
		int vw = 0;
		pd_text_size(cr, bold, samples[i].value, &vw, NULL);
		double room = ctx->width - pad - tx - vw - 8 * sc;
		const char *name = status_name(shown[i], &samples[i]);
		if (samples[i].detail[0] && line >= text * 2.4) {
			pd_text(cr, font, name, tx, y + line / 2 - text * 1.25, room, text * 1.3, pal->fg,
				PD_LEFT);
			pd_text(cr, small, samples[i].detail, tx, y + line / 2, room, text * 1.2, pal->dim,
				PD_LEFT);
		} else {
			pd_text(cr, font, name, tx, y, room, line, pal->fg, PD_LEFT);
		}
		pd_text(cr, bold, samples[i].value, ctx->width - pad - vw, y, vw, line, pal->fg,
			PD_LEFT);
		if (ctx->surface) {
			psurface_add_hotspot(ctx->surface, b.x, b.y, b.width, b.height, shown[i], 0, 0, NULL);
		}
		y += line;
	}
	return true;
}

static bool status_sample(struct widget *w, struct widget_sample *out) {
	struct status_data *d = w->data;
	// the "tile" look and the like: what the first icon there is says
	for (int i = 0; i < d->icons->length; i++) {
		struct widget *icon = d->icons->items[i];
		if (icon->impl->sample && icon->impl->sample(icon, out)) {
			return true;
		}
	}
	return false;
}

const struct widget_impl widget_status = {
	.type = "status",
	.init = status_init,
	.destroy = status_destroy,
	.measure = status_measure,
	.render = status_render,
	.set_active = status_set_active,
	.state_changed = status_state_changed,
	.sample = status_sample,
	.draw_gadget = status_draw_gadget,
};
