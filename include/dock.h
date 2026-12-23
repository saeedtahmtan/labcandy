/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LABWC_DOCK_H
#define LABWC_DOCK_H

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>

struct lab_data_buffer;
struct output;
struct wlr_scene_buffer;
struct wlr_scene_rect;
struct wlr_scene_tree;

struct dock_app {
	char *id;       /* matched against view app_id */
	char *command;
	char *icon;     /* icon name or absolute path */
	struct wl_list link; /* rc.dock_apps */
};

struct dock_item {
	struct dock_app *app;
	struct dock *dock;
	struct wlr_scene_tree *tree;
	struct wlr_scene_rect *indicator;
	double lift;       /* hover spring offset (negative = lifted) */
	double lift_vel;
	double scale;      /* magnification spring (1 = normal size) */
	double scale_vel;
	struct wlr_scene_buffer *icon_node;
};

struct dock {
	struct output *output;
	struct wlr_scene_tree *tree;
	struct dock_item *items;
	int nr_items;
	int width;
	int height;
	int64_t anim_start_ms;
	double slide_pos, slide_vel; /* entrance spring state */
	struct wl_event_source *anim_timer;
	int follow_x; /* absolute layout x, -1 = centered */
	int cursor_x, cursor_y; /* last known pointer pos */
	struct wl_event_source *hide_timer;
	bool hiding;
	bool sliding;
	bool prev_hovering;
	bool reveal_latch; /* set by 1px edge touch, cleared outside zone */
	int follow_y; /* absolute layout y, -1 = bottom-anchored */
	struct wlr_scene_buffer *bg_node;
};

/*
 * Built-in dock: bar on the overlay layer, one slot per <dock><app>
 * entry in rc.xml. Click launches the app, or focuses its window
 * (clicking the active window minimizes it). A dot under the icon
 * marks running apps. Flat material-colored background, slide-in
 * animation, hover lift, and autohide when occluded.
 */
void dock_create(struct output *output);
void dock_destroy(struct output *output);
void dock_reconfigure(void);
void dock_reposition_all(void);
void dock_update_all(void);
void dock_activate(void *data);
void dock_set_hovered(void *data);
void dock_follow_mouse(int x, int y);
void dock_cursor_update(int x, int y);
void dock_autohide_update(void);
struct dock_item *dock_item_at(int x, int y);

#endif /* LABWC_DOCK_H */
