// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE 1
#include "dock.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <wlr/types/wlr_output_layout.h>
#include "scene.h"
#include <wlr/util/log.h>
#include "common/anim.h"
#include "common/font.h"
#include "common/graphic-helpers.h"
#include "common/lab-scene-rect.h"
#include "common/list.h"
#include "common/mem.h"
#include "common/scene-helpers.h"
#include "common/spawn.h"
#include "common/string-helpers.h"
#include "config.h"
#include "config/rcxml.h"
#include "img/img.h"
#include "labwc.h"
#include "node.h"
#include "output.h"
#include "scaled-buffer/scaled-font-buffer.h"
#include "scaled-buffer/scaled-img-buffer.h"
#include "scaled-buffer/scaled-rounded-rect-buffer.h"
#include "theme.h"
#include "topbar.h"
#include "view.h"
#if HAVE_SCENEFX
#include <scenefx/types/wlr_scene.h>
#endif

#define DOCK_ICON_SIZE 32
/* Geometry unit = icon/4 (4:1 ratio): spacing and padding are one
 * unit, dock height = icon + 2 units (e.g. 48px icon -> 12 gap/pad,
 * 72px dock). Change DOCK_ICON_SIZE and everything follows. */
#define DOCK_UNIT (DOCK_ICON_SIZE / 4)
#define DOCK_HEIGHT (DOCK_ICON_SIZE + 2 * DOCK_UNIT)
#define DOCK_PAD DOCK_UNIT
#define DOCK_SPACING DOCK_UNIT
#define DOCK_MARGIN_BOTTOM 16
#define DOCK_INDICATOR_SIZE 6
#define DOCK_ICON_Y DOCK_UNIT
#define DOCK_DOT_Y (DOCK_ICON_Y + DOCK_ICON_SIZE \
	+ (DOCK_UNIT - DOCK_INDICATOR_SIZE) / 2)
#define DOCK_LIFT (-6.0)

static struct dock_item *hovered_item;

static char *
find_icon(const char *name)
{
	if (!name || !*name) {
		return NULL;
	}
	if (name[0] == '/') {
		return access(name, R_OK) == 0 ? xstrdup(name) : NULL;
	}
	const char *xdg = getenv("XDG_DATA_HOME");
	const char *home = getenv("HOME");
	char *candidates[40];
	int n = 0;
	const char *sizes[] = { "48x48", "32x32", "128x128", "256x256",
		"64x64", "96x96", "512x512", "24x24", "22x22", "16x16" };
	const char *bases[3];
	const char *subs[3];
	int n_bases = 0;
	if (xdg && *xdg) {
		bases[n_bases] = xdg;
		subs[n_bases++] = "icons/hicolor";
	}
	if (home && *home) {
		bases[n_bases] = home;
		subs[n_bases++] = ".icons/hicolor";
	}
	bases[n_bases] = "/usr/share";
	subs[n_bases++] = "icons/hicolor";
	for (int b = 0; b < n_bases; b++) {
		for (size_t si = 0; si < sizeof(sizes) / sizeof(sizes[0]) && n < 40; si++) {
			candidates[n++] = strdup_printf("%s/%s/%s/apps/%s.png",
				bases[b], subs[b], sizes[si], name);
		}
	}
	if (n < 40) candidates[n++] = strdup_printf("/usr/share/pixmaps/%s.png", name);
	if (n < 40) candidates[n++] = strdup_printf("/usr/share/pixmaps/%s.xpm", name);
	if (xdg && *xdg && n < 40) {
		candidates[n++] = strdup_printf("%s/icons/hicolor/scalable/apps/%s.svg", xdg, name);
	}
	if (home && *home && n < 40) {
		candidates[n++] = strdup_printf("%s/.icons/hicolor/scalable/apps/%s.svg", home, name);
	}
	if (n < 40) candidates[n++] = strdup_printf("/usr/share/icons/hicolor/scalable/apps/%s.svg", name);
	if (n < 40) candidates[n++] = strdup_printf("/usr/share/pixmaps/%s.svg", name);

	char *found = NULL;
	for (int i = 0; i < n; i++) {
		if (!found && access(candidates[i], R_OK) == 0) {
			found = candidates[i];
			candidates[i] = NULL;
		}
		zfree(candidates[i]);
	}
	return found;
}

