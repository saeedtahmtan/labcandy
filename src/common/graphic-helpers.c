// SPDX-License-Identifier: GPL-2.0-only

#include "common/graphic-helpers.h"
#include <cairo.h>
#include <glib.h> /* g_ascii_strcasecmp */
#include <wlr/util/box.h>
#include "common/macros.h"
#include "common/mem.h"
#include "common/scene-helpers.h"
#include "scaled-buffer/scaled-rounded-rect-buffer.h"
#include <string.h>
#include <unistd.h>
#include "scene.h"
#include "common/string-helpers.h"
#include "xcolor-table.h"

/* Draws a border with a specified line width */
void
draw_cairo_border(cairo_t *cairo, struct wlr_fbox fbox, double line_width)
{
	cairo_save(cairo);

	/* The anchor point of a line is in the center */
	fbox.x += line_width / 2.0;
	fbox.y += line_width / 2.0;
	fbox.width -= line_width;
	fbox.height -= line_width;
	cairo_set_line_width(cairo, line_width);
	cairo_rectangle(cairo, fbox.x, fbox.y, fbox.width, fbox.height);
	cairo_stroke(cairo);

	cairo_restore(cairo);
}

/* Sets the cairo color. Splits the single color channels */
void
set_cairo_color(cairo_t *cairo, const float *color)
{
	/*
	 * We are dealing with pre-multiplied colors
	 * but cairo expects unmultiplied colors here
	 */
	float alpha = color[3];

	if (alpha == 0.0f) {
		cairo_set_source_rgba(cairo, 0, 0, 0, 0);
		return;
	}

	cairo_set_source_rgba(cairo, color[0] / alpha, color[1] / alpha,
		color[2] / alpha, alpha);
}

cairo_pattern_t *
color_to_pattern(const float *color)
{
	float alpha = color[3];

	if (alpha == 0.0f) {
		return cairo_pattern_create_rgba(0, 0, 0, 0);
	}

	return cairo_pattern_create_rgba(color[0] / alpha, color[1] / alpha,
		color[2] / alpha, alpha);
}

/*
 * This is used as an optimization in font rendering and errs on the
 * side of returning false (not opaque) for unknown pattern types.
 *
 * The 0.999 alpha threshold was chosen to be greater than 254/255
 * (about 0.996) while leaving some margin for rounding errors.
 */
char *
lucide_icon_find(const char *name)
{
	static const char *dirs[] = { "data/lucide",
		"/usr/local/share/labwc/icons/lucide",
		"/usr/share/labwc/icons/lucide", NULL };
	for (int i = 0; dirs[i]; i++) {
		char *path = strdup_printf("%s/%s.svg", dirs[i], name);
		if (path && access(path, R_OK) == 0) {
			return path;
		}
		zfree(path);
	}
	return NULL;
}

bool
is_pattern_opaque(cairo_pattern_t *pattern)
{
	double alpha = 0;
	int stops = 0;

	/* solid color? */
	if (cairo_pattern_get_rgba(pattern, NULL, NULL, NULL, &alpha)
			== CAIRO_STATUS_SUCCESS) {
		return (alpha >= 0.999);
	}

	/* gradient? */
	if (cairo_pattern_get_color_stop_count(pattern, &stops)
			== CAIRO_STATUS_SUCCESS) {
		for (int s = 0; s < stops; s++) {
			cairo_pattern_get_color_stop_rgba(pattern, s,
				NULL, NULL, NULL, NULL, &alpha);
			if (alpha < 0.999) {
				return false;
			}
		}
		return true;
	}

	return false; /* unknown pattern type */
}

static int
compare_xcolor_entry(const void *a, const void *b)
{
	/* using ASCII version to avoid locale-dependent ordering */
	return g_ascii_strcasecmp((const char *)a,
		color_names + ((const struct xcolor_entry *)b)->name_offset);
}

bool
lookup_named_color(const char *name, uint32_t *argb)
{
	struct xcolor_entry *found = bsearch(name, xcolors, ARRAY_SIZE(xcolors),
		sizeof(struct xcolor_entry), compare_xcolor_entry);
	if (!found) {
		return false;
	}

	*argb = 0xFF000000u | ((uint32_t)found->red << 16)
		| ((uint32_t)found->green << 8) | found->blue;
	return true;
}

static void
surface_bg_opts(struct scaled_rounded_rect_opts *opts, int width, int height,
		int radius, uint8_t corners, uint8_t border_sides,
		const float fill_color[4], const float border_color[4],
		int border_width)
{
	*opts = (struct scaled_rounded_rect_opts) {
		.width = width,
		.height = height,
		.radius = radius,
		.corners = corners,
		.border_sides = border_sides,
		.border_width = border_width,
		.squircle = true,
	};
	if (fill_color) {
		memcpy(opts->fill_color, fill_color, sizeof(opts->fill_color));
	}
	if (border_color) {
		memcpy(opts->border_color, border_color,
			sizeof(opts->border_color));
	}
}

struct wlr_scene_buffer *
surface_bg_create(struct wlr_scene_tree *parent, int x, int y, int width,
		int height, int radius, const float fill_color[4],
		const float border_color[4], int border_width)
{
	struct scaled_rounded_rect_opts opts;
	surface_bg_opts(&opts, width, height, radius, LAB_RR_ALL_CORNERS,
		LAB_RR_ALL_CORNERS, fill_color, border_color, border_width);
	struct scaled_rounded_rect_buffer *bg =
		scaled_rounded_rect_buffer_create(parent, &opts);
	if (!bg) {
		return NULL;
	}
	wlr_scene_node_set_position(&bg->scene_buffer->node, x, y);
	return bg->scene_buffer;
}

void
create_rounded_rect_bg(struct wlr_scene_tree *parent, int width,
	int height, const float color[4], int corner_radius,
	bool lower_to_bottom, uint8_t corner_mask)
{
	if (width <= 0 || height <= 0) {
		return;
	}
	if (corner_radius <= 0 || !corner_mask) {
		struct wlr_scene_rect *rect =
			lab_wlr_scene_rect_create(parent, width, height,
				(float *)color);
		if (lower_to_bottom) {
			wlr_scene_node_lower_to_bottom(&rect->node);
		}
		return;
	}
	if (corner_mask == LAB_RR_ALL_CORNERS) {
		struct wlr_scene_buffer *node = surface_bg_create(parent,
			0, 0, width, height, corner_radius, color,
			/*border_color*/ NULL, /*border_width*/ 0);
		if (node) {
			if (lower_to_bottom) {
				wlr_scene_node_lower_to_bottom(&node->node);
			}
			return;
		}
		/* fall through to the plain-rect fallback below */
	}
	struct scaled_rounded_rect_opts opts;
	surface_bg_opts(&opts, width, height, corner_radius, corner_mask,
		/*border_sides*/ 0, color, /*border_color*/ NULL,
		/*border_width*/ 0);
	struct scaled_rounded_rect_buffer *buf =
		scaled_rounded_rect_buffer_create(parent, &opts);
	if (!buf) {
		struct wlr_scene_rect *rect =
			lab_wlr_scene_rect_create(parent, width, height,
				(float *)color);
		if (lower_to_bottom) {
			wlr_scene_node_lower_to_bottom(&rect->node);
		}
		return;
	}
	if (lower_to_bottom) {
		wlr_scene_node_lower_to_bottom(&buf->scene_buffer->node);
	}
}
