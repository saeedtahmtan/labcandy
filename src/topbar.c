// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include "topbar.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wlr/types/wlr_output_layout.h>
#include "scene.h"
#include <wlr/util/log.h>
#include "common/anim.h"
#include "common/font.h"
#include "common/graphic-helpers.h"
#include "common/lab-scene-rect.h"
#include "common/mem.h"
#include "common/scene-helpers.h"
#include "common/string-helpers.h"
#include "config/rcxml.h"
#include "labwc.h"
#include "output.h"
#include "img/img.h"
#include "scaled-buffer/scaled-font-buffer.h"
#include "scaled-buffer/scaled-img-buffer.h"
#include "scaled-buffer/scaled-rounded-rect-buffer.h"
#include "theme.h"
#include "view.h"

#define TOPBAR_HEIGHT 36
#define TOPBAR_ZONE_MARGIN 16
#define TOPBAR_SLIDE_FULL (TOPBAR_HEIGHT + TOPBAR_MARGIN_TOP + 8)
#define TOPBAR_MARGIN_TOP 10
#define SEG_GAP 10
#define SEG_PAD 14
#define STATUS_ICON_SIZE 18
#define STATUS_ICON_GAP 8
#define BATTERY_ICON_W 30 /* 2:1 with height */
#define BATTERY_ICON_H 15
/* fill rect inside the wide battery outline (display px) */
#define BATT_FILL_OFF_X 5 /* 1px gap inside shell */
#define BATT_FILL_OFF_Y 4
#define BATT_FILL_MAX_W 14 /* 2:1 with height, 1px gap in shell */
#define BATT_FILL_H 7

static const float transparent_color[4] = { 0, 0, 0, 0 };

static void topbar_autohide_one(struct topbar *topbar);
static void topbar_ensure_anim_timer(struct topbar *topbar);
static void topbar_start_animation(struct topbar *topbar);
static void topbar_apply_layout(struct topbar *topbar);
static bool topbar_is_occluded(struct topbar *topbar);
static void topbar_update_pill_visibility(struct topbar *topbar);
static void topbar_update_pill_slides(struct topbar *topbar);
static void topbar_refresh_right_pill(struct topbar *topbar);
static void topbar_check_status(struct topbar *topbar);
static void topbar_check_battery(struct topbar *topbar);
static int topbar_desired_right_width(struct topbar *topbar, bool net_now,
	bool bt_now);
static void topbar_apply_layout(struct topbar *topbar);

static struct wlr_scene_buffer *
topbar_pill(struct topbar *topbar, int x, int width)
{
	if (rc.topbar_background == 0) {
		return NULL; /* content floats without a pill background */
	}
	struct theme *theme = rc.theme;
	/* Island pill: the universal surface background, as the dock */
	return surface_bg_create(topbar->tree, x, 0, width, TOPBAR_HEIGHT,
		TOPBAR_HEIGHT / 2, theme->dock_bg_color,
		theme->dock_border_color, theme->dock_border_width);
}

/* Straight RGBA the Lucide strokes are recolored to (set per topbar) */
static float topbar_icon_color[4] = { 1, 1, 1, 1 };

static void
topbar_recolor_icon(cairo_t *cr, int w, int h)
{
	cairo_set_operator(cr, CAIRO_OPERATOR_ATOP);
	cairo_set_source_rgba(cr, topbar_icon_color[0],
		topbar_icon_color[1], topbar_icon_color[2],
		topbar_icon_color[3]);
	cairo_rectangle(cr, 0, 0, w, h);
	cairo_fill(cr);
}

static struct wlr_scene_buffer *
topbar_load_icon(struct topbar *topbar, const char *name, int x, int y,
		int w, int h)
{
	char *path = lucide_icon_find(name);
	struct lab_img *img = path
		? lab_img_load(LAB_IMG_SVG, path, NULL) : NULL;
	zfree(path);
	if (!img) {
		return NULL;
	}
	lab_img_add_modifier(img, topbar_recolor_icon);
	struct scaled_img_buffer *buf = scaled_img_buffer_create(
		topbar->tree, img, w, h);
	lab_img_destroy(img);
	if (!buf) {
		return NULL;
	}
	wlr_scene_node_set_position(&buf->scene_buffer->node, x, y);
	return buf->scene_buffer;
}

static void
net_state(bool *wifi_up, bool *wired_up)
{
	*wifi_up = false;
	*wired_up = false;
	DIR *d = opendir("/sys/class/net");
	if (!d) {
		return;
	}
	struct dirent *ent;
	while ((ent = readdir(d))) {
		if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")
				|| !strcmp(ent->d_name, "lo")) {
			continue;
		}
		char path[512];
		snprintf(path, sizeof(path), "/sys/class/net/%s/operstate",
			ent->d_name);
		FILE *f = fopen(path, "r");
		if (!f) {
			continue;
		}
		char state[32] = "";
		bool up = fgets(state, sizeof(state), f)
			&& !strcmp(state, "up\n");
		fclose(f);
		if (up) {
			/* Prefer L2 carrier when the driver exposes it:
			 * works the same under NetworkManager, iwd, or
			 * systemd-networkd, and avoids showing an icon for
			 * a plugged-but-unlinked cable. */
			snprintf(path, sizeof(path), "/sys/class/net/%s/carrier",
				ent->d_name);
			f = fopen(path, "r");
			if (f) {
				char carrier[8] = "";
				up = fgets(carrier, sizeof(carrier), f)
					&& carrier[0] == '1';
				fclose(f);
			}
		}
		if (!up) {
			continue;
		}
		snprintf(path, sizeof(path), "/sys/class/net/%s/wireless",
			ent->d_name);
		if (access(path, F_OK) == 0) {
			*wifi_up = true;
		} else {
			*wired_up = true;
		}
	}
	closedir(d);
}

