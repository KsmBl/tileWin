/*
 * The 5-hour window as it can be used now, for the dot of now in the 5-hour charts:
 *  - given a weekly limit used up, when the 5-hour window reset (0%) or has room,
 *    then nothing can be used: it reads 100% and is blocked by the week;
 *  - given the weekly limit has room or is not known, the 5-hour reading is as it is;
 *  - given the week reset since it was read, it no longer blocks;
 *  - given the 5-hour window is not known, it is not known (-1).
 */
#include <stdbool.h>
#include <stdio.h>
#include <time.h>
#include "tw_claude_usage.h"

static int failures;

static void check(bool ok, const char *what) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	failures += !ok;
}

static struct tw_claude_window window(double used, time_t resets_at) {
	struct tw_claude_window w = { .known = true, .used = used, .resets_at = resets_at };
	return w;
}

int main(void) {
	time_t now = 1795877570;
	struct tw_claude_window five_reset = window(86, now - 3600);  // reset an hour ago
	struct tw_claude_window five_room = window(20, now + 3600);
	struct tw_claude_window week_full = window(100, now + 3 * 86400);
	struct tw_claude_window week_room = window(40, now + 3 * 86400);
	struct tw_claude_window week_over = window(100, now - 60);    // the week reset since
	struct tw_claude_window unknown = { 0 };

	check(tw_claude_weekly_blocks(&week_full, now), "a used-up week blocks");
	check(!tw_claude_weekly_blocks(&week_room, now), "a week with room does not block");
	check(!tw_claude_weekly_blocks(&week_over, now), "a week that reset since does not block");
	check(!tw_claude_weekly_blocks(&unknown, now), "an unknown week does not block");
	check(!tw_claude_weekly_blocks(NULL, now), "no week does not block");

	check(tw_claude_five_hour_usable_now(&five_reset, &week_full, now) == 100,
		"reset 5h window under a used-up week reads 100%");
	check(tw_claude_five_hour_usable_now(&five_room, &week_full, now) == 100,
		"5h window with room under a used-up week reads 100%");
	check(tw_claude_five_hour_usable_now(&five_room, &week_room, now) == 20,
		"5h window under a week with room reads as it is");
	check(tw_claude_five_hour_usable_now(&five_reset, &week_room, now) == 0,
		"reset 5h window under a week with room reads 0%");
	check(tw_claude_five_hour_usable_now(&five_room, NULL, now) == 20,
		"5h window without a week reads as it is");
	check(tw_claude_five_hour_usable_now(&five_room, &week_over, now) == 20,
		"a week that reset since no longer holds the 5h window at 100%");
	check(tw_claude_five_hour_usable_now(&unknown, &week_full, now) < 0,
		"an unknown 5h window stays unknown");

	if (failures) {
		printf("%d check(s) failed\n", failures);
		return 1;
	}
	printf("all checks passed\n");
	return 0;
}
