#ifndef _TW_SAVER_POWER_H
#define _TW_SAVER_POWER_H
#include <stdbool.h>
#include "savers.h"

/* power.c of tilewin-screensaver: the frame rate, the cores and the backlight by
 * whether the computer runs on battery. */
void saver_power_init(const struct saver_options *options);
/* Looks at the power source again; true when it changed (or the first time). */
bool saver_power_check(void);
/* Frames a second at most now; 0 for one for each frame of the screen. */
int saver_power_fps(void);
/* The backlight back up. */
void saver_power_finish(void);
/* The processor has two kinds of cores (performance and efficiency). */
bool saver_power_hybrid_cpu(void);

#endif