static bool
bt_present(void)
{
	DIR *d = opendir("/sys/class/bluetooth");
	if (!d) {
		return false;
	}
	struct dirent *ent;
	bool found = false;
	while ((ent = readdir(d))) {
		if (strcmp(ent->d_name, ".") && strcmp(ent->d_name, "..")) {
			found = true;
			break;
		}
	}
	closedir(d);
	return found;
}

static bool
read_battery(char *buf, size_t size)
{
	static const char *names[] = { "BAT0", "BAT1", "CMB0", "BAT" };
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		char path[128];
		snprintf(path, sizeof(path),
			"/sys/class/power_supply/%s/capacity", names[i]);
		FILE *f = fopen(path, "r");
		if (!f) {
			continue;
		}
		int pct = -1;
		if (fscanf(f, "%d", &pct) == 1 && pct >= 0 && pct <= 100) {
			snprintf(buf, size, "%d%%", pct);
			fclose(f);
			return true;
		}
		fclose(f);
	}
	return false;
}

/* Charge color: red -> yellow -> green across 0..100% */
static void
battery_color(int pct, float out[4])
{
	static const float red[3] = { 0.925f, 0.45f, 0.43f }; /* pastel-leaning */
	static const float yellow[3] = { 0.96f, 0.79f, 0.42f }; /* pastel-leaning */
	static const float green[3] = { 0.44f, 0.81f, 0.51f }; /* pastel-leaning */
	float t = pct / 100.0f;
	const float *a, *b;
	float f;
	if (t < 0.5f) {
		a = red; b = yellow; f = t * 2.0f;
	} else {
		a = yellow; b = green; f = (t - 0.5f) * 2.0f;
	}
	for (int i = 0; i < 3; i++) {
		out[i] = a[i] + (b[i] - a[i]) * f;
	}
	out[3] = 1.0f;
}

static void
topbar_check_battery(struct topbar *topbar)
{
	struct theme *theme = rc.theme;
	if (!topbar->batt_buffer) {
		return;
	}
	char batt[16] = "";
	if (read_battery(batt, sizeof(batt))
			&& strcmp(batt, topbar->batt_text)) {
		snprintf(topbar->batt_text, sizeof(topbar->batt_text),
			"%s", batt);
		scaled_font_buffer_update(topbar->batt_buffer, batt, -1,
			&rc.font_osd, theme->osd_label_text_color,
			transparent_color);
		/* batt_w stays at the create-time max ("100%") on purpose:
		 * percentage changes only resize the fill inside the
		 * battery icon, never the pill container. */
	}
	int pct = atoi(topbar->batt_text);
	if (pct != topbar->batt_pct) {
		topbar->batt_pct = pct;
		if (topbar->batt_fill) {
			float color[4];
			battery_color(pct, color);
			wlr_scene_rect_set_color(topbar->batt_fill, color);
			wlr_scene_rect_set_size(topbar->batt_fill,
				pct * BATT_FILL_MAX_W / 100, BATT_FILL_H);
		}
	}
}

/* Re-read link/bluetooth state, toggle icons, and animate the
 * pill width toward the new desired width when it changed. */
static void
topbar_check_status(struct topbar *topbar)
{
	bool wifi_up, wired_up;
	net_state(&wifi_up, &wired_up);
	bool bt_now = bt_present();
	topbar->net_now = wifi_up || wired_up;
	topbar->bt_now = bt_now;
	topbar->occluded_now = topbar_is_occluded(topbar);
	topbar_update_pill_slides(topbar);
	topbar_update_pill_visibility(topbar);
	if (topbar->wifi_node) {
		wlr_scene_node_set_enabled(&topbar->wifi_node->node, wifi_up);
	}
	if (topbar->eth_node) {
		wlr_scene_node_set_enabled(&topbar->eth_node->node,
			!wifi_up && wired_up);
	}
	if (topbar->bt_node) {
		wlr_scene_node_set_enabled(&topbar->bt_node->node, bt_now);
	}
	int target = topbar_desired_right_width(topbar,
		topbar->net_now, bt_now);
	if (!topbar->resizing && topbar->right_w_cur != target) {
		/* heal a resize interrupted by autohide/slide */
		topbar->right_w_cur = target;
		topbar_refresh_right_pill(topbar);
	}
	if (target != topbar->right_w_target) {
		topbar->right_w_target = target;
		topbar->resizing = true; /* spring keeps current vel */
		topbar->resize_start_ms = lab_anim_now_ms();
		topbar_ensure_anim_timer(topbar);
	}
	topbar_apply_layout(topbar);
}

static int
topbar_desired_right_width(struct topbar *topbar, bool net_now, bool bt_now)
{
	if (!net_now && !bt_now && !topbar->has_batt) {
		return 0;
	}
	return 2 * SEG_PAD
		+ (net_now ? STATUS_ICON_SIZE + STATUS_ICON_GAP : 0)
		+ (bt_now ? STATUS_ICON_SIZE + STATUS_ICON_GAP : 0)
		+ (topbar->has_batt ? 31 /* text gap after cap glyph */ : 0)
		+ topbar->batt_w;
}

