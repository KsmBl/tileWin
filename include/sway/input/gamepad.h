#ifndef _SWAY_INPUT_GAMEPAD_H
#define _SWAY_INPUT_GAMEPAD_H
#include <stdbool.h>
#include <linux/input.h>

/*
 * Game controllers as activity: libinput leaves joysticks alone (games read
 * them themselves), so without this a game played with a controller alone
 * let the screen dim, lock or start the screen saver.
 */
void gamepad_idle_init(void);
void gamepad_idle_finish(void);

/*
 * What counts as a person at the controller: a button pressed, or an axis
 * moved further than the noise of a stick at rest from where it was last
 * counted. One per device: the axes as they were counted, and how far each
 * has to move.
 */
struct gamepad_axes {
	int value[ABS_CNT];
	int threshold[ABS_CNT];
};

/* The threshold of an axis from its range and the flat the driver gives it. */
int gamepad_axis_threshold(int minimum, int maximum, int flat);
/* True when the event is someone at the controller; updates axes. */
bool gamepad_event_is_activity(struct gamepad_axes *axes, const struct input_event *ev);

#endif
