/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LABWC_LAB_BUTTON_H
#define LABWC_LAB_BUTTON_H

#include <stdbool.h>
#include <stdint.h>

struct font;
struct view;
struct wlr_scene_tree;

struct lab_button {
	struct wlr_scene_tree *normal_tree;
	struct wlr_scene_tree *active_tree;
	char *label;
	char *icon;
};

/*
 * Reusable two-state button (normal/active) with optional icon,
 * label and right-aligned suffix (e.g. submenu arrow). Icons may be
 * theme names (resolved via hicolor/pixmaps search, PNG/XPM/SVG) or
 * absolute file paths; with libsfdo, theme names fall back to the
 * icon-theme lookup. Optionally shows a live window icon (icon_view).
 */
struct lab_button_opts {
	struct wlr_scene_tree *parent;
	int width;
	int height;
	int radius;
	uint8_t corner_mask;
	const float *bg;
	const float *bg_active;
	const float *text;
	const float *text_active;
	const char *label;
	bool markup;
	struct font *font;
	const char *icon;      /* theme name or file path, may be NULL */
	struct view *icon_view; /* live window icon, may be NULL */
	int icon_size;          /* 0 = height - 2 * padding_x */
	int padding_x;
	const char *arrow;      /* optional right-aligned suffix */
};

struct lab_button *lab_button_create(const struct lab_button_opts *opts);
void lab_button_set_active(struct lab_button *button, bool active);
/* Frees CPU-side state only; scene nodes are owned by the parent tree */
void lab_button_destroy(struct lab_button *button);

#endif /* LABWC_LAB_BUTTON_H */