static bool
topbar_pill_visible(struct topbar *topbar)
{
	return rc.topbar_background == 1
		|| (rc.topbar_background == 2 && topbar->occluded_now);
}

static void
topbar_update_pill_visibility(struct topbar *topbar)
{
	bool visible = topbar_pill_visible(topbar);
	if (topbar->center_pill) {
		wlr_scene_node_set_enabled(&topbar->center_pill->node, visible);
	}
	if (topbar->right_pill) {
		bool show = topbar->right_w_cur > 0
			|| topbar->right_w_target > 0;
		wlr_scene_node_set_enabled(&topbar->right_pill->node,
			visible && show);
	}
}

/* Re-render the right pill background at its exact current width
 * (dest-size stretching during resize animation is transient) */
static void
topbar_refresh_right_pill(struct topbar *topbar)
{
	if (!topbar->right_pill) {
		return;
	}
	struct wlr_scene_buffer *old = topbar->right_pill;
	struct wlr_scene_buffer *neu = topbar_pill(topbar,
		topbar->right_rel_x, MAX(topbar->right_w_cur, 1));
	if (!neu) {
		return;
	}
	wlr_scene_node_place_below(&neu->node, &old->node);
	wlr_scene_node_destroy(&old->node);
	topbar->right_pill = neu;
	wlr_scene_node_set_enabled(&neu->node,
		topbar_pill_visible(topbar));
}

static void
topbar_apply_layout(struct topbar *topbar)
{
	int rw = topbar->right_w_cur;
	bool show = rw > 0 || topbar->right_w_target > 0;
	/* Clock pill stays screen-centered; status pill anchors right */
	topbar->clock_rel_x = (topbar->box_w - topbar->center_w) / 2;
	topbar->right_rel_x = topbar->box_w - rw - TOPBAR_MARGIN_TOP;
	topbar->width = topbar->box_w;
	topbar->x = topbar->box_x;
	if (!topbar->sliding && !topbar->hiding) {
		wlr_scene_node_set_position(&topbar->tree->node,
			topbar->x, topbar->y);
	}
	if (topbar->center_pill) {
		wlr_scene_node_set_enabled(&topbar->center_pill->node,
			topbar_pill_visible(topbar)
				&& topbar->clock_slide < TOPBAR_SLIDE_FULL
				&& !topbar->hiding);
		wlr_scene_node_set_position(&topbar->center_pill->node,
			topbar->clock_rel_x, -(int)lround(topbar->clock_slide));
	}
	if (topbar->clock_buffer) {
		wlr_scene_node_set_position(
			&topbar->clock_buffer->scene_buffer->node,
			topbar->clock_rel_x + SEG_PAD,
			(TOPBAR_HEIGHT - topbar->clock_buffer->height) / 2
				- (int)lround(topbar->clock_slide));
	}
	int rx = topbar->right_rel_x;
	int iy = (TOPBAR_HEIGHT - STATUS_ICON_SIZE) / 2
		- (int)lround(topbar->status_slide);
	if (topbar->right_pill) {
		wlr_scene_buffer_set_dest_size(topbar->right_pill,
			MAX(rw, 1), TOPBAR_HEIGHT);
		wlr_scene_node_set_enabled(&topbar->right_pill->node,
			show && topbar_pill_visible(topbar)
				&& topbar->status_slide < TOPBAR_SLIDE_FULL);
		wlr_scene_node_set_position(&topbar->right_pill->node, rx,
			-(int)lround(topbar->status_slide));
	}
	int ix = rx + SEG_PAD;
	if (topbar->wifi_node) {
		wlr_scene_node_set_position(&topbar->wifi_node->node, ix, iy);
	}
	if (topbar->eth_node) {
		wlr_scene_node_set_position(&topbar->eth_node->node, ix, iy);
	}
	if (topbar->net_now) {
		ix += STATUS_ICON_SIZE + STATUS_ICON_GAP;
	}
	if (topbar->bt_node) {
		wlr_scene_node_set_position(&topbar->bt_node->node, ix, iy);
	}
	if (topbar->bt_now) {
		ix += STATUS_ICON_SIZE + STATUS_ICON_GAP;
	}
	if (topbar->batt_icon_node) {
		int biy = (TOPBAR_HEIGHT - BATTERY_ICON_H) / 2 + 1 /* optical center */
			- (int)lround(topbar->status_slide);
		wlr_scene_node_set_position(&topbar->batt_icon_node->node,
			ix, biy);
		if (topbar->batt_fill) {
			wlr_scene_node_set_position(&topbar->batt_fill->node,
				ix + BATT_FILL_OFF_X, biy + BATT_FILL_OFF_Y);
		}
		ix += 31; /* text gap after cap glyph */
	}
	if (topbar->batt_buffer) {
		wlr_scene_node_set_position(
			&topbar->batt_buffer->scene_buffer->node, ix,
			(TOPBAR_HEIGHT - topbar->batt_buffer->height) / 2
				- (int)lround(topbar->status_slide));
	}
}

