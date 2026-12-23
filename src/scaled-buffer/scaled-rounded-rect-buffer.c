// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include "scaled-buffer/scaled-rounded-rect-buffer.h"
#include <assert.h>
#include <math.h>
#include <string.h>
#include <cairo.h>
#include "buffer.h"
#include "common/graphic-helpers.h"
#include "common/mem.h"
#include "scaled-buffer/scaled-buffer.h"

static const double deg = 0.017453292519943295;

/* Effective corner radii, clamped when both corners of a side are rounded */
static void
corner_radii(const struct scaled_rounded_rect_opts *o, double r[4])
{
	double rad = o->radius;
	r[0] = (o->corners & LAB_RR_TOP_LEFT) ? rad : 0;
	r[1] = (o->corners & LAB_RR_TOP_RIGHT) ? rad : 0;
	r[2] = (o->corners & LAB_RR_BOTTOM_LEFT) ? rad : 0;
	r[3] = (o->corners & LAB_RR_BOTTOM_RIGHT) ? rad : 0;
	/* index: 0=TL 1=TR 2=BL 3=BR */
	if ((o->corners & LAB_RR_TOP_LEFT) && (o->corners & LAB_RR_TOP_RIGHT)) {
		r[0] = fmin(r[0], o->width / 2.0);
		r[1] = fmin(r[1], o->width / 2.0);
	}
	if ((o->corners & LAB_RR_BOTTOM_LEFT) && (o->corners & LAB_RR_BOTTOM_RIGHT)) {
		r[2] = fmin(r[2], o->width / 2.0);
		r[3] = fmin(r[3], o->width / 2.0);
	}
	if ((o->corners & LAB_RR_TOP_LEFT) && (o->corners & LAB_RR_BOTTOM_LEFT)) {
		r[0] = fmin(r[0], o->height / 2.0);
		r[2] = fmin(r[2], o->height / 2.0);
	}
	if ((o->corners & LAB_RR_TOP_RIGHT) && (o->corners & LAB_RR_BOTTOM_RIGHT)) {
		r[1] = fmin(r[1], o->height / 2.0);
		r[3] = fmin(r[3], o->height / 2.0);
	}
}


static void
corner_path(cairo_t *cr, double cx, double cy, double r, double a0, double a1,
	bool squircle)
{
	if (!squircle) {
		cairo_arc(cr, cx, cy, r, a0, a1);
		return;
	}
	/* Superellipse quadrant, exponent 4 (iOS/macOS continuous corner) */
	const int steps = 16;
	for (int i = 0; i <= steps; i++) {
		double a = a0 + (a1 - a0) * (double)i / steps;
		double c = cos(a), sn = sin(a);
		double x = cx + r * (c >= 0 ? 1 : -1) * pow(fabs(c), 0.5);
		double y = cy + r * (sn >= 0 ? 1 : -1) * pow(fabs(sn), 0.5);
		cairo_line_to(cr, x, y);
	}
}

