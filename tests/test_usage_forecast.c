/*
 * Where the limits are headed (tw_claude_usage_forecast), from a history file
 * of the test's own:
 *  - a week that only began goes on at the pace of the last two days, the end
 *    of the week before included, not at the little of its own few hours;
 *  - within the two days the last hours count the most: a heavy start of the
 *    week, then much less, goes on by the less;
 *  - two days without usage (a weekend) go by all the days kept instead;
 *  - the 5 hours go on at the pace of the last hour while sessions run, and
 *    last until they reset when none runs;
 *  - sessions running and used in the last hour take the week on faster first,
 *    until the 5 hours are used up, then as the last two days went; a week
 *    without 5 hours at the pace of its last three hours, for two hours;
 *  - a session behind (an older value, then back up) is not counted twice;
 *  - without history it is the pace since the window began, as before.
 */
#define _GNU_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "tw_claude_usage.h"

#define HOUR 3600
#define DAY (24 * HOUR)

static int failures;

static void check(bool ok, const char *what) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	failures += !ok;
}

static char path[] = "/tmp/tw-forecast-XXXXXX";

struct line {
	time_t at;
	double five;
	time_t five_reset;
	double week;
	time_t week_reset;
};

static void write_history(const struct line *lines, int n) {
	FILE *f = fopen(path, "w");
	for (int i = 0; f && i < n; i++) {
		if (lines[i].five_reset == 0) { // the 5 hours not known
			fprintf(f, "%lld - - %.1f %lld\n", (long long)lines[i].at, lines[i].week,
				(long long)lines[i].week_reset);
			continue;
		}
		fprintf(f, "%lld %.1f %lld %.1f %lld\n", (long long)lines[i].at, lines[i].five,
			(long long)lines[i].five_reset, lines[i].week, (long long)lines[i].week_reset);
	}
	if (f) {
		fclose(f);
	}
}

static double per_day(double rate) {
	return rate * DAY;
}