static struct lab_img *
load_icon_file(const char *path)
{
	struct lab_img *img = NULL;
	const char *dot = strrchr(path, '.');
	if (dot && !strcasecmp(dot, ".svg")) {
		img = lab_img_load(LAB_IMG_SVG, path, NULL);
	} else if (dot && !strcasecmp(dot, ".xpm")) {
		img = lab_img_load(LAB_IMG_XPM, path, NULL);
	} else {
		img = lab_img_load(LAB_IMG_PNG, path, NULL);
	}
	if (!img) img = lab_img_load(LAB_IMG_PNG, path, NULL);
	if (!img) img = lab_img_load(LAB_IMG_XPM, path, NULL);
#if HAVE_RSVG
	if (!img) img = lab_img_load(LAB_IMG_SVG, path, NULL);
#endif
	return img;
}

static void
dock_target_pos(struct dock *dock, int *x, int *y)
{
	struct wlr_box box;
	wlr_output_layout_get_box(server.output_layout,
		dock->output->wlr_output, &box);
	if (dock->follow_x >= 0) {
		*x = MIN(MAX(dock->follow_x - dock->width / 2,
			box.x + DOCK_MARGIN_BOTTOM),
			box.x + box.width - dock->width - DOCK_MARGIN_BOTTOM);
	} else {
		*x = box.x + (box.width - dock->width) / 2;
	}
	if (dock->follow_y >= 0) {
		*y = MIN(MAX(dock->follow_y - dock->height / 2,
			box.y + DOCK_MARGIN_BOTTOM),
			box.y + box.height - dock->height - DOCK_MARGIN_BOTTOM);
	} else {
		*y = box.y + box.height - dock->height - DOCK_MARGIN_BOTTOM;
	}
}

static int dock_anim_tick(void *data);

static void
dock_ensure_anim_timer(struct dock *dock)
{
	if (!dock || dock->anim_timer) {
		return;
	}
	dock->anim_timer = wl_event_loop_add_timer(server.wl_event_loop,
		dock_anim_tick, dock);
	wl_event_source_timer_update(dock->anim_timer, 16);
}

void
dock_follow_mouse(int x, int y)
{
	struct output *output;
	wl_list_for_each(output, &server.outputs, link) {
		struct dock *dock = output->dock;
		if (!dock) {
			continue;
		}
		dock->cursor_x = x;
		dock->cursor_y = y;
		dock_ensure_anim_timer(dock);
		struct wlr_box box;
		wlr_output_layout_get_box(server.output_layout,
			output->wlr_output, &box);
		if (x < box.x || x >= box.x + box.width
				|| y < box.y || y >= box.y + box.height) {
			continue;
		}
		dock->follow_x = x;
		dock->follow_y = y;
		int tx, ty;
		dock_target_pos(dock, &tx, &ty);
		wlr_scene_node_set_position(&dock->tree->node, tx, ty);
		return;
	}
}

void
dock_set_hovered(void *data)
{
	struct dock_item *item = data;
	if (item == hovered_item) {
		return;
	}
	struct dock_item *prev = hovered_item;
	hovered_item = item;
	if (prev) {
		dock_ensure_anim_timer(prev->dock);
	}
	if (item) {
		dock_ensure_anim_timer(item->dock);
	}
}

