/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LABWC_ANIM_H
#define LABWC_ANIM_H

#include <stdint.h>

/* Shared animation primitives (dock, topbar, window transitions):
 * monotonic clock, and reveal/hide easing per rc.dock_easing
 * (M3 emphasized/standard beziers plus legacy curves). */
int64_t lab_anim_now_ms(void);
double lab_ease(double p);
double lab_ease_in(double p);
/* Effective duration for a surface of the given normalized area
 * (area / 307200, i.e. 640x480 = 1.0): scales between 3/8 and 1
 * times rc.anim_ms (the single configured maximum). */
int lab_anim_duration(double area_norm);
/* Damping ratio (M3): expressive scheme overshoots when small/fast
 * and barely when large/slow; standard scheme stays minimal. */
double lab_anim_zeta(double area_norm);

#endif /* LABWC_ANIM_H */