static int
topbar_tick(void *data)
{
	struct topbar *topbar = data;
	struct theme *theme = rc.theme;

	/* Clock (update text buffer only on minute change) */
	char now[16];
	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);
	struct tm tm;
	localtime_r(&ts.tv_sec, &tm);
	strftime(now, sizeof(now), "%H:%M", &tm);
	if (strcmp(now, topbar->clock_text)) {
		snprintf(topbar->clock_text, sizeof(topbar->clock_text),
			"%s", now);
		scaled_font_buffer_update(topbar->clock_buffer, now, -1,
			&rc.font_osd, theme->osd_label_text_color,
			transparent_color);
	}

	/* Backstop refresh (events normally beat this to it), then
	 * sleep until the next minute boundary instead of polling. */
	topbar_check_battery(topbar);
	topbar_check_status(topbar);
	int64_t delay_ms = (int64_t)(60 - tm.tm_sec) * 1000
		- ts.tv_nsec / 1000000;
	if (delay_ms < 50) {
		delay_ms = 50;
	}
	wl_event_source_timer_update(topbar->timer, delay_ms);
	return 1;
}
/* --- event-driven status (no 1s polling) --- */

static int
topbar_netlink_cb(int fd, uint32_t mask, void *data)
{
	char buf[4096];
	while (recv(fd, buf, sizeof(buf), MSG_DONTWAIT) > 0) {
	}
	topbar_check_status(data);
	return 0;
}

static int
topbar_uevent_cb(int fd, uint32_t mask, void *data)
{
	char buf[8192];
	bool battery = false;
	ssize_t n;
	while ((n = recv(fd, buf, sizeof(buf) - 1, MSG_DONTWAIT)) > 0) {
		buf[n] = '\0';
		if (strstr(buf, "power_supply")) {
			battery = true;
		}
	}
	if (battery) {
		topbar_check_battery(data);
		topbar_check_status(data);
	}
	return 0;
}

static int
topbar_inotify_cb(int fd, uint32_t mask, void *data)
{
	struct topbar *topbar = data;
	char buf[4096];
	ssize_t n;
	while ((n = read(fd, buf, sizeof(buf))) > 0) {
		char *p = buf;
		while (p < buf + n) {
			struct inotify_event *ev = (void *)p;
			if (ev->wd == topbar->bt_parent_watch && ev->len
					&& !strcmp(ev->name, "bluetooth")
					&& topbar->bt_watch < 0) {
				topbar->bt_watch = inotify_add_watch(fd,
					"/sys/class/bluetooth",
					IN_CREATE | IN_DELETE
					| IN_MOVED_FROM | IN_MOVED_TO);
			}
			topbar_check_status(topbar);
			p += sizeof(*ev) + ev->len;
		}
	}
	return 0;
}

static void
topbar_setup_events(struct topbar *topbar)
{
	topbar->netlink_fd = -1;
	topbar->uevent_fd = -1;
	topbar->inotify_fd = -1;
	topbar->bt_watch = -1;
	topbar->bt_parent_watch = -1;

	int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK, NETLINK_ROUTE);
	if (fd >= 0) {
		struct sockaddr_nl sa = { .nl_family = AF_NETLINK,
			.nl_groups = RTMGRP_LINK };
		if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0) {
			topbar->netlink_fd = fd;
			topbar->netlink_src = wl_event_loop_add_fd(
				server.wl_event_loop, fd, WL_EVENT_READABLE,
				topbar_netlink_cb, topbar);
		} else {
			close(fd);
		}
	}

	fd = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK,
		NETLINK_KOBJECT_UEVENT);
	if (fd >= 0) {
		struct sockaddr_nl sa = { .nl_family = AF_NETLINK,
			.nl_groups = 1 };
		if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0) {
			topbar->uevent_fd = fd;
			topbar->uevent_src = wl_event_loop_add_fd(
				server.wl_event_loop, fd, WL_EVENT_READABLE,
				topbar_uevent_cb, topbar);
		} else {
			close(fd);
		}
	}

	fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (fd >= 0) {
		topbar->inotify_fd = fd;
		topbar->bt_parent_watch = inotify_add_watch(fd, "/sys/class",
			IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO);
		topbar->bt_watch = inotify_add_watch(fd,
			"/sys/class/bluetooth",
			IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO);
		topbar->inotify_src = wl_event_loop_add_fd(
			server.wl_event_loop, fd, WL_EVENT_READABLE,
			topbar_inotify_cb, topbar);
	}
}