static int
dock_anim_tick(void *data)
{
	struct dock *dock = data;
	int64_t now = lab_anim_now_ms();
	int64_t elapsed = now - dock->anim_start_ms;
	int x, y;
	dock_target_pos(dock, &x, &y);

	bool active = false;
	int slide_offset = 0;
	if (dock->hiding) {
		/* Slide down out of the screen, then disable */
		const int64_t hd = MAX(lab_anim_duration(
			(double)dock->width * dock->height / 307200.0), 1);
		double p = MIN((double)elapsed / (double)hd, 1.0);
		/* Hide: ease-in (slow start, fast exit); reveal: ease-out */
		slide_offset = (int)(lab_ease_in(p)
			* (dock->height + DOCK_MARGIN_BOTTOM + 8));
		if (p >= 1.0) {
			wlr_scene_node_set_enabled(&dock->tree->node, false);
			dock->hiding = false;
		} else {
			active = true;
		}
	} else if (dock->sliding) {
		/* Entrance spring: underdamped (zeta 0.45, visible
		 * overshoot), mass from dock surface area. */
		const double dt = 1.0 / 60.0;
		double area_norm = (double)dock->width * dock->height / 307200.0;
		double mass = area_norm;
		if (mass < 0.15) {
			mass = 0.15;
		}
		double k_total = lab_anim_spring_k(mass,
			lab_anim_duration(area_norm));
		double damping = 2.0 * lab_anim_zeta(area_norm) * sqrt(k_total);
		for (int sub = 0; sub < 4; sub++) {
			double acc = (-k_total * dock->slide_pos
				- damping * dock->slide_vel) / mass;
			dock->slide_vel += acc * (dt / 4);
			dock->slide_pos += dock->slide_vel * (dt / 4);
		}
		slide_offset = (int)lround(dock->slide_pos);
		if (fabs(dock->slide_pos) < 0.5 && fabs(dock->slide_vel) < 10.0) {
			dock->sliding = false;
			slide_offset = 0;
		} else {
			active = true;
		}
	}
	wlr_scene_node_set_position(&dock->tree->node, x, y + slide_offset);

	/* Hover springs (underdamped, slight overshoot) */
	const double dt = 1.0 / 60.0;
	for (int i = 0; i < dock->nr_items; i++) {
		struct dock_item *item = &dock->items[i];
		double target = (item == hovered_item) ? DOCK_LIFT : 0.0;

		if (fabs(item->lift - target) > 0.01 || fabs(item->lift_vel) > 0.01) {
			double k_total = lab_anim_spring_k(1.0,
				lab_anim_duration((double)(DOCK_ICON_SIZE + DOCK_SPACING)
					* DOCK_HEIGHT / 307200.0));
			double damping = 2.0 * lab_anim_zeta(
				(double)(DOCK_ICON_SIZE + DOCK_SPACING)
					* DOCK_HEIGHT / 307200.0) * sqrt(k_total);
			for (int sub = 0; sub < 4; sub++) {
				double acc = -k_total * (item->lift - target)
					- damping * item->lift_vel;
				item->lift_vel += acc * (dt / 4);
				item->lift += item->lift_vel * (dt / 4);
			}
			active = true;
		} else {
			item->lift = target;
			item->lift_vel = 0;
		}
		int item_x = DOCK_PAD + i * (DOCK_ICON_SIZE + DOCK_SPACING);
		wlr_scene_node_set_position(&item->tree->node, item_x,
			DOCK_ICON_Y + (int)lrint(item->lift));
	}

	if (!active) {
		wl_event_source_remove(dock->anim_timer);
		dock->anim_timer = NULL;
		return 0;
	}
	wl_event_source_timer_update(dock->anim_timer, 16);
	return 0;
}

static void
dock_start_animation(struct dock *dock)
{
	int x, y;
	dock_target_pos(dock, &x, &y);
	wlr_scene_node_set_position(&dock->tree->node, x,
		y + dock->height + DOCK_MARGIN_BOTTOM + 8);
	dock->hiding = false;
	dock->sliding = true;
	dock->slide_pos = dock->height + DOCK_MARGIN_BOTTOM + 8;
	dock->slide_vel = 0;
	dock->anim_start_ms = lab_anim_now_ms();
	dock_ensure_anim_timer(dock);
}

static bool
app_matches_view(struct dock_app *app, struct view *view)
{
	return app->id && view->app_id && !strcmp(app->id, view->app_id);
}