static struct lab_data_buffer *
draw_buffer(struct scaled_rounded_rect_buffer *self, double scale)
{
	struct scaled_rounded_rect_opts *o = &self->opts;
	double w = o->width, h = o->height;
	if (w <= 0 || h <= 0) {
		return NULL;
	}
	double r[4];
	corner_radii(o, r);

	struct lab_data_buffer *buffer =
		buffer_create_cairo(o->width, o->height, (float)scale);
	if (!buffer) {
		return NULL;
	}

	cairo_t *cr = cairo_create(buffer->surface);
	cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
	cairo_paint(cr);
	cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);

	/* Fill path: rounded where masked, square elsewhere */
	cairo_new_sub_path(cr);
	cairo_move_to(cr, r[0], 0);
	cairo_line_to(cr, w - r[1], 0);
	if (r[1] > 0) {
		corner_path(cr, w - r[1], r[1], r[1], -90 * deg, 0, o->squircle);
	}
	cairo_line_to(cr, w, h - r[3]);
	if (r[3] > 0) {
		corner_path(cr, w - r[3], h - r[3], r[3], 0, 90 * deg, o->squircle);
	}
	cairo_line_to(cr, r[2], h);
	if (r[2] > 0) {
		corner_path(cr, r[2], h - r[2], r[2], 90 * deg, 180 * deg, o->squircle);
	}
	cairo_line_to(cr, 0, r[0]);
	if (r[0] > 0) {
		corner_path(cr, r[0], r[0], r[0], 180 * deg, 270 * deg, o->squircle);
	}
	cairo_close_path(cr);

	cairo_pattern_t *pattern = o->fill_pattern;
	cairo_pattern_t *tmp_pattern = NULL;
	if (!pattern) {
		tmp_pattern = color_to_pattern(o->fill_color);
		pattern = tmp_pattern;
	} else if (o->fill_translate_y != 0.0) {
		cairo_matrix_t m;
		cairo_matrix_init_translate(&m, 0, o->fill_translate_y);
		cairo_pattern_set_matrix(pattern, &m);
	}
	cairo_set_source(cr, pattern);
	cairo_fill(cr);
	if (tmp_pattern) {
		cairo_pattern_destroy(tmp_pattern);
	} else if (o->fill_translate_y != 0.0) {
		cairo_matrix_t m;
		cairo_matrix_init_identity(&m);
		cairo_pattern_set_matrix(pattern, &m);
	}

	/* Border: straight sides, then arcs (arc width clamped to radius) */
	if (o->border_width > 0 && o->border_sides) {
		double bw = o->border_width, half = bw / 2.0;
		cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
		set_cairo_color(cr, o->border_color);
		cairo_set_line_width(cr, bw);
		cairo_new_path(cr);
		if (o->border_sides & LAB_RR_TOP) {
			cairo_move_to(cr, (o->corners & LAB_RR_TOP_LEFT) ? r[0] : 0, half);
			cairo_line_to(cr,
				(o->corners & LAB_RR_TOP_RIGHT) ? w - r[1] : w, half);
		}
		if (o->border_sides & LAB_RR_RIGHT) {
			cairo_move_to(cr, w - half,
				(o->corners & LAB_RR_TOP_RIGHT) ? r[1] : 0);
			cairo_line_to(cr, w - half,
				(o->corners & LAB_RR_BOTTOM_RIGHT) ? h - r[3] : h);
		}
		if (o->border_sides & LAB_RR_BOTTOM) {
			cairo_move_to(cr,
				(o->corners & LAB_RR_BOTTOM_LEFT) ? r[2] : 0, h - half);
			cairo_line_to(cr,
				(o->corners & LAB_RR_BOTTOM_RIGHT) ? w - r[3] : w, h - half);
		}
		if (o->border_sides & LAB_RR_LEFT) {
			cairo_move_to(cr, half,
				(o->corners & LAB_RR_TOP_LEFT) ? r[0] : 0);
			cairo_line_to(cr, half,
				(o->corners & LAB_RR_BOTTOM_LEFT) ? h - r[2] : h);
		}
		cairo_stroke(cr);

		/* Corner arcs adjacent to a stroked side */
		struct { uint8_t corner; double cx, cy; double start, end; } arcs[4] = {
			{ LAB_RR_TOP_LEFT, r[0], r[0], 180 * deg, 270 * deg },
			{ LAB_RR_TOP_RIGHT, w - r[1], r[1], -90 * deg, 0 },
			{ LAB_RR_BOTTOM_RIGHT, w - r[3], h - r[3], 0, 90 * deg },
			{ LAB_RR_BOTTOM_LEFT, r[2], h - r[2], 90 * deg, 180 * deg },
		};
		double radii[4] = { r[0], r[1], r[3], r[2] };
		for (int i = 0; i < 4; i++) {
			if (!(o->corners & arcs[i].corner) || radii[i] <= 0) {
				continue;
			}
			/* Only stroke arc if a neighbouring side is stroked */
			bool top = arcs[i].corner == LAB_RR_TOP_LEFT
				|| arcs[i].corner == LAB_RR_TOP_RIGHT;
			bool left = arcs[i].corner == LAB_RR_TOP_LEFT
				|| arcs[i].corner == LAB_RR_BOTTOM_LEFT;
			uint8_t sides = top ? (LAB_RR_TOP) : (LAB_RR_BOTTOM);
			sides |= left ? (LAB_RR_LEFT) : (LAB_RR_RIGHT);
			if (!(o->border_sides & sides)) {
				continue;
			}
			double lw = fmin(bw, radii[i]);
			double rr = radii[i] - lw / 2.0;
			cairo_set_line_width(cr, lw);
			cairo_new_path(cr);
			if (o->squircle) {
				const int steps = 16;
				for (int k = 0; k <= steps; k++) {
					double a = arcs[i].start
						+ (arcs[i].end - arcs[i].start) * k / steps;
					double c = cos(a), sn = sin(a);
					double x = arcs[i].cx + rr * (c >= 0 ? 1 : -1) * pow(fabs(c), 0.5);
					double y = arcs[i].cy + rr * (sn >= 0 ? 1 : -1) * pow(fabs(sn), 0.5);
					if (k == 0) {
						cairo_move_to(cr, x, y);
					} else {
						cairo_line_to(cr, x, y);
					}
				}
			} else {
				cairo_move_to(cr,
					arcs[i].cx + rr * cos(arcs[i].start),
					arcs[i].cy + rr * sin(arcs[i].start));
				cairo_arc(cr, arcs[i].cx, arcs[i].cy, rr,
					arcs[i].start, arcs[i].end);
			}
			cairo_stroke(cr);
		}
	}

	cairo_surface_flush(buffer->surface);
	cairo_destroy(cr);
	return buffer;
}