void
topbar_create(struct output *output)
{
	assert(output);
	if (!rc.theme) {
		output->topbar = NULL;
		return;
	}
	if (!rc.topbar_enabled) {
		output->topbar = NULL;
		return;
	}
	struct theme *theme = rc.theme;
	struct topbar *topbar = znew(*topbar);
	topbar->output = output;

	{
		float a = theme->osd_label_text_color[3];
		topbar_icon_color[0] = a > 0.001f
			? theme->osd_label_text_color[0] / a : 1.0f;
		topbar_icon_color[1] = a > 0.001f
			? theme->osd_label_text_color[1] / a : 1.0f;
		topbar_icon_color[2] = a > 0.001f
			? theme->osd_label_text_color[2] / a : 1.0f;
		topbar_icon_color[3] = a > 0.001f ? a : 1.0f;
	}
	bool wifi_up0, wired_up0;
	net_state(&wifi_up0, &wired_up0);
	bool bt0 = bt_present();
	bool have_batt = read_battery(topbar->batt_text,
		sizeof(topbar->batt_text));
	int clock_w = font_width(&rc.font_osd, "00:00");
	int batt_w = have_batt ? font_width(&rc.font_osd, "100%") : 0;
	topbar->has_batt = have_batt;
	topbar->batt_w = batt_w;
	topbar->net_now = wifi_up0 || wired_up0;
	topbar->bt_now = bt0;

	int center_w = 2 * SEG_PAD + clock_w; /* clock alone */
	topbar->center_w = center_w;
	topbar->right_w_cur = topbar->right_w_target =
		topbar_desired_right_width(topbar, topbar->net_now,
			topbar->bt_now);
	topbar->right_w_pos = topbar->right_w_cur;

	struct wlr_box box;
	wlr_output_layout_get_box(server.output_layout,
		output->wlr_output, &box);
	topbar->box_x = box.x;
	topbar->box_w = box.width;
	topbar->y = box.y + TOPBAR_MARGIN_TOP;
	topbar->cursor_x = -1;
	topbar->cursor_y = -1;
	topbar->tree = lab_wlr_scene_tree_create(output->layer_tree[3]);
	wlr_scene_node_set_position(&topbar->tree->node, topbar->x, topbar->y);

	/* Center island: clock alone */
	int cx = 0;
	topbar->center_pill = topbar_pill(topbar, cx, center_w);
	topbar->clock_buffer = scaled_font_buffer_create(topbar->tree);
	scaled_font_buffer_update(topbar->clock_buffer,
		topbar->clock_text[0] ? topbar->clock_text : "00:00", -1,
		&rc.font_osd, theme->osd_label_text_color, transparent_color);
	wlr_scene_node_set_position(&topbar->clock_buffer->scene_buffer->node,
		cx + SEG_PAD,
		(TOPBAR_HEIGHT - topbar->clock_buffer->height) / 2);

	/* Right island: connection icons (wifi/ethernet, bluetooth)
	 * + battery. Always created; width animates in/out as the
	 * hardware state changes (see topbar_tick/topbar_apply_layout). */
	{
		int rx = cx + center_w + SEG_GAP;
		int iy = (TOPBAR_HEIGHT - STATUS_ICON_SIZE) / 2;
		topbar->right_pill = topbar_pill(topbar, rx,
			MAX(topbar->right_w_cur, 1));
		topbar->wifi_node = topbar_load_icon(topbar, "wifi",
			rx + SEG_PAD, iy, STATUS_ICON_SIZE, STATUS_ICON_SIZE);
		topbar->eth_node = topbar_load_icon(topbar, "ethernet-port",
			rx + SEG_PAD, iy, STATUS_ICON_SIZE, STATUS_ICON_SIZE);
		topbar->bt_node = topbar_load_icon(topbar, "bluetooth",
			rx + SEG_PAD, iy, STATUS_ICON_SIZE, STATUS_ICON_SIZE);
		if (have_batt) {
			topbar->batt_icon_node = topbar_load_icon(topbar,
				"battery", rx + SEG_PAD,
				(TOPBAR_HEIGHT - BATTERY_ICON_H) / 2 + 1,
				BATTERY_ICON_W, BATTERY_ICON_H);
			float fill_color[4] = { 0.25f, 0.75f, 0.35f, 1.0f };
			topbar->batt_fill = lab_wlr_scene_rect_create(
				topbar->tree, 1, BATT_FILL_H, fill_color);
			if (topbar->batt_icon_node && topbar->batt_fill) {
				wlr_scene_node_place_below(
					&topbar->batt_fill->node,
					&topbar->batt_icon_node->node);
			}
			topbar->batt_buffer = scaled_font_buffer_create(topbar->tree);
			scaled_font_buffer_update(topbar->batt_buffer,
				topbar->batt_text, -1, &rc.font_osd,
				theme->osd_label_text_color, transparent_color);
		}
		topbar_check_battery(topbar);
		topbar_apply_layout(topbar);
		topbar_check_status(topbar);
	}

	output->topbar = topbar;
	topbar->timer = wl_event_loop_add_timer(server.wl_event_loop,
		topbar_tick, topbar);
	wl_event_source_timer_update(topbar->timer, 250);
	topbar_setup_events(topbar);
	topbar_start_animation(topbar);
}

void
topbar_destroy(struct output *output)
{
	if (!output || !output->topbar) {
		return;
	}
	struct topbar *topbar = output->topbar;
	if (topbar->timer) {
		wl_event_source_remove(topbar->timer);
	}
	if (topbar->anim_timer) {
		wl_event_source_remove(topbar->anim_timer);
	}
	if (topbar->hide_timer) {
		wl_event_source_remove(topbar->hide_timer);
	}
	if (topbar->netlink_src) {
		wl_event_source_remove(topbar->netlink_src);
	}
	if (topbar->uevent_src) {
		wl_event_source_remove(topbar->uevent_src);
	}
	if (topbar->inotify_src) {
		wl_event_source_remove(topbar->inotify_src);
	}
	if (topbar->netlink_fd >= 0) {
		close(topbar->netlink_fd);
	}
	if (topbar->uevent_fd >= 0) {
		close(topbar->uevent_fd);
	}
	if (topbar->inotify_fd >= 0) {
		close(topbar->inotify_fd);
	}
	wlr_scene_node_destroy(&topbar->tree->node);
	free(topbar);
	output->topbar = NULL;
}

void
topbar_reconfigure(void)
{
	struct output *output;
	wl_list_for_each(output, &server.outputs, link) {
		topbar_destroy(output);
		topbar_create(output);
	}
}


/* Occupation span: one continuous rect from the clock pill's left
 * edge to the status pill's right edge, gaps included, so a window
 * covering only the gap still counts as occupying the bar. */