static void
dock_refresh(struct dock *dock)
{
	for (int i = 0; i < dock->nr_items; i++) {
		struct dock_item *item = &dock->items[i];
		bool running = false;
		struct view *view;
		wl_list_for_each(view, &server.views, link) {
			if (app_matches_view(item->app, view)) {
				running = true;
				break;
			}
		}
		wlr_scene_node_set_enabled(&item->indicator->node, running);
	}
}

void
dock_update_all(void)
{
	struct output *output;
	wl_list_for_each(output, &server.outputs, link) {
		if (output->dock) {
			dock_refresh(output->dock);
		}
	}
	dock_autohide_update();
}

void
dock_activate(void *data)
{
	struct dock_item *item = data;
	assert(item && item->app);
	struct view *match = NULL;
	struct view *view;
	wl_list_for_each(view, &server.views, link) {
		if (!app_matches_view(item->app, view)) {
			continue;
		}
		if (!view->minimized
				&& view->workspace == server.workspaces.current) {
			match = view;
			break;
		}
		if (!match) {
			match = view;
		}
	}
	if (!match) {
		if (item->app->command) {
			spawn_async_no_shell(item->app->command);
		}
		return;
	}
	if (match == server.active_view && !match->minimized) {
		view_minimize(match, true);
	} else {
		view_minimize(match, false);
		desktop_focus_view(match, true);
	}
}


static bool
dock_is_occluded(struct dock *dock)
{
	int x, y;
	dock_target_pos(dock, &x, &y);
	struct view *view;
	wl_list_for_each(view, &server.views, link) {
		if (!view->mapped || view->minimized) {
			continue;
		}
		struct wlr_box vb = { .x = view->current.x - 8,
			.y = view->current.y - 8,
			.width = view->current.width + 16,
			.height = view->current.height + 16 };
		if (x < vb.x + vb.width && x + dock->width > vb.x
				&& y < vb.y + vb.height && y + dock->height > vb.y) {
			return true;
		}
	}
	return false;
}

static void dock_autohide_one(struct dock *dock);

static int
dock_hide_cb(void *data)
{
	struct dock *dock = data;
	dock->hide_timer = NULL; /* one-shot source auto-removed */
	dock_autohide_one(dock);
	return 0;
}


struct dock_item *
dock_item_at(int x, int y)
{
	struct output *output;
	wl_list_for_each(output, &server.outputs, link) {
		struct dock *dock = output->dock;
		if (!dock) {
			continue;
		}
		int dx, dy;
		dock_target_pos(dock, &dx, &dy);
		for (int i = 0; i < dock->nr_items; i++) {
			/* Original (resting) slot box, ignoring hover lift:
			 * lifting must not move the hover area or it bounces */
			int ix = dx + DOCK_PAD + i * (DOCK_ICON_SIZE + DOCK_SPACING);
			int iy = dy + DOCK_ICON_Y;
			if (x >= ix && x < ix + DOCK_ICON_SIZE
					&& y >= iy && y < iy + DOCK_ICON_SIZE) {
				return &dock->items[i];
			}
		}
	}
	return NULL;
}


