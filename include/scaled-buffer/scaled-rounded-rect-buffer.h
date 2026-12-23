/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LABWC_SCALED_ROUNDED_RECT_BUFFER_H
#define LABWC_SCALED_ROUNDED_RECT_BUFFER_H

#include <cairo.h>
#include <stdint.h>
#include "scaled-buffer/scaled-buffer.h"

struct wlr_scene_tree;

enum lab_rr_corner {
	LAB_RR_TOP_LEFT = 1 << 0,
	LAB_RR_TOP_RIGHT = 1 << 1,
	LAB_RR_BOTTOM_LEFT = 1 << 2,
	LAB_RR_BOTTOM_RIGHT = 1 << 3,
	LAB_RR_ALL_CORNERS = LAB_RR_TOP_LEFT | LAB_RR_TOP_RIGHT
		| LAB_RR_BOTTOM_LEFT | LAB_RR_BOTTOM_RIGHT,
};

/* Border sides use the same bit positions as corners */
#define LAB_RR_TOP LAB_RR_TOP_LEFT
#define LAB_RR_RIGHT LAB_RR_TOP_RIGHT
#define LAB_RR_BOTTOM LAB_RR_BOTTOM_LEFT
#define LAB_RR_LEFT LAB_RR_BOTTOM_RIGHT
/* Not a real side mask; use LAB_RR_ALL_CORNERS for all sides too */

struct scaled_rounded_rect_opts {
	int width;   /* logical pixels */
	int height;  /* logical pixels */
	int radius;  /* logical pixels, applied to corners in @corners */
	uint8_t corners;       /* enum lab_rr_corner mask */
	uint8_t border_sides;  /* enum lab_rr_corner mask, sides to stroke */
	int border_width;      /* logical pixels, 0 = no border */
	float border_color[4];
	float fill_color[4];   /* used when fill_pattern is NULL */
	/*
	 * Optional fill pattern (borrowed, referenced internally).
	 * When NULL, @fill_color is used as a solid fill.
	 */
	cairo_pattern_t *fill_pattern;
	/*
	 * Vertical translation applied to @fill_pattern while filling,
	 * e.g. -border_width to align a titlebar gradient with the
	 * titlebar fill buffer. Ignored for solid fills.
	 */
	double fill_translate_y;
	/* True: superellipse (squircle) corners instead of circular arcs */
	bool squircle;
};

struct scaled_rounded_rect_buffer {
	struct scaled_buffer *scaled_buffer;
	struct wlr_scene_buffer *scene_buffer;
	struct scaled_rounded_rect_opts opts;
};

/*
 * Create an auto-scaling rounded-rectangle buffer. Unlike a plain
 * wlr_scene_rect or a fixed 1x lab_data_buffer stretched by wlroots,
 * the backing buffer is re-rendered at the current output scale
 * (via scaled_buffer), so arcs and borders stay sharp at any scale,
 * including fractional scales.
 */
struct scaled_rounded_rect_buffer *scaled_rounded_rect_buffer_create(
	struct wlr_scene_tree *parent,
	const struct scaled_rounded_rect_opts *opts);

#endif /* LABWC_SCALED_ROUNDED_RECT_BUFFER_H */
