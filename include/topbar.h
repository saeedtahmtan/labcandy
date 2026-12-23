/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LABWC_TOPBAR_H
#define LABWC_TOPBAR_H

#include <stdbool.h>
#include <wayland-server-core.h>

struct output;
struct scaled_font_buffer;
struct view;
struct wl_event_source;
struct wlr_scene_rect;
struct wlr_scene_tree;

/*
 * Multipart dynamic-island style top bar: floating pill segments
 * (clock | battery) centered at the
 * top of each output, dock colors/border, always visible. Like the
 * dock it does not reserve usable area and is not clickable (yet).
 */
struct topbar {
	struct output *output;
	struct wlr_scene_tree *tree;
	struct wl_event_source *timer;
	char clock_text[16];
	char batt_text[16];
	struct scaled_font_buffer *clock_buffer;
	struct scaled_font_buffer *batt_buffer;
	struct wlr_scene_buffer *wifi_node;
	struct wlr_scene_buffer *eth_node;
	struct wlr_scene_buffer *bt_node;
	struct wlr_scene_buffer *right_pill;
	struct wlr_scene_buffer *center_pill;
	bool occluded_now;
	/* per-pill occlusion slides (0 = shown, FULL = slid away) */
	double clock_slide, clock_from, clock_target;
	double status_slide, status_from, status_target;
	int64_t clock_slide_start, status_slide_start;
	bool clock_latch, status_latch;
	struct wlr_scene_buffer *batt_icon_node;
	struct wlr_scene_rect *batt_fill;
	int batt_pct;
	/* animated right-pill sizing */
	int center_w;
	int clock_rel_x, right_rel_x; /* pill positions rel. to tree */
	int box_x, box_w;
	int right_w_cur, right_w_target;
	double right_w_pos, right_w_vel; /* spring state */
	int batt_w;
	bool has_batt, net_now, bt_now, resizing;
	int64_t resize_start_ms;
	/* event sources (netlink / uevent / inotify), -1/NULL if unavailable */
	int netlink_fd, uevent_fd, inotify_fd;
	int bt_watch, bt_parent_watch;
	struct wl_event_source *netlink_src, *uevent_src, *inotify_src;
	/* resting geometry (layout coords) + autohide state */
	int x, y, width;
	int cursor_x, cursor_y;
	bool hiding, sliding, prev_hovering;
	int64_t anim_start_ms;
	struct wl_event_source *anim_timer;
	struct wl_event_source *hide_timer;
};

void topbar_create(struct output *output);
void topbar_destroy(struct output *output);
void topbar_reconfigure(void);
void topbar_cursor_update(int x, int y);
void topbar_autohide_update(void);

#endif /* LABWC_TOPBAR_H */