static void
dock_autohide_one(struct dock *dock)
{
	if (!dock) {
		return;
	}
	bool occluded = dock_is_occluded(dock);
	int x = dock->cursor_x, y = dock->cursor_y;
	struct wlr_box box;
	wlr_output_layout_get_box(server.output_layout,
		dock->output->wlr_output, &box);
	bool in_output = x >= box.x && x < box.x + box.width
		&& y >= box.y && y < box.y + box.height;
	int dx = 0, dy = 0;
	dock_target_pos(dock, &dx, &dy);
	/* While hidden, only the bottom 1px row reveals, so hovering
	 * windows near the bottom never summons the dock; the
	 * expanded zone applies only once visible (hysteresis). */
	bool hidden = !dock->tree->node.enabled && !dock->hiding;
	bool in_zone = false;
	if (in_output && !hidden) {
		in_zone = x >= dx - DOCK_MARGIN_BOTTOM
			&& x < dx + dock->width + DOCK_MARGIN_BOTTOM
			&& y >= dy - DOCK_MARGIN_BOTTOM
			&& y < dy + dock->height + DOCK_MARGIN_BOTTOM;
	}
	bool bottom_touch = in_output
		&& y >= box.y + box.height - (hidden ? 1 : DOCK_MARGIN_BOTTOM);
	bool hovering = in_zone || bottom_touch;

	if (hovering) {
		if (dock->hide_timer) {
			wl_event_source_remove(dock->hide_timer);
			dock->hide_timer = NULL;
		}
		if (dock->hiding) {
			/* Mouse returned mid-hide: snap back, no restart jump */
			dock->hiding = false;
			dock->sliding = false;
			wlr_scene_node_set_position(&dock->tree->node, dx, dy);
		} else if (!dock->tree->node.enabled) {
			wlr_scene_node_set_enabled(&dock->tree->node, true);
			dock_start_animation(dock);
		}
	} else if (!occluded) {
		if (dock->hide_timer) {
			wl_event_source_remove(dock->hide_timer);
			dock->hide_timer = NULL;
		}
		if (dock->hiding) {
			dock->hiding = false;
			dock->sliding = false;
			wlr_scene_node_set_position(&dock->tree->node, dx, dy);
		} else if (!dock->tree->node.enabled) {
			wlr_scene_node_set_enabled(&dock->tree->node, true);
			dock_start_animation(dock);
		}
	} else if (dock->tree->node.enabled && !dock->hiding) {
		if (dock->prev_hovering) {
			/* Mouse just left the zone: 200ms debounce */
			if (!dock->hide_timer) {
				dock->hide_timer = wl_event_loop_add_timer(
					server.wl_event_loop, dock_hide_cb, dock);
				wl_event_source_timer_update(dock->hide_timer, 200);
			}
		} else if (!dock->hide_timer) {
			/* Window moved over the dock while mouse away: hide now */
			dock->hiding = true;
			dock->sliding = false;
			dock->anim_start_ms = lab_anim_now_ms();
			dock_ensure_anim_timer(dock);
		}
	}
	dock->prev_hovering = hovering;
}

void
dock_autohide_update(void)
{
	struct output *output;
	wl_list_for_each(output, &server.outputs, link) {
		dock_autohide_one(output->dock);
	}
	topbar_autohide_update();
}

void
dock_cursor_update(int x, int y)
{
	dock_set_hovered(dock_item_at(x, y));
	struct output *output;
	wl_list_for_each(output, &server.outputs, link) {
		if (output->dock) {
			output->dock->cursor_x = x;
			output->dock->cursor_y = y;
		}
	}
	dock_autohide_update();
	topbar_cursor_update(x, y);
}

