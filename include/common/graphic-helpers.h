/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LABWC_GRAPHIC_HELPERS_H
#define LABWC_GRAPHIC_HELPERS_H

#include <stdbool.h>
#include <stdint.h>
#include <cairo.h>

struct wlr_fbox;
struct wlr_scene_tree;
struct wlr_scene_buffer;

/**
 * Sets the cairo color.
 * Splits a float[4] single color array into its own arguments
 */
void set_cairo_color(cairo_t *cairo, const float *color);

/* Creates a solid color cairo pattern from premultipled RGBA */
cairo_pattern_t *color_to_pattern(const float *color);

bool is_pattern_opaque(cairo_pattern_t *pattern);

/*
 * Universal surface background: all-corners squircle rounded rect
 * with solid fill + border, created as a scene buffer at (x, y).
 * The one draw used by every floating surface (dock, topbar pills,
 * menu container, OSD switchers) so they all match. Fill/border
 * are premultiplied float[4]. Returns the scene buffer node.
 */
struct wlr_scene_buffer *surface_bg_create(struct wlr_scene_tree *parent,
	int x, int y, int width, int height, int radius,
	const float fill_color[4], const float border_color[4],
	int border_width);

/* Find a bundled Lucide SVG by name (dev tree, then installed
 * icon dirs). Returns a malloc'd path or NULL; caller frees. */
char *lucide_icon_find(const char *name);

/* Like zfree() but for a cairo_pattern_t */
#define zfree_pattern(ptr) do { \
	if (ptr) { \
		cairo_pattern_destroy(ptr); \
		(ptr) = NULL; \
	} \
} while (0)

/* Draws a border with a specified line width */
void draw_cairo_border(cairo_t *cairo, struct wlr_fbox fbox, double line_width);

/* Converts X11 color name to ARGB32 (with alpha = 255) */
bool lookup_named_color(const char *name, uint32_t *argb);

/**
 * create_rounded_rect_bg - filled rounded-rectangle background
 * (from labcandy), re-rendered at output scale via scaled buffer so
 * it stays sharp at fractional scales. Falls back to a plain scene
 * rect when radius is 0 or creation fails.
 */
void create_rounded_rect_bg(struct wlr_scene_tree *parent, int width,
	int height, const float color[4], int corner_radius,
	bool lower_to_bottom, uint8_t corner_mask);

#endif /* LABWC_GRAPHIC_HELPERS_H */