int main(void) {
	int fd = mkstemp(path);
	if (fd < 0) {
		perror("mkstemp");
		return 1;
	}
	close(fd);
	setenv("XDG_CONFIG_HOME", "/nonexistent", 1); // history_days: the default
	time_t now = 1765000000;
	struct line lines[512];

	// a week that began 3 hours ago, 2% used, after one used at 30% a day
	{
		int n = 0;
		time_t old_week = now - 3 * HOUR, new_week = old_week + 7 * DAY;
		for (int h = 48; h >= 4; h--) {
			lines[n++] = (struct line){ now - h * HOUR, 0, now + HOUR, 95 - 1.25 * (h - 4),
				old_week };
		}
		lines[n++] = (struct line){ now - 2 * HOUR, 0, now + HOUR, 1, new_week };
		write_history(lines, n);
		struct tw_claude_usage u = { .history = path,
			.five_hour = { true, 0, now + HOUR }, .seven_day = { true, 2, new_week } };
		tw_claude_usage_forecast(&u, now, -1);
		double old = tw_claude_window_pace(&u.seven_day, TW_CLAUDE_SEVEN_DAYS, now, 2);
		printf("     start of the week: %.1f%% a day (since it began: %.1f%%)\n",
			per_day(u.seven_day.rate), per_day(old));
		check(u.seven_day.forecast && per_day(u.seven_day.rate) > 24 &&
			per_day(u.seven_day.rate) < 31,
			"a week just begun goes on at about 30% a day, as the last two days went");
		bool known;
		long left = tw_claude_window_left(&u.seven_day, TW_CLAUDE_SEVEN_DAYS, now, &known);
		check(known && left > 3 * DAY && left < 4 * DAY,
			"at that pace the week is used up in 3 to 4 days");
	}

	// a weekend: nothing used for two days, before that 20% a day
	{
		int n = 0;
		time_t week = now + DAY;
		for (int h = 6 * 24; h >= 0; h -= 2) {
			double used = h >= 2 * 24 ? 80 - 20.0 * (h - 48) / 24 : 80;
			lines[n++] = (struct line){ now - h * HOUR, 0, now - h * HOUR + HOUR, used, week };
		}
		write_history(lines, n);
		struct tw_claude_usage u = { .history = path,
			.five_hour = { true, 0, now + HOUR }, .seven_day = { true, 80, week } };
		tw_claude_usage_forecast(&u, now, 0);
		printf("     after a weekend: %.1f%% a day\n", per_day(u.seven_day.rate));
		check(per_day(u.seven_day.rate) > 12 && per_day(u.seven_day.rate) < 15,
			"after two days without usage the week goes by all the days kept, 80% in 6 days");
	}

	// 5 hours begun 2 hours ago: 10% in its first hour, 30% in the last; the week used
	// evenly, 7% a day
	{
		time_t five = now + 3 * HOUR, week = now + 3 * DAY;
		int n = 0;
		for (int h = 48; h >= 4; h -= 4) {
			lines[n++] = (struct line){ now - h * HOUR, 0, now - 43 * HOUR,
				20 + 7.0 * (48 - h) / 24, week };
		}
		lines[n++] = (struct line){ now - 2 * HOUR, 0, five, 33.4, week };
		lines[n++] = (struct line){ now - HOUR, 10, five, 33.7, week };
		write_history(lines, n);
		struct tw_claude_usage u = { .history = path,
			.five_hour = { true, 40, five }, .seven_day = { true, 34, week } };

		tw_claude_usage_forecast(&u, now, 2);
		double hourly = u.five_hour.rate * HOUR;
		printf("     5 hours, sessions running: %.1f%% an hour\n", hourly);
		check(hourly > 25 && hourly < 29,
			"with sessions running the 5 hours go on mostly at the last hour's 30%");
		bool known;
		long left = tw_claude_window_left(&u.five_hour, TW_CLAUDE_FIVE_HOURS, now, &known);
		check(known && left > 2 * HOUR && left < 2 * HOUR + 30 * 60,
			"so they are used up in a little over 2 hours, before they reset");
		double ahead = tw_claude_window_ahead(&u.seven_day, TW_CLAUDE_SEVEN_DAYS, now, 34,
			now + 2 * HOUR);
		printf("     the week in 2 hours, sessions running: %.1f%%\n", ahead);
		check(ahead > 50 && ahead < 60,
			"the sessions take the week from 34% to about 55% while the 5 hours last");
		double later = tw_claude_window_ahead(&u.seven_day, TW_CLAUDE_SEVEN_DAYS, now, 34,
			now + 2 * HOUR + DAY);
		check(later - ahead > 5 && later - ahead < 9,
			"after that the week goes on as the last two days went, about 7% a day");

		tw_claude_usage_forecast(&u, now, 0);
		left = tw_claude_window_left(&u.five_hour, TW_CLAUDE_FIVE_HOURS, now, &known);
		check(known && left < 0, "with no session running the 5 hours last until they reset");
		ahead = tw_claude_window_ahead(&u.seven_day, TW_CLAUDE_SEVEN_DAYS, now, 34,
			now + 2 * HOUR);
		check(ahead >= 34 && ahead < 36,
			"and the week goes on only as the last two days went");
	}

	// a session behind: an older value, then back up, is no reset by hand
	{
		time_t five = now + 4 * HOUR, week = now + 3 * DAY;
		int n = 0;
		lines[n++] = (struct line){ now - 40 * HOUR, 0, now - 35 * HOUR, 10, week };
		lines[n++] = (struct line){ now - 30 * HOUR, 0, now - 25 * HOUR, 20, week };
		lines[n++] = (struct line){ now - 20 * HOUR, 0, now - 15 * HOUR, 5, week };
		lines[n++] = (struct line){ now - 10 * HOUR, 0, now - 5 * HOUR, 30, week };
		write_history(lines, n);
		struct tw_claude_usage u = { .history = path,
			.five_hour = { true, 0, five }, .seven_day = { true, 30, week } };
		tw_claude_usage_forecast(&u, now, 0);
		printf("     with a session behind: %.1f%% a day\n", per_day(u.seven_day.rate));
		// 10 -> 30 over the 40 hours, the last 10 the most: about 10% a day, not 30%
		// (10 + 25 counted again)
		check(per_day(u.seven_day.rate) > 7 && per_day(u.seven_day.rate) < 14,
			"a value of a session behind is not counted twice");
	}

	// a heavy start of the week, then much less: by the less (the last hours count the
	// most); a week alone (no 5 hours known): the sessions at the pace of its last hours
	{
		time_t week = now + 5 * DAY - 4 * HOUR, start = week - 7 * DAY; // begun 52 hours ago
		int n = 0;
		// 52% in its first 16 hours, then 0.4% an hour, 1% an hour in the last 3
		for (time_t t = start + 600; t <= now - 3 * HOUR; t += HOUR) {
			double used = t < start + 16 * HOUR ? 52.0 * (t - start) / (16 * HOUR) :
				52 + 0.4 * (t - start - 16 * HOUR) / HOUR;
			lines[n++] = (struct line){ t, 0, 0, used, week };
		}
		double at3 = lines[n - 1].week;
		lines[n++] = (struct line){ now - 2 * HOUR, 0, 0, at3 + 1, week };
		lines[n++] = (struct line){ now - HOUR, 0, 0, at3 + 2, week };
		write_history(lines, n);
		double used = at3 + 3;
		struct tw_claude_usage u = { .history = path, .seven_day = { true, used, week } };
		tw_claude_usage_forecast(&u, now, 0);
		double old = tw_claude_window_pace(&u.seven_day, TW_CLAUDE_SEVEN_DAYS, now, used);
		printf("     after a heavy start: %.1f%% a day (since it began: %.1f%%)\n",
			per_day(u.seven_day.rate), per_day(old));
		check(per_day(u.seven_day.rate) > 8 && per_day(u.seven_day.rate) < 18 &&
			per_day(old) > 25,
			"after a heavy start the week goes on as its last hours went, not as its start");
		check(u.seven_day.burst <= u.seven_day.rate,
			"with no session running nothing goes faster first");
		tw_claude_usage_forecast(&u, now, 1);
		printf("     a week alone, a session running: %.1f%% a day for %.1f hours\n",
			per_day(u.seven_day.burst), (u.seven_day.burst_until - now) / 3600.0);
		check(per_day(u.seven_day.burst) > 20 && u.seven_day.burst_until == now + 2 * HOUR,
			"a session running takes a week alone on at the pace of its last 3 hours first");
	}

	// no history: the pace since the window began
	{
		unlink(path);
		struct tw_claude_usage u = { .history = path,
			.five_hour = { true, 50, now + 2.5 * HOUR }, .seven_day = { true, 10, now + 6 * DAY } };
		tw_claude_usage_forecast(&u, now, 1);
		check(!u.five_hour.forecast && !u.seven_day.forecast, "without history no forecast");
		double ahead = tw_claude_window_ahead(&u.five_hour, TW_CLAUDE_FIVE_HOURS, now, 50,
			now + HOUR);
		check(fabs(ahead - 70) < 0.1, "but the pace since the window began: 20% an hour");
	}

	unlink(path);
	if (failures) {
		printf("%d check(s) failed\n", failures);
		return 1;
	}
	return 0;
}