static struct lab_data_buffer *
_create_buffer(struct scaled_buffer *scaled_buffer, double scale)
{
	struct scaled_rounded_rect_buffer *self = scaled_buffer->data;
	return draw_buffer(self, scale);
}

static void
_destroy(struct scaled_buffer *scaled_buffer)
{
	struct scaled_rounded_rect_buffer *self = scaled_buffer->data;
	if (self->opts.fill_pattern) {
		cairo_pattern_destroy(self->opts.fill_pattern);
	}
	free(self);
}

static bool
_equal(struct scaled_buffer *a, struct scaled_buffer *b)
{
	struct scaled_rounded_rect_buffer *x = a->data, *y = b->data;
	struct scaled_rounded_rect_opts *o = &x->opts, *p = &y->opts;
	return o->width == p->width && o->height == p->height
		&& o->radius == p->radius && o->corners == p->corners
		&& o->border_sides == p->border_sides
		&& o->border_width == p->border_width
		&& o->fill_pattern == p->fill_pattern
		&& o->fill_translate_y == p->fill_translate_y
		&& !memcmp(o->border_color, p->border_color, sizeof(o->border_color))
		&& (o->fill_pattern || !memcmp(o->fill_color, p->fill_color,
			sizeof(o->fill_color)));
}

static const struct scaled_buffer_impl impl = {
	.create_buffer = _create_buffer,
	.destroy = _destroy,
	.equal = _equal,
};

struct scaled_rounded_rect_buffer *
scaled_rounded_rect_buffer_create(struct wlr_scene_tree *parent,
		const struct scaled_rounded_rect_opts *opts)
{
	assert(parent);
	assert(opts);

	struct scaled_buffer *scaled_buffer = scaled_buffer_create(
		parent, &impl, /* drop_buffer */ true);
	struct scaled_rounded_rect_buffer *self = znew(*self);
	self->scaled_buffer = scaled_buffer;
	self->scene_buffer = scaled_buffer->scene_buffer;
	self->opts = *opts;
	if (opts->fill_pattern) {
		cairo_pattern_reference(opts->fill_pattern);
	}
	scaled_buffer->data = self;

	scaled_buffer_request_update(scaled_buffer, opts->width, opts->height);
	return self;
}