static int
topbar_pill_rects(struct topbar *topbar, struct wlr_box rects[2])
{
	int x0 = topbar->box_x + topbar->clock_rel_x;
	int x1 = x0 + topbar->center_w;
	if (topbar->right_w_cur > 0 || topbar->right_w_target > 0) {
		x1 = topbar->box_x + topbar->right_rel_x
			+ topbar->right_w_target;
	}
	rects[0] = (struct wlr_box) { .x = x0, .y = topbar->y,
		.width = x1 - x0, .height = TOPBAR_HEIGHT };
	return 1;
}

static bool
topbar_is_occluded(struct topbar *topbar)
{
	struct wlr_box rects[2];
	int n = topbar_pill_rects(topbar, rects);
	struct view *view;
	wl_list_for_each(view, &server.views, link) {
		if (!view->mapped || view->minimized) {
			continue;
		}
		struct wlr_box vb = { .x = view->current.x - 8,
			.y = view->current.y - 8,
			.width = view->current.width + 16,
			.height = view->current.height + 16 };
		for (int i = 0; i < n; i++) {
			if (rects[i].x < vb.x + vb.width
					&& rects[i].x + rects[i].width > vb.x
					&& rects[i].y < vb.y + vb.height
					&& rects[i].y + rects[i].height > vb.y) {
				return true;
			}
		}
	}
	return false;
}

/* --- window push: floating windows overlapping the bar slide
 * down/up in sync with the bar's reveal/hide (visual offset only;
 * internal geometry untouched, cancelled if layout moves a view) --- */

static void
topbar_push_begin(struct topbar *topbar)
{
	int bar_bottom = topbar->y + TOPBAR_HEIGHT;
	struct view *view;
	wl_list_for_each(view, &server.views, link) {
		view->topbar_push_target = 0;
		if (!view->mapped || view->minimized || view->fullscreen
				|| (view->maximized != VIEW_AXIS_NONE
					&& view->maximized != VIEW_AXIS_BOTH)
				|| view->tiled != LAB_EDGE_NONE
				|| view->output != topbar->output) {
			continue;
		}
		int ssd_top = view->current.y - rc.theme->border_width;
		if (view_titlebar_visible(view)) {
			ssd_top -= rc.theme->titlebar_height;
		}
		int push = bar_bottom - ssd_top;
		if (push > 0) {
			view->topbar_push_target = MIN(push, bar_bottom);
			view->topbar_base_x = view->current.x;
			view->topbar_base_y = view->current.y;
		}
	}
}

static void
topbar_push_apply(struct topbar *topbar, int slide_offset)
{
	struct view *view;
	wl_list_for_each(view, &server.views, link) {
		if (!view->topbar_push_target) {
			continue;
		}
		/* Layout/user moved the window underneath us: cancel */
		if (view->scene_tree->node.x
					!= view->current.x + view->ge_applied_x
				|| view->scene_tree->node.y
					!= view->current.y + view->topbar_push_applied
						+ view->map_anim_applied) {
			view->topbar_push_target = 0;
			view->topbar_push_applied = 0;
			continue;
		}
		int applied = view->topbar_push_target
			* (TOPBAR_SLIDE_FULL - slide_offset) / TOPBAR_SLIDE_FULL;
		if (applied != view->topbar_push_applied) {
			wlr_scene_node_set_position(&view->scene_tree->node,
				view->current.x + view->ge_applied_x,
				view->current.y + applied + view->map_anim_applied);
			view->topbar_push_applied = applied;
		}
		if (slide_offset >= TOPBAR_SLIDE_FULL) {
			view->topbar_push_target = 0;
		}
	}
}

static void
topbar_start_animation(struct topbar *topbar)
{
	wlr_scene_node_set_position(&topbar->tree->node, topbar->x,
		topbar->y - TOPBAR_SLIDE_FULL);
	topbar->hiding = false;
	topbar->sliding = true;
	topbar_push_begin(topbar);
	topbar->anim_start_ms = lab_anim_now_ms();
	topbar_ensure_anim_timer(topbar);
}

