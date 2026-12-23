// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include "common/anim.h"
#include <math.h>
#include <time.h>
#include "config/rcxml.h"

int64_t
lab_anim_now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static double
lab_bezier(double p, double x1, double y1, double x2, double y2)
{
	double lo = 0.0, hi = 1.0, t = p;
	for (int i = 0; i < 12; i++) {
		double x = 3.0 * (1.0 - t) * (1.0 - t) * t * x1
			+ 3.0 * (1.0 - t) * t * t * x2 + t * t * t;
		if (x < p) lo = t; else hi = t;
		t = (lo + hi) / 2.0;
	}
	return 3.0 * (1.0 - t) * (1.0 - t) * t * y1
		+ 3.0 * (1.0 - t) * t * t * y2 + t * t * t;
}

double
lab_ease(double p)
{
	switch (rc.dock_easing) {
	case LAB_DOCK_EASE_LINEAR:
		return p;
	case LAB_DOCK_EASE_QUAD:
		return 1.0 - (1.0 - p) * (1.0 - p);
	case LAB_DOCK_EASE_BACK: {
		const double c1 = 1.70158, c3 = c1 + 1.0;
		double q = p - 1.0;
		return 1.0 + c3 * q * q * q + c1 * q * q;
	}
	case LAB_DOCK_EASE_APPLE: {
		double lo = 0.0, hi = 1.0, t = p;
		for (int i = 0; i < 12; i++) {
			double x = 1.74 * (1.0 - t) * t * t + t * t * t;
			if (x < p) lo = t; else hi = t;
			t = (lo + hi) / 2.0;
		}
		return 3.0 * (1.0 - t) * t * t + t * t * t;
	}
	case LAB_DOCK_EASE_EMPHASIZED:
		return lab_bezier(p, 0.05, 0.7, 0.1, 1.0);
	case LAB_DOCK_EASE_STANDARD:
		return lab_bezier(p, 0.0, 0.0, 0.0, 1.0);
	case LAB_DOCK_EASE_CUBIC:
		return 1.0 - (1.0 - p) * (1.0 - p) * (1.0 - p);
	case LAB_DOCK_EASE_EXPO:
	default:
		return p >= 1.0 ? 1.0 : 1.0 - pow(2.0, -10.0 * p);
	}
}

double
lab_ease_in(double p)
{
	switch (rc.dock_easing) {
	case LAB_DOCK_EASE_LINEAR:
		return p;
	case LAB_DOCK_EASE_QUAD:
		return p * p;
	case LAB_DOCK_EASE_EMPHASIZED:
		return lab_bezier(p, 0.3, 0.0, 0.8, 0.15);
	case LAB_DOCK_EASE_STANDARD:
		return lab_bezier(p, 0.3, 0.0, 1.0, 1.0);
	case LAB_DOCK_EASE_CUBIC:
		return p * p * p;
	case LAB_DOCK_EASE_APPLE: {
		/* Core Animation easeIn: cubic-bezier(0.42, 0, 1, 1) */
		double lo = 0.0, hi = 1.0, t = p;
		for (int i = 0; i < 12; i++) {
			double x = 1.26 * (1.0 - t) * (1.0 - t) * t
				+ 3.0 * (1.0 - t) * t * t + t * t * t;
			if (x < p) lo = t; else hi = t;
			t = (lo + hi) / 2.0;
		}
		return 3.0 * (1.0 - t) * t * t + t * t * t;
	}
	case LAB_DOCK_EASE_BACK:
		/* Avoid anticipation dip on slide-out: use reversed easeOutBack */
		return 1.0 - lab_ease(1.0 - p);
	case LAB_DOCK_EASE_EXPO:
	default:
		return p <= 0.0 ? 0.0 : pow(2.0, 10.0 * (p - 1.0));
	}
}

int
lab_anim_duration(double area_norm)
{
	int max_ms = rc.anim_ms;
	if (max_ms <= 0) {
		return 0;
	}
	int min_ms = max_ms * 3 / 8;
	double t = area_norm < 0 ? 0 : area_norm > 1 ? 1 : area_norm;
	return (int)lround(min_ms + (max_ms - min_ms) * t);
}

double
lab_anim_zeta(double area_norm)
{
	double t = area_norm < 0 ? 0 : area_norm > 1 ? 1 : area_norm;
	switch (rc.dock_easing) {
	case LAB_DOCK_EASE_EMPHASIZED:
	case LAB_DOCK_EASE_APPLE:
	case LAB_DOCK_EASE_BACK:
		/* expressive: fast zeta 0.6 -> slow zeta 0.8 */
		return 0.6 + 0.2 * t;
	default: /* standard scheme: minimal bounce */
		return 0.9;
	}
}