void
dock_create(struct output *output)
{
	assert(output);
	if (!rc.theme) {
		/* Outputs can be created before theme_init(); retry in reconfigure */
		output->dock = NULL;
		return;
	}
	if (!rc.dock_enabled || wl_list_empty(&rc.dock_apps)) {
		output->dock = NULL;
		return;
	}
	struct theme *theme = rc.theme;
	struct dock *dock = znew(*dock);
	dock->output = output;
	dock->follow_x = -1;
	dock->cursor_x = -1;
	dock->cursor_y = -1;
	dock->follow_y = -1;
	dock->nr_items = wl_list_length(&rc.dock_apps);
	dock->items = znew_n(struct dock_item, dock->nr_items);

	int width = 2 * DOCK_PAD + dock->nr_items * DOCK_ICON_SIZE
		+ (dock->nr_items - 1) * DOCK_SPACING;
	int height = DOCK_HEIGHT;
	dock->width = width;
	dock->height = height;

	dock->tree = lab_wlr_scene_tree_create(output->layer_tree[3]);
	int x, y;
	dock_target_pos(dock, &x, &y);
	wlr_scene_node_set_position(&dock->tree->node, x, y);

	/* Rounded background (theme dock colors, squircle) */
	struct wlr_scene_buffer *bg_node = surface_bg_create(dock->tree,
		0, 0, width, height,
		rc.corner_radius, /* dock uses the reference radius directly */
		theme->dock_bg_color, theme->dock_border_color,
		theme->dock_border_width);
	dock->bg_node = bg_node;
	if (bg_node) {
		wlr_scene_node_lower_to_bottom(&bg_node->node);
	}

	int i = 0;
	struct dock_app *app;
	wl_list_for_each(app, &rc.dock_apps, link) {
		struct dock_item *item = &dock->items[i++];
		item->app = app;
		item->dock = dock;
		item->scale = 1.0;
		item->tree = lab_wlr_scene_tree_create(dock->tree);
		wlr_scene_node_set_position(&item->tree->node,
			DOCK_PAD + (i - 1) * (DOCK_ICON_SIZE + DOCK_SPACING),
			DOCK_ICON_Y);
		node_descriptor_create(&item->tree->node, LAB_NODE_DOCK_ITEM,
			/*view*/ NULL, item);

		char *icon_path = find_icon(app->icon ? app->icon : app->id);
		struct lab_img *img = NULL;
		if (icon_path) {
			img = load_icon_file(icon_path);
			zfree(icon_path);
		}
		if (img) {
			struct scaled_img_buffer *icon_buffer =
				scaled_img_buffer_create(item->tree, img,
					DOCK_ICON_SIZE, DOCK_ICON_SIZE);
			item->icon_node = icon_buffer->scene_buffer;
			lab_img_destroy(img);
		} else {
			struct scaled_font_buffer *text_buffer =
				scaled_font_buffer_create(item->tree);
			assert(text_buffer);
			scaled_font_buffer_update(text_buffer, app->id,
				DOCK_ICON_SIZE, &rc.font_osd,
				theme->osd_label_text_color,
				theme->osd_bg_color);
			int tw = font_width(&rc.font_osd, app->id);
			int th = text_buffer->height;
			wlr_scene_node_set_position(
				&text_buffer->scene_buffer->node,
				(DOCK_ICON_SIZE - tw) / 2,
				(DOCK_ICON_SIZE - th) / 2);
		}

		item->indicator = lab_wlr_scene_rect_create(item->tree,
			DOCK_INDICATOR_SIZE, DOCK_INDICATOR_SIZE,
			theme->osd_label_text_color);
		wlr_scene_node_set_position(&item->indicator->node,
			(DOCK_ICON_SIZE - DOCK_INDICATOR_SIZE) / 2,
			DOCK_DOT_Y);
		wlr_scene_node_set_enabled(&item->indicator->node, false);
	}

	output->dock = dock;
	dock_refresh(dock);
	dock_start_animation(dock);
}

void
dock_destroy(struct output *output)
{
	if (!output || !output->dock) {
		return;
	}
	struct dock *dock = output->dock;
	if (hovered_item && hovered_item->dock == dock) {
		hovered_item = NULL;
	}
	if (dock->anim_timer) {
		wl_event_source_remove(dock->anim_timer);
	}
	if (dock->hide_timer) {
		wl_event_source_remove(dock->hide_timer);
	}
	wlr_scene_node_destroy(&dock->tree->node);
	free(dock->items);
	free(dock);
	output->dock = NULL;
}

void
dock_reposition_all(void)
{
	struct output *output;
	wl_list_for_each(output, &server.outputs, link) {
		struct dock *dock = output->dock;
		if (!dock) {
			continue;
		}
		if (dock->anim_timer) {
			wl_event_source_remove(dock->anim_timer);
			dock->anim_timer = NULL;
		}
		int x, y;
		dock_target_pos(dock, &x, &y);
		wlr_scene_node_set_position(&dock->tree->node, x, y);
	}
}

void
dock_reconfigure(void)
{
	struct output *output;
	wl_list_for_each(output, &server.outputs, link) {
		dock_destroy(output);
		dock_create(output);
	}
}