static int
topbar_anim_tick(void *data)
{
	struct topbar *topbar = data;
	int64_t elapsed = lab_anim_now_ms() - topbar->anim_start_ms;
	int dur = lab_anim_duration((double)topbar->width
		* TOPBAR_HEIGHT / 307200.0);
	bool active = false;
	int offset = 0;
	if (topbar->hiding) {
		double p = MIN((double)elapsed / MAX(dur, 1), 1.0);
		offset = (int)(lab_ease_in(p) * TOPBAR_SLIDE_FULL);
		if (p >= 1.0) {
			wlr_scene_node_set_enabled(&topbar->tree->node, false);
			topbar->hiding = false;
		} else {
			active = true;
		}
	} else if (topbar->sliding && dur > 0
			&& elapsed < dur) {
		double p = (double)elapsed / (double)dur;
		offset = (int)((1.0 - lab_ease(p)) * TOPBAR_SLIDE_FULL);
		active = true;
	}
	if (topbar->sliding && dur > 0
			&& elapsed >= dur) {
		topbar->sliding = false;
	}
	if (topbar->resizing) {
		/* Spring physics (M3-style): mass proportional to pill
		 * surface area, underdamped (zeta 0.7) for slight
		 * overshoot; velocity carries across retargets. */
		const double dt = 1.0 / 60.0;
		const double zeta = lab_anim_zeta(
			MAX(topbar->right_w_pos, 1.0) * TOPBAR_HEIGHT / 307200.0);
		double mass = MAX(topbar->right_w_pos, 1.0) * TOPBAR_HEIGHT
			/ 3600.0; /* normalized: ~1.0 for a 100px pill */
		double k_total = lab_anim_spring_k(mass,
			lab_anim_duration(MAX(topbar->right_w_pos, 1.0)
				* TOPBAR_HEIGHT / 307200.0));
		double damping = 2.0 * zeta * sqrt(k_total);
		for (int sub = 0; sub < 4; sub++) {
			double acc = (-k_total
					* (topbar->right_w_pos - topbar->right_w_target)
				- damping * topbar->right_w_vel) / mass;
			topbar->right_w_vel += acc * (dt / 4);
			topbar->right_w_pos += topbar->right_w_vel * (dt / 4);
		}
		topbar->right_w_cur = (int)lround(topbar->right_w_pos);
		topbar_apply_layout(topbar);
		if (fabs(topbar->right_w_pos - topbar->right_w_target) < 0.5
				&& fabs(topbar->right_w_vel) < 8.0) {
			topbar->right_w_pos = topbar->right_w_target;
			topbar->right_w_vel = 0;
			topbar->right_w_cur = topbar->right_w_target;
			topbar->resizing = false;
			topbar_refresh_right_pill(topbar);
			topbar_apply_layout(topbar);
		} else {
			active = true;
		}
	}
	{
		/* per-pill occlusion slides */
		struct { double *v, *from, *tgt; int64_t *start; double area; }
		pills[2] = {
			{ &topbar->clock_slide, &topbar->clock_from,
				&topbar->clock_target, &topbar->clock_slide_start,
				(double)topbar->center_w * TOPBAR_HEIGHT / 307200.0 },
			{ &topbar->status_slide, &topbar->status_from,
				&topbar->status_target, &topbar->status_slide_start,
				(double)MAX(topbar->right_w_target, 1)
					* TOPBAR_HEIGHT / 307200.0 },
		};
		for (int i = 0; i < 2; i++) {
			if (!*pills[i].start) {
				continue;
			}
			int pdur = lab_anim_duration(pills[i].area);
			double p = MIN((double)(lab_anim_now_ms()
				- *pills[i].start) / MAX(pdur, 1), 1.0);
			*pills[i].v = *pills[i].from
				+ (*pills[i].tgt - *pills[i].from) * lab_ease(p);
			if (p >= 1.0) {
				*pills[i].v = *pills[i].tgt;
				*pills[i].start = 0;
			} else {
				active = true;
			}
		}
		if (topbar->clock_slide_start || topbar->status_slide_start
				|| topbar->clock_slide > 0 || topbar->status_slide > 0) {
			topbar_apply_layout(topbar);
		}
	}
	topbar_push_apply(topbar, offset);
	wlr_scene_node_set_position(&topbar->tree->node, topbar->x,
		topbar->y - offset);
	if (!active) {
		wl_event_source_remove(topbar->anim_timer);
		topbar->anim_timer = NULL;
		return 0;
	}
	wl_event_source_timer_update(topbar->anim_timer, 16);
	return 0;
}

static void
topbar_ensure_anim_timer(struct topbar *topbar)
{
	if (!topbar->anim_timer) {
		topbar->anim_timer = wl_event_loop_add_timer(
			server.wl_event_loop, topbar_anim_tick, topbar);
	}
	wl_event_source_timer_update(topbar->anim_timer, 16);
}

static int
topbar_hide_cb(void *data)
{
	struct topbar *topbar = data;
	topbar->hide_timer = NULL; /* one-shot source auto-removed */
	topbar_autohide_one(topbar);
	return 0;
}

/* Mirror of dock autohide, inverted for the top edge */
static bool
topbar_rect_occluded(struct topbar *topbar, struct wlr_box *rect)
{
	struct view *view;
	wl_list_for_each(view, &server.views, link) {
		if (!view->mapped || view->minimized) {
			continue;
		}
		struct wlr_box vb = { .x = view->current.x - 8,
			.y = view->current.y - 8,
			.width = view->current.width + 16,
			.height = view->current.height + 16 };
		if (rect->x < vb.x + vb.width
				&& rect->x + rect->width > vb.x
				&& rect->y < vb.y + vb.height
				&& rect->y + rect->height > vb.y) {
			return true;
		}
	}
	return false;
}

static bool
topbar_point_in_rect_pad(int x, int y, struct wlr_box *rect, int pad)
{
	return x >= rect->x - pad && x < rect->x + rect->width + pad
		&& y >= rect->y - pad && y < rect->y + rect->height + pad;
}

/*
 * Per-pill occlusion slides: a pill overlapped by a window slides
 * away regardless of a parked pointer. The deliberate 1px top-edge
 * touch latches a reveal that lasts until the pointer leaves that
 * pill's expanded rect.
 */
static void
topbar_update_pill_slides(struct topbar *topbar)
{
	struct wlr_box box;
	wlr_output_layout_get_box(server.output_layout,
		topbar->output->wlr_output, &box);
	int x = topbar->cursor_x, y = topbar->cursor_y;
	bool in_output = x >= box.x && x < box.x + box.width
		&& y >= box.y && y < box.y + box.height;
	bool edge_touch = in_output && y < box.y + 1;

	struct wlr_box clock_rect = { .x = topbar->box_x + topbar->clock_rel_x,
		.y = topbar->y, .width = topbar->center_w,
		.height = TOPBAR_HEIGHT };
	struct wlr_box status_rect = { .x = topbar->box_x + topbar->right_rel_x,
		.y = topbar->y, .width = MAX(topbar->right_w_target, 1),
		.height = TOPBAR_HEIGHT };

	if (edge_touch) {
		topbar->clock_latch = true;
		topbar->status_latch = true;
	}
	if (!topbar_point_in_rect_pad(x, y, &clock_rect, TOPBAR_ZONE_MARGIN)) {
		topbar->clock_latch = false;
	}
	if (!topbar_point_in_rect_pad(x, y, &status_rect, TOPBAR_ZONE_MARGIN)) {
		topbar->status_latch = false;
	}

	bool clock_occ = topbar_rect_occluded(topbar, &clock_rect)
		&& !edge_touch && !topbar->clock_latch;
	bool status_occ = topbar_rect_occluded(topbar, &status_rect)
		&& !edge_touch && !topbar->status_latch;

	double clock_tgt = clock_occ ? TOPBAR_SLIDE_FULL : 0;
	double status_tgt = status_occ ? TOPBAR_SLIDE_FULL : 0;
	if (clock_tgt != topbar->clock_target) {
		topbar->clock_target = clock_tgt;
		topbar->clock_from = topbar->clock_slide;
		topbar->clock_slide_start = lab_anim_now_ms();
		topbar_ensure_anim_timer(topbar);
	}
	if (status_tgt != topbar->status_target) {
		topbar->status_target = status_tgt;
		topbar->status_from = topbar->status_slide;
		topbar->status_slide_start = lab_anim_now_ms();
		topbar_ensure_anim_timer(topbar);
	}
}

static void
topbar_autohide_one(struct topbar *topbar)
{
	if (!topbar) {
		return;
	}
	bool occluded = topbar_is_occluded(topbar);
	topbar->occluded_now = occluded;
	topbar_update_pill_slides(topbar);
	topbar_update_pill_visibility(topbar);
	int x = topbar->cursor_x, y = topbar->cursor_y;
	struct wlr_box box;
	wlr_output_layout_get_box(server.output_layout,
		topbar->output->wlr_output, &box);
	bool in_output = x >= box.x && x < box.x + box.width
		&& y >= box.y && y < box.y + box.height;
	/* While hidden, only the top 1px row reveals, so hovering a
	 * maximized window's titlebar buttons never summons the bar;
	 * the expanded zone applies only once visible (hysteresis). */
	bool hidden = !topbar->tree->node.enabled && !topbar->hiding;
	bool in_zone = false;
	if (in_output && !hidden) {
		struct wlr_box rects[2];
		int n = topbar_pill_rects(topbar, rects);
		for (int i = 0; i < n && !in_zone; i++) {
			in_zone = x >= rects[i].x - TOPBAR_ZONE_MARGIN
				&& x < rects[i].x + rects[i].width + TOPBAR_ZONE_MARGIN
				&& y >= rects[i].y - TOPBAR_ZONE_MARGIN
				&& y < rects[i].y + rects[i].height + TOPBAR_ZONE_MARGIN;
		}
	}
	bool top_touch = in_output
		&& y < box.y + (hidden ? 1 : TOPBAR_ZONE_MARGIN);
	bool hovering = in_zone || top_touch;

	if (hovering) {
		if (topbar->hide_timer) {
			wl_event_source_remove(topbar->hide_timer);
			topbar->hide_timer = NULL;
		}
		if (topbar->hiding) {
			topbar->hiding = false;
			topbar->sliding = false;
			wlr_scene_node_set_position(&topbar->tree->node,
				topbar->x, topbar->y);
			topbar_push_apply(topbar, 0);
		} else if (!topbar->tree->node.enabled) {
			wlr_scene_node_set_enabled(&topbar->tree->node, true);
			topbar_start_animation(topbar);
		}
	} else if (!occluded) {
		if (topbar->hide_timer) {
			wl_event_source_remove(topbar->hide_timer);
			topbar->hide_timer = NULL;
		}
		if (topbar->hiding) {
			topbar->hiding = false;
			topbar->sliding = false;
			wlr_scene_node_set_position(&topbar->tree->node,
				topbar->x, topbar->y);
			topbar_push_apply(topbar, 0);
		} else if (!topbar->tree->node.enabled) {
			wlr_scene_node_set_enabled(&topbar->tree->node, true);
			topbar_start_animation(topbar);
		}
	} else if (topbar->tree->node.enabled && !topbar->hiding) {
		if (topbar->prev_hovering) {
			/* Mouse just left the zone: 200ms debounce */
			if (!topbar->hide_timer) {
				topbar->hide_timer = wl_event_loop_add_timer(
					server.wl_event_loop, topbar_hide_cb, topbar);
				wl_event_source_timer_update(topbar->hide_timer,
				MAX(lab_anim_duration((double)topbar->width
					* TOPBAR_HEIGHT / 307200.0), 1));
			}
		} else if (!topbar->hide_timer) {
			/* Window moved over the topbar while mouse away: hide now */
			topbar->hiding = true;
			topbar->sliding = false;
			topbar->anim_start_ms = lab_anim_now_ms();
			topbar_ensure_anim_timer(topbar);
		}
	}
	topbar->prev_hovering = hovering;
}

void
topbar_autohide_update(void)
{
	struct output *output;
	wl_list_for_each(output, &server.outputs, link) {
		topbar_autohide_one(output->topbar);
	}
}

void
topbar_cursor_update(int x, int y)
{
	struct output *output;
	wl_list_for_each(output, &server.outputs, link) {
		if (output->topbar) {
			output->topbar->cursor_x = x;
			output->topbar->cursor_y = y;
		}
	}
	topbar_autohide_update();
}
