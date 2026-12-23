// SPDX-License-Identifier: GPL-2.0-only
#include "view.h"
#include <assert.h>
#include <strings.h>
#include <math.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_keyboard_group.h>
#include <wlr/types/wlr_output_layout.h>
#include "scene.h"
#include "common/anim.h"
#include "common/scene-helpers.h"
#include <wlr/types/wlr_security_context_v1.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <drm_fourcc.h>
#include "action.h"
#include "buffer.h"
#include "common/box.h"
#include "common/list.h"
#include "common/match.h"
#include "common/mem.h"
#include "common/string-helpers.h"
#include "config/rcxml.h"
#include "cycle.h"
#include "foreign-toplevel/foreign.h"
#include "input/keyboard.h"
#include "labwc.h"
#include "menu/menu.h"
#include "output.h"
#include "placement.h"
#include "regions.h"
#include "resize-indicator.h"
#include "session-lock.h"
#include "snap-constraints.h"
#include "snap.h"
#include "ssd.h"
#include "theme.h"
#include "window-rules.h"
#include "wlr/util/log.h"
#include "workspaces.h"

#if HAVE_XWAYLAND
#include <wlr/xwayland.h>
#include "xwayland.h"
#endif

struct view *
view_from_wlr_surface(struct wlr_surface *surface)
{
	assert(surface);
	/*
	 * TODO:
	 * - find a way to get rid of xdg/xwayland-specific stuff
	 * - look up root/toplevel surface if passed a subsurface?
	 */
	struct wlr_xdg_surface *xdg_surface =
		wlr_xdg_surface_try_from_wlr_surface(surface);
	if (xdg_surface) {
		return xdg_surface->data;
	}
#if HAVE_XWAYLAND
	// Doing this is harmless even in the case that xwayland could not be
	// successfully started.
	struct wlr_xwayland_surface *xsurface =
		wlr_xwayland_surface_try_from_wlr_surface(surface);
	if (xsurface) {
		return xsurface->data;
	}
#endif
	return NULL;
}

static const struct wlr_security_context_v1_state *
security_context_from_view(struct view *view)
{
	if (view && view->surface && view->surface->resource) {
		struct wl_client *client = wl_resource_get_client(view->surface->resource);
		return wlr_security_context_manager_v1_lookup_client(
			server.security_context_manager_v1, client);
	}
	return NULL;
}

struct view_query *
view_query_create(void)
{
	struct view_query *query = znew(*query);
	/* Must be synced with view_matches_rule() in window-rules.c */
	query->window_type = LAB_WINDOW_TYPE_INVALID;
	query->maximized = VIEW_AXIS_INVALID;
	query->decoration = LAB_SSD_MODE_INVALID;
	return query;
}

void
view_query_free(struct view_query *query)
{
	wl_list_remove(&query->link);
	zfree(query->identifier);
	zfree(query->title);
	zfree(query->sandbox_engine);
	zfree(query->sandbox_app_id);
	zfree(query->tiled_region);
	zfree(query->desktop);
	zfree(query->monitor);
	zfree(query);
}

static bool
query_tristate_match(enum lab_tristate desired, bool actual)
{
	switch (desired) {
	case LAB_STATE_ENABLED:
		return actual;
	case LAB_STATE_DISABLED:
		return !actual;
	default:
		return true;
	}
}

static bool
query_str_match(const char *condition, const char *value)
{
	if (!condition) {
		return true;
	}
	return value && match_glob(condition, value);
}

static bool
view_contains_window_type(struct view *view, enum lab_window_type window_type)
{
	assert(view);
	if (view->impl->contains_window_type) {
		return view->impl->contains_window_type(view, window_type);
	}
	return false;
}

bool
view_matches_query(struct view *view, struct view_query *query)
{
	if (!query_str_match(query->identifier, view->app_id)) {
		return false;
	}

	if (!query_str_match(query->title, view->title)) {
		return false;
	}

	if (query->window_type != LAB_WINDOW_TYPE_INVALID
			&& !view_contains_window_type(view, query->window_type)) {
		return false;
	}

	if (query->sandbox_engine || query->sandbox_app_id) {
		const struct wlr_security_context_v1_state *ctx =
			security_context_from_view(view);

		if (!ctx) {
			return false;
		}

		if (!query_str_match(query->sandbox_engine, ctx->sandbox_engine)) {
			return false;
		}

		if (!query_str_match(query->sandbox_app_id, ctx->app_id)) {
			return false;
		}
	}

	if (!query_tristate_match(query->shaded, view->shaded)) {
		return false;
	}

	if (query->maximized != VIEW_AXIS_INVALID && view->maximized != query->maximized) {
		return false;
	}

	if (!query_tristate_match(query->iconified, view->minimized)) {
		return false;
	}

	if (!query_tristate_match(query->focused, server.active_view == view)) {
		return false;
	}

	if (!query_tristate_match(query->omnipresent, view->visible_on_all_workspaces)) {
		return false;
	}

	if (!query_tristate_match(query->fullscreen, view->fullscreen)) {
		return false;
	}

	if (query->tiled == LAB_EDGE_ANY) {
		if (!view->tiled) {
			return false;
		}
	} else if (query->tiled != LAB_EDGE_NONE) {
		if (query->tiled != view->tiled) {
			return false;
		}
	}

	const char *tiled_region =
		view->tiled_region ? view->tiled_region->name : NULL;
	if (!query_str_match(query->tiled_region, tiled_region)) {
		return false;
	}

	if (query->desktop) {
		const char *view_workspace = view->workspace->name;
		struct workspace *current = server.workspaces.current;

		if (!strcasecmp(query->desktop, "other")) {
			/* "other" means the view is NOT on the current desktop */
			if (!strcasecmp(view_workspace, current->name)) {
				return false;
			}
		} else {
			// TODO: perhaps wrap "left" and "right" workspaces
			struct workspace *target =
				workspaces_find(current, query->desktop, /* wrap */ false);
			if (!target || strcasecmp(view_workspace, target->name)) {
				return false;
			}
		}
	}

	if (query->decoration != LAB_SSD_MODE_INVALID
			&& query->decoration != view->ssd_mode) {
		return false;
	}

	if (query->monitor) {
		struct output *current = output_nearest_to_cursor();
		if (!strcasecmp(query->monitor, "current")) {
			if (current != view->output) {
				return false;
			}
		} else if (!strcasecmp(query->monitor, "left")) {
			if (output_get_adjacent(current, LAB_EDGE_LEFT, false)
					!= view->output) {
				return false;
			}
		} else if (!strcasecmp(query->monitor, "right")) {
			if (output_get_adjacent(current, LAB_EDGE_RIGHT, false)
					!= view->output) {
				return false;
			}
		} else {
			if (output_from_name(query->monitor)
					!= view->output) {
				return false;
			}
		}
	}

	return true;
}

static struct view *
view_get_root(struct view *view)
{
	assert(view);
	if (view->impl->get_root) {
		return view->impl->get_root(view);
	}
	return view;
}

bool
view_matches_criteria(struct view *view, enum lab_view_criteria criteria)
{
	if (!view_is_focusable(view)) {
		return false;
	}
	if (criteria & LAB_VIEW_CRITERIA_CURRENT_WORKSPACE) {
		if (view->workspace != server.workspaces.current) {
			return false;
		}
	}
	if (criteria & LAB_VIEW_CRITERIA_FULLSCREEN) {
		if (!view->fullscreen) {
			return false;
		}
	}
	if (criteria & LAB_VIEW_CRITERIA_ALWAYS_ON_TOP) {
		if (view->layer != VIEW_LAYER_ALWAYS_ON_TOP) {
			return false;
		}
	}
	if (criteria & LAB_VIEW_CRITERIA_NO_DIALOG) {
		if (view_is_modal_dialog(view)) {
			return false;
		}
	}
	if (criteria & LAB_VIEW_CRITERIA_NO_ALWAYS_ON_TOP) {
		if (view->layer == VIEW_LAYER_ALWAYS_ON_TOP) {
			return false;
		}
	}
	if (criteria & LAB_VIEW_CRITERIA_NO_SKIP_WINDOW_SWITCHER) {
		if (window_rules_get_property(view, "skipWindowSwitcher") == LAB_PROP_TRUE) {
			return false;
		}
	}
	if (criteria & LAB_VIEW_CRITERIA_NO_OMNIPRESENT) {
		if (view->visible_on_all_workspaces) {
			return false;
		}
	}
	return true;
}

struct view *
view_next(struct wl_list *head, struct view *view, enum lab_view_criteria criteria)
{
	assert(head);

	struct wl_list *elm = view ? &view->link : head;

	for (elm = elm->next; elm != head; elm = elm->next) {
		view = wl_container_of(elm, view, link);
		if (view_matches_criteria(view, criteria)) {
			return view;
		}
	}
	return NULL;
}

struct view *
view_prev(struct wl_list *head, struct view *view, enum lab_view_criteria criteria)
{
	assert(head);

	struct wl_list *elm = view ? &view->link : head;

	for (elm = elm->prev; elm != head; elm = elm->prev) {
		view = wl_container_of(elm, view, link);
		if (view_matches_criteria(view, criteria)) {
			return view;
		}
	}
	return NULL;
}

void
view_array_append(struct wl_array *views,
		enum lab_view_criteria criteria)
{
	struct view *view;
	for_each_view(view, &server.views, criteria) {
		struct view **entry = wl_array_add(views, sizeof(*entry));
		if (!entry) {
			wlr_log(WLR_ERROR, "wl_array_add(): out of memory");
			continue;
		}
		*entry = view;
	}
}

enum view_wants_focus
view_wants_focus(struct view *view)
{
	assert(view);
	if (view->impl->wants_focus) {
		return view->impl->wants_focus(view);
	}
	return VIEW_WANTS_FOCUS_ALWAYS;
}

bool
view_is_focusable(struct view *view)
{
	assert(view);
	if (!view->surface) {
		return false;
	}

	switch (view_wants_focus(view)) {
	case VIEW_WANTS_FOCUS_ALWAYS:
	case VIEW_WANTS_FOCUS_LIKELY:
		return view->mapped;
	default:
		return false;
	}
}

void
view_offer_focus(struct view *view)
{
	assert(view);
	if (view->impl->offer_focus) {
		view->impl->offer_focus(view);
	}
}

/**
 * All view_apply_xxx_geometry() functions must *not* modify
 * any state besides repositioning or resizing the view.
 *
 * They may be called repeatably during output layout changes.
 */

struct wlr_box
view_get_edge_snap_box(struct view *view, struct output *output,
		enum lab_edge edge)
{
	struct wlr_box usable = output_usable_area_in_layout_coords(output);
	int x1 = rc.gap;
	int y1 = rc.gap;
	int x2 = usable.width - rc.gap;
	int y2 = usable.height - rc.gap;

	if (edge & LAB_EDGE_RIGHT) {
		x1 = (usable.width + rc.gap) / 2;
	}
	if (edge & LAB_EDGE_LEFT) {
		x2 = (usable.width - rc.gap) / 2;
	}
	if (edge & LAB_EDGE_BOTTOM) {
		y1 = (usable.height + rc.gap) / 2;
	}
	if (edge & LAB_EDGE_TOP) {
		y2 = (usable.height - rc.gap) / 2;
	}

	struct wlr_box dst = {
		.x = x1 + usable.x,
		.y = y1 + usable.y,
		.width = x2 - x1,
		.height = y2 - y1,
	};

	if (view) {
		struct border margin = ssd_get_margin(view->ssd);
		dst.x += margin.left;
		dst.y += margin.top;
		dst.width -= margin.left + margin.right;
		dst.height -= margin.top + margin.bottom;
	}

	return dst;
}

static bool
view_discover_output(struct view *view, struct wlr_box *geometry)
{
	assert(view);

	if (!geometry) {
		geometry = &view->current;
	}

	struct output *output =
		output_nearest_to(geometry->x + geometry->width / 2,
			geometry->y + geometry->height / 2);

	if (output && output != view->output) {
		view->output = output;
		return true;
	}

	return false;
}

void
view_set_activated(struct view *view, bool activated)
{
	assert(view);
	ssd_set_active(view->ssd, activated);
	if (view->impl->set_activated) {
		view->impl->set_activated(view, activated);
	}

	wl_signal_emit_mutable(&view->events.activated, &activated);

	if (rc.kb_layout_per_window) {
		if (!activated) {
			/* Store configured keyboard layout per view */
			view->keyboard_layout =
				server.seat.keyboard_group->keyboard.modifiers.group;
		} else {
			/* Switch to previously stored keyboard layout */
			keyboard_update_layout(&server.seat, view->keyboard_layout);
		}
	}
	output_set_has_fullscreen_view(view->output, view->fullscreen);
}

void
view_set_suspended(struct view *view, bool suspended)
{
	assert(view);
	if (view->impl->set_suspended) {
		view->impl->set_suspended(view, suspended);
	}
}

void
view_set_output(struct view *view, struct output *output)
{
	assert(view);
	if (!output_is_usable(output)) {
		wlr_log(WLR_ERROR, "invalid output set for view");
		return;
	}
	view->output = output;
	/* Show fullscreen views above top-layer */
	if (view->fullscreen) {
		desktop_update_top_layer_visibility();
	}
}

void
view_close(struct view *view)
{
	assert(view);
	view_close_snapshot_take(view);
	if (view->impl->close) {
		view->impl->close(view);
	}
}

static void
view_update_outputs(struct view *view)
{
	struct output *output;
	struct wlr_output_layout *layout = server.output_layout;

	uint64_t new_outputs = 0;
	wl_list_for_each(output, &server.outputs, link) {
		if (output_is_usable(output) && wlr_output_layout_intersects(
				layout, output->wlr_output, &view->current)) {
			new_outputs |= output->id_bit;
		}
	}

	if (new_outputs != view->outputs) {
		view->outputs = new_outputs;
		wl_signal_emit_mutable(&view->events.new_outputs, NULL);
		desktop_update_top_layer_visibility();
	}
}

bool
view_on_output(struct view *view, struct output *output)
{
	assert(view);
	assert(output);
	return (view->outputs & output->id_bit) != 0;
}

void
view_move(struct view *view, int x, int y)
{
	assert(view);
	view_move_resize(view, (struct wlr_box){
		.x = x, .y = y,
		.width = view->pending.width,
		.height = view->pending.height
	});
}

/* --- window open animation: spring slide-up from below.
 * Physics: critically-damped-ish spring (M3 spatial, damping ratio
 * ~0.9) integrated per frame; velocity is preserved across
 * interruptions (cancel snaps to layout, re-trigger carries vel).
 * Offset is visual only and combined with the topbar push offset;
 * any layout move underneath cancels it immediately. --- */
#define MAP_ANIM_OFFSET 120

static struct wl_event_source *map_anim_timer;

static int map_anim_tick(void *data);
static void view_minimize_now(struct view *view, bool minimized);

static void
map_anim_ensure_timer(void)
{
	if (!map_anim_timer) {
		map_anim_timer = wl_event_loop_add_timer(server.wl_event_loop,
			map_anim_tick, NULL);
		wl_event_source_timer_update(map_anim_timer, 16);
	}
}

static void
ge_finish(struct view *view)
{
	view->map_anim = false;
	view->map_anim_applied = 0;
	view->ge_applied_x = 0;
	view->map_anim_vel = 0;
	view->ge_vel_x = 0;
	wlr_scene_node_set_position(&view->scene_tree->node,
		view->current.x + view->ge_applied_x,
		view->current.y + view->topbar_push_applied
			+ view->map_anim_applied);
}

/* --- close animation: snapshot the window at close/unmap time
 * (its own buffer is about to be released), then slide the clone
 * down and fade it out. Client-initiated closes may already have
 * dropped the texture by unmap time; those simply skip. --- */
struct close_anim {
	struct wl_list link;
	struct wlr_scene_buffer *node;
	struct lab_data_buffer *buf;
	double offset, vel;
	int64_t start_ms;
	int base_x, base_y, target_dy;
	double area_norm;
};

static struct wl_list close_anims;
static bool close_anims_init;

static struct lab_data_buffer *
view_snapshot_buffer(struct view *view)
{
	if (!view->surface) {
		return NULL;
	}
	struct wlr_texture *tex = wlr_surface_get_texture(view->surface);
	if (!tex || tex->width == 0 || tex->height == 0) {
		return NULL;
	}
	int w = tex->width, h = tex->height;
	uint8_t *data = malloc((size_t)w * h * 4);
	if (!data) {
		return NULL;
	}
	struct wlr_texture_read_pixels_options opts = {
		.data = data, .format = DRM_FORMAT_ARGB8888,
		.stride = w * 4, .dst_x = 0, .dst_y = 0,
		.src_box = { .x = 0, .y = 0, .width = w, .height = h },
	};
	if (!wlr_texture_read_pixels(tex, &opts)) {
		free(data);
		return NULL;
	}
	return buffer_create_from_data(data, w, h, w * 4);
}

static void
close_anim_start(struct view *view, struct lab_data_buffer *buf)
{
	if (!close_anims_init) {
		wl_list_init(&close_anims);
		close_anims_init = true;
	}
	struct close_anim *anim = znew(*anim);
	anim->buf = buf;
	anim->node = lab_wlr_scene_buffer_create(
		view->scene_tree->node.parent, &buf->base);
	if (!anim->node) {
		wlr_buffer_drop(&buf->base);
		free(anim);
		return;
	}
	wlr_scene_buffer_set_dest_size(anim->node,
		view->current.width, view->current.height);
	anim->base_x = view->current.x;
	anim->base_y = view->current.y;
	wlr_scene_node_set_position(&anim->node->node,
		anim->base_x, anim->base_y);
	anim->target_dy = view->current.height + 60;
	anim->area_norm = (double)view->current.width
		* view->current.height / 307200.0;
	anim->start_ms = lab_anim_now_ms();
	wl_list_insert(&close_anims, &anim->link);
	map_anim_ensure_timer();
}

static bool
close_anim_eligible(struct view *view)
{
	return view_is_floating(view) && !view->fullscreen;
}

/* Called from view_close() before the client is asked to close */
void
view_close_snapshot_take(struct view *view)
{
	if (!view->mapped || !close_anim_eligible(view)
			|| view->close_snapshot) {
		return;
	}
	view->close_snapshot = view_snapshot_buffer(view);
}

/* Called from view_impl_unmap(): start the clone animation if we
 * have (or can still take) a snapshot of the closing window. */
void
view_close_anim_begin(struct view *view)
{
	struct lab_data_buffer *buf = view->close_snapshot;
	view->close_snapshot = NULL;
	if (!buf) {
		if (!close_anim_eligible(view)) {
			return;
		}
		buf = view_snapshot_buffer(view);
	}
	if (buf) {
		close_anim_start(view, buf);
	}
}

static bool
close_anims_tick(void)
{
	if (!close_anims_init) {
		return false;
	}
	struct close_anim *anim, *next;
	bool active = false;
	wl_list_for_each_safe(anim, next, &close_anims, link) {
		int64_t elapsed = lab_anim_now_ms() - anim->start_ms;
		const double dt = 1.0 / 60.0;
		double mass = 0.5;
		double k_total = lab_anim_spring_k(mass,
			lab_anim_duration(anim->area_norm));
		double damping = 2.0 * lab_anim_zeta(anim->area_norm) * sqrt(k_total);
		for (int sub = 0; sub < 4; sub++) {
			double acc = (-k_total * (anim->offset - anim->target_dy)
				- damping * anim->vel) / mass;
			anim->vel += acc * (dt / 4);
			anim->offset += anim->vel * (dt / 4);
		}
		wlr_scene_node_set_position(&anim->node->node,
			anim->base_x, anim->base_y + (int)lround(anim->offset));
		if (anim->offset >= anim->target_dy - 30
				|| elapsed > MAX(lab_anim_duration(anim->area_norm) * 2, 200)) {
			wl_list_remove(&anim->link);
			wlr_scene_node_destroy(&anim->node->node);
			wlr_buffer_drop(&anim->buf->base);
			free(anim);
		} else {
			active = true;
		}
	}
	return active;
}

static int
map_anim_tick(void *data)
{
	(void)data;
	bool active = close_anims_tick();
	struct view *view;
	wl_list_for_each(view, &server.views, link) {
		if (view->ge_pending
				&& lab_anim_now_ms() - view->ge_start_ms > 1000) {
			view->ge_pending = false; /* geometry never arrived */
		}
		if (!view->map_anim) {
			continue;
		}
		int64_t elapsed = lab_anim_now_ms() - view->ge_start_ms;
		if (!view->mapped) {
			view->map_anim = false;
			view->map_anim_applied = 0;
			view->ge_applied_x = 0;
			continue;
		}
		bool geom_changed = view->current.x != view->ge_base_x
			|| view->current.y != view->ge_base_y
			|| view->current.width != view->ge_base_w
			|| view->current.height != view->ge_base_h;
		if (geom_changed) {
			/* Initial configure flurry right after map: follow
			 * silently for a grace period, then treat any
			 * layout/user move as cancellation. */
			if (view->ge_kind == 0 && elapsed < 150) {
				view->ge_base_x = view->current.x;
				view->ge_base_y = view->current.y;
				view->ge_base_w = view->current.width;
				view->ge_base_h = view->current.height;
			} else {
				int kind = view->ge_kind;
				ge_finish(view);
				if (kind == 2) {
					view_minimize_now(view, true);
				}
				continue;
			}
		}
		double target_y = view->ge_kind == 2
			? (view->ge_target_dy > 0 ? view->ge_target_dy : 180)
			: 0.0;
		double area_norm = (double)view->current.width
			* view->current.height / 307200.0;
		double mass = area_norm;
		if (mass < 0.15) {
			mass = 0.15;
		}
		int dur = lab_anim_duration(area_norm);
		double k_total = lab_anim_spring_k(mass, dur);
		double damping = 2.0 * lab_anim_zeta(area_norm) * sqrt(k_total);
		const double dt = 1.0 / 60.0;
		for (int sub = 0; sub < 4; sub++) {
			double acc_x = (-k_total * view->ge_applied_x
				- damping * view->ge_vel_x) / mass;
			double acc_y = (-k_total
					* (view->map_anim_applied - target_y)
				- damping * view->map_anim_vel) / mass;
			view->ge_vel_x += acc_x * (dt / 4);
			view->map_anim_vel += acc_y * (dt / 4);
			view->ge_applied_x += (int)lround(view->ge_vel_x * (dt / 4));
			view->map_anim_applied += (int)lround(view->map_anim_vel * (dt / 4));
		}
		bool settled = abs(view->ge_applied_x) < 1
			&& fabs(view->ge_vel_x) < 20.0
			&& abs(view->map_anim_applied - (int)target_y) < 2
			&& fabs(view->map_anim_vel) < 30.0;
		if (view->ge_kind == 2
				&& view->map_anim_applied >= (int)target_y - 2) {
			ge_finish(view);
			view_minimize_now(view, true);
			continue;
		}
		if (settled || elapsed > MAX(dur * 4, 400)) {
			int kind = view->ge_kind;
			ge_finish(view);
			if (kind == 2) {
				view_minimize_now(view, true);
			}
			continue;
		}
		wlr_scene_node_set_position(&view->scene_tree->node,
			view->current.x + view->ge_applied_x,
			view->current.y + view->topbar_push_applied
				+ view->map_anim_applied);
		active = true;
	}
	if (!active) {
		wl_event_source_remove(map_anim_timer);
		map_anim_timer = NULL;
		return 0;
	}
	wl_event_source_timer_update(map_anim_timer, 16);
	return 0;
}

static void
map_anim_start(struct view *view)
{
	view->map_anim = true;
	view->ge_kind = 0;
	view->map_anim_applied = MAP_ANIM_OFFSET;
	view->ge_applied_x = 0;
	view->ge_base_x = view->current.x;
	view->ge_base_y = view->current.y;
	view->ge_base_w = view->current.width;
	view->ge_base_h = view->current.height;
	view->ge_start_ms = lab_anim_now_ms();
	/* map_anim_vel/ge_vel_x intentionally preserved (velocity continuity) */
	wlr_scene_node_set_position(&view->scene_tree->node,
		view->current.x + view->ge_applied_x,
		view->current.y + view->topbar_push_applied + MAP_ANIM_OFFSET);
	map_anim_ensure_timer();
}

static void
ge_start_maximize(struct view *view)
{
	view->map_anim = true;
	view->ge_kind = 1;
	view->ge_applied_x = view->ge_from_x - view->current.x;
	view->map_anim_applied = view->ge_from_y - view->current.y;
	view->ge_base_x = view->current.x;
	view->ge_base_y = view->current.y;
	view->ge_base_w = view->current.width;
	view->ge_base_h = view->current.height;
	view->ge_start_ms = lab_anim_now_ms();
	wlr_scene_node_set_position(&view->scene_tree->node,
		view->current.x + view->ge_applied_x,
		view->current.y + view->topbar_push_applied
			+ view->map_anim_applied);
	map_anim_ensure_timer();
}

void
view_moved(struct view *view)
{
	assert(view);
	if (view->topbar_push_target > 0
			&& (view->current.x != view->topbar_base_x
				|| view->current.y != view->topbar_base_y)) {
		/* user/layout moved the window: drop the topbar push */
		view->topbar_push_target = 0;
		view->topbar_push_applied = 0;
	}
	/* Single point where animation offsets meet layout position */
	wlr_scene_node_set_position(&view->scene_tree->node,
		view->current.x + view->ge_applied_x,
		view->current.y + view->topbar_push_applied
			+ view->map_anim_applied);
	/*
	 * Only floating views change output when moved. Non-floating
	 * views (maximized/tiled/fullscreen) are tied to a particular
	 * output when they enter that state.
	 */
	if (view_is_floating(view)) {
		view_discover_output(view, NULL);
	}
	view_update_outputs(view);
	ssd_update_geometry(view->ssd);
	cursor_update_focus();
	if (rc.resize_indicator && server.grabbed_view == view) {
		resize_indicator_update(view);
	}
	if (view->ge_pending) {
		view->ge_pending = false;
		ge_start_maximize(view);
	}
	if (view->mapped && !view->map_seen) {
		view->map_seen = true;
		if (view_is_floating(view)) {
			map_anim_start(view);
		}
	} else if (!view->mapped) {
		view->map_seen = false;
		view->map_anim = false;
		view->map_anim_applied = 0;
		view->map_anim_vel = 0;
		view->ge_applied_x = 0;
		view->ge_vel_x = 0;
		view->ge_pending = false;
	}
}

void
view_move_resize(struct view *view, struct wlr_box geo)
{
	assert(view);
	if (view->impl->configure) {
		view->impl->configure(view, geo);
	}

	/*
	 * If the move/resize was user-initiated (rather than due to
	 * output layout change), then update the last placement info.
	 *
	 * TODO: consider also updating view->output here for floating
	 * views (based on view->pending) rather than waiting until
	 * view_moved(). This might eliminate some race conditions with
	 * view_adjust_for_layout_change(), which uses view->pending.
	 * Not sure if it might have other side-effects though.
	 */
	if (!view->adjusting_for_layout_change) {
		view_save_last_placement(view);
	}
}

void
view_resize_relative(struct view *view, int left, int right, int top, int bottom)
{
	assert(view);
	if (view->fullscreen || view->maximized != VIEW_AXIS_NONE) {
		return;
	}
	view_set_shade(view, false);
	struct wlr_box newgeo = view->pending;
	newgeo.x -= left;
	newgeo.width += left + right;
	newgeo.y -= top;
	newgeo.height += top + bottom;
	view_move_resize(view, newgeo);
	view_set_untiled(view);
}

void
view_move_relative(struct view *view, int x, int y)
{
	assert(view);
	if (view->fullscreen) {
		return;
	}
	view_maximize(view, VIEW_AXIS_NONE);
	if (view_is_tiled(view)) {
		view_set_untiled(view);
		view_move_resize(view, view->natural_geometry);
	}
	view_move(view, view->pending.x + x, view->pending.y + y);
}

static bool
view_compute_near_cursor_position(struct view *view, struct wlr_box *geom)
{
	assert(view);

	struct output *pending_output = output_nearest_to_cursor();
	struct wlr_box usable = output_usable_area_in_layout_coords(pending_output);

	/* Limit usable region to account for gap */
	usable.x += rc.gap;
	usable.y += rc.gap;
	usable.width -= 2 * rc.gap;
	usable.height -= 2 * rc.gap;

	if (wlr_box_empty(geom) || wlr_box_empty(&usable)) {
		return false;
	}

	struct border margin = ssd_thickness(view);
	struct seat *seat = &server.seat;

	int total_width = geom->width + margin.left + margin.right;
	int total_height = geom->height + margin.top + margin.bottom;

	int x = (int)seat->cursor->x - (total_width / 2);
	int y = (int)seat->cursor->y - (total_height / 2);

	/*
	 * Order of MIN/MAX is significant here (so that the top-left
	 * corner of the view remains visible even if the view is larger
	 * than the usable output area)
	 */
	x = MIN(x, usable.x + usable.width - total_width);
	geom->x = MAX(x, usable.x) + margin.left;
	y = MIN(y, usable.y + usable.height - total_height);
	geom->y = MAX(y, usable.y) + margin.top;

	return true;
}

struct view_size_hints
view_get_size_hints(struct view *view)
{
	assert(view);
	if (view->impl->get_size_hints) {
		return view->impl->get_size_hints(view);
	}
	return (struct view_size_hints){0};
}

static void
substitute_nonzero(int *a, int *b)
{
	if (!(*a)) {
		*a = *b;
	} else if (!(*b)) {
		*b = *a;
	}
}

static int
round_to_increment(int val, int base, int inc)
{
	if (base < 0 || inc <= 0) {
		return val;
	}
	return base + (val - base + inc / 2) / inc * inc;
}

void
view_adjust_size(struct view *view, int *w, int *h)
{
	assert(view);
	struct view_size_hints hints = view_get_size_hints(view);

	/*
	 * "If a base size is not provided, the minimum size is to be
	 * used in its place and vice versa." (ICCCM 4.1.2.3)
	 */
	substitute_nonzero(&hints.min_width, &hints.base_width);
	substitute_nonzero(&hints.min_height, &hints.base_height);

	/*
	 * Snap width/height to requested size increments (if any).
	 * Typically, terminal emulators use these to make sure that the
	 * terminal is resized to a width/height evenly divisible by the
	 * cell (character) size.
	 */
	*w = round_to_increment(*w, hints.base_width, hints.width_inc);
	*h = round_to_increment(*h, hints.base_height, hints.height_inc);

	/* If a minimum width/height was not set, then use default */
	if (hints.min_width < 1) {
		hints.min_width = LAB_MIN_VIEW_WIDTH;
	}
	if (hints.min_height < 1) {
		hints.min_height = LAB_MIN_VIEW_HEIGHT;
	}
	*w = MAX(*w, hints.min_width);
	*h = MAX(*h, hints.min_height);
}

static void
_minimize(struct view *view, bool minimized, bool *need_refocus)
{
	assert(view);
	if (view->minimized == minimized) {
		return;
	}

	if (view->impl->minimize) {
		view->impl->minimize(view, minimized);
	}

	view->minimized = minimized;
	wl_signal_emit_mutable(&view->events.minimized, NULL);
	view_update_visibility(view);

	/*
	 * Need to focus a different view when:
	 *   - minimizing the active view
	 *   - unminimizing any mapped view
	 */
	*need_refocus |= (minimized ?
		(view == server.active_view) : view->mapped);
}

static void
view_append_children(struct view *view, struct wl_array *children)
{
	assert(view);
	if (view->impl->append_children) {
		view->impl->append_children(view, children);
	}
}

static void
minimize_sub_views(struct view *view, bool minimized, bool *need_refocus)
{
	struct view **child;
	struct wl_array children;

	wl_array_init(&children);
	view_append_children(view, &children);
	wl_array_for_each(child, &children) {
		_minimize(*child, minimized, need_refocus);
		minimize_sub_views(*child, minimized, need_refocus);
	}
	wl_array_release(&children);
}

/*
 * Minimize the whole view-hierarchy from top to bottom regardless of which one
 * in the hierarchy requested the minimize. For example, if an 'About' or
 * 'Open File' dialog is minimized, its toplevel is minimized also. And vice
 * versa.
 */
void
view_minimize(struct view *view, bool minimized)
{
	assert(view);
	bool cancel_min = !minimized && view->map_anim
		&& view->ge_kind == 2;
	if (cancel_min) {
		/* toggling back mid-animation: keep offset/velocity,
		 * retarget the spring to the resting position */
		view->ge_kind = 0;
		view->map_anim = true;
	}
	if (minimized && view->mapped && !view->minimized
			&& !view->map_anim && view_is_floating(view)
			&& server.input_mode != LAB_INPUT_STATE_CYCLE
			&& view_get_root(view) == view) {
		view->map_anim = true;
		view->ge_kind = 2;
		view->ge_applied_x = 0;
		view->map_anim_applied = 0;
		view->ge_base_x = view->current.x;
		view->ge_base_y = view->current.y;
		view->ge_base_w = view->current.width;
		view->ge_base_h = view->current.height;
		view->ge_target_dy = view->current.height
			+ rc.theme->border_width + 30;
		if (view_titlebar_visible(view)) {
			view->ge_target_dy += rc.theme->titlebar_height;
		}
		view->ge_start_ms = lab_anim_now_ms();
		map_anim_ensure_timer();
		return;
	}
	bool was_minimized = view->minimized;
	view_minimize_now(view, minimized);
	if (!minimized && was_minimized && view_is_floating(view)) {
		/* restore slide-up (from current offset if mid-minimize) */
		if (!cancel_min) {
			view->map_anim_applied = MAP_ANIM_OFFSET;
			view->ge_applied_x = 0;
			view->map_anim_vel = 0;
			view->ge_vel_x = 0;
		}
		view->map_anim = true;
		view->ge_kind = 0;
		view->ge_base_x = view->current.x;
		view->ge_base_y = view->current.y;
		view->ge_base_w = view->current.width;
		view->ge_base_h = view->current.height;
		view->ge_start_ms = lab_anim_now_ms();
		wlr_scene_node_set_position(&view->scene_tree->node,
			view->current.x + view->ge_applied_x,
			view->current.y + view->topbar_push_applied
				+ view->map_anim_applied);
		map_anim_ensure_timer();
	}
}

static void
view_minimize_now(struct view *view, bool minimized)
{
	assert(view);
	bool need_refocus = false;

	if (server.input_mode == LAB_INPUT_STATE_CYCLE) {
		wlr_log(WLR_ERROR, "not minimizing window while window switching");
		return;
	}

	/*
	 * Minimize the root window first because some xwayland clients send a
	 * request-unmap to sub-windows at this point (for example gimp and its
	 * 'open file' dialog), so it saves trying to unmap them twice
	 */
	struct view *root = view_get_root(view);
	_minimize(root, minimized, &need_refocus);
	minimize_sub_views(root, minimized, &need_refocus);

	/*
	 * Update focus only at the end to avoid repeated focus changes.
	 * desktop_focus_view() will raise all sibling views together.
	 */
	if (need_refocus) {
		if (minimized) {
			desktop_focus_topmost_view();
		} else {
			desktop_focus_view(view, /* raise */ true);
		}
	}
}

bool
view_compute_centered_position(struct view *view, const struct wlr_box *ref,
		int w, int h, int *x, int *y)
{
	assert(view);
	if (w <= 0 || h <= 0) {
		wlr_log(WLR_ERROR, "view has empty geometry, not centering");
		return false;
	}
	if (!output_is_usable(view->output)) {
		wlr_log(WLR_ERROR, "view has no output, not centering");
		return false;
	}

	struct border margin = ssd_get_margin(view->ssd);
	struct wlr_box usable = output_usable_area_in_layout_coords(view->output);
	int width = w + margin.left + margin.right;
	int height = h + margin.top + margin.bottom;

	/* If reference box is NULL then center to usable area */
	box_center(width, height, ref ? ref : &usable, &usable, x, y);

	*x += margin.left;
	*y += margin.top;

	return true;
}

/* Make sure the passed-in view geometry is visible in view->output */
static bool
adjust_floating_geometry(struct view *view, struct wlr_box *geometry,
		bool midpoint_visibility)
{
	assert(view);

	if (!output_is_usable(view->output)) {
		wlr_log(WLR_ERROR, "view has no output, not positioning");
		return false;
	}

	/* Avoid moving panels out of their own reserved area ("strut") */
	if (window_rules_get_property(view, "fixedPosition") == LAB_PROP_TRUE
			|| view_has_strut_partial(view)) {
		return false;
	}

	bool adjusted = false;
	bool onscreen = false;
	if (wlr_output_layout_intersects(server.output_layout,
			view->output->wlr_output, geometry)) {
		/* Always make sure the titlebar starts within the usable area */
		struct border margin = ssd_get_margin(view->ssd);
		struct wlr_box usable =
			output_usable_area_in_layout_coords(view->output);

		if (geometry->x < usable.x + margin.left) {
			geometry->x = usable.x + margin.left;
			adjusted = true;
		}

		if (geometry->y < usable.y + margin.top) {
			geometry->y = usable.y + margin.top;
			adjusted = true;
		}

		if (!midpoint_visibility) {
			/*
			 * If midpoint visibility is not required, the view is
			 * on screen if at least one pixel is visible.
			 */
			onscreen = true;
		} else {
			/* Otherwise, make sure the midpoint is on screen */
			int mx = geometry->x + geometry->width / 2;
			int my = geometry->y + geometry->height / 2;

			onscreen = mx <= usable.x + usable.width &&
				my <= usable.y + usable.height;
		}
	}

	if (onscreen) {
		return adjusted;
	}

	/* Reposition offscreen automatically if configured to do so */
	return view_compute_position_by_policy(view, geometry,
		/* allow_cursor */ true, rc.placement_policy);
}

struct wlr_box
view_get_fallback_natural_geometry(struct view *view)
{
	struct wlr_box box = {
		.width = VIEW_FALLBACK_WIDTH,
		.height = VIEW_FALLBACK_HEIGHT,
	};
	view_compute_position_by_policy(view, &box,
		/* allow_cursor */ true, rc.placement_policy);
	return box;
}

void
view_store_natural_geometry(struct view *view)
{
	assert(view);
	/*
	 * Do not overwrite the stored geometry if fullscreen or tiled.
	 * Maximized views are handled on a per-axis basis (see below).
	 */
	if (view->fullscreen || view_is_tiled(view)) {
		return;
	}

	/*
	 * Note that for xdg-shell views that start fullscreen or maximized,
	 * we end up storing a natural geometry of 0x0. This is intentional.
	 * When leaving fullscreen or unmaximizing, we pass 0x0 to the
	 * xdg-toplevel configure event, which means the application should
	 * choose its own size.
	 */
	if (!(view->maximized & VIEW_AXIS_HORIZONTAL)) {
		view->natural_geometry.x = view->pending.x;
		view->natural_geometry.width = view->pending.width;
	}
	if (!(view->maximized & VIEW_AXIS_VERTICAL)) {
		view->natural_geometry.y = view->pending.y;
		view->natural_geometry.height = view->pending.height;
	}
}

int
view_effective_height(struct view *view, bool use_pending)
{
	assert(view);

	if (view->shaded) {
		return 0;
	}

	return use_pending ? view->pending.height : view->current.height;
}

void
view_center(struct view *view, const struct wlr_box *ref)
{
	assert(view);
	int x, y;
	if (view_compute_centered_position(view, ref, view->pending.width,
			view->pending.height, &x, &y)) {
		view_move(view, x, y);
	}
}

/*
 * Algorithm based on KWin's implementation:
 * https://github.com/KDE/kwin/blob/df9f8f8346b5b7645578e37365dabb1a7b02ca5a/src/placement.cpp#L589
 */
static bool
view_compute_cascaded_position(struct view *view, struct wlr_box *geom)
{
	/* "cascade" policy places a new view at center by default */
	struct wlr_box center = *geom;
	if (!view_compute_centered_position(view, NULL, center.width,
			center.height, &center.x, &center.y)) {
		return false;
	}

	struct border margin = ssd_get_margin(view->ssd);
	center.x -= margin.left;
	center.y -= margin.top;
	center.width += margin.left + margin.right;
	center.height += margin.top + margin.bottom;

	/* Candidate geometry to which the view is moved */
	struct wlr_box candidate = center;

	struct wlr_box usable = output_usable_area_in_layout_coords(view->output);

	/* TODO: move this logic to rcxml.c */
	int offset_x = rc.placement_cascade_offset_x;
	int offset_y = rc.placement_cascade_offset_y;
	struct theme *theme = rc.theme;
	int default_offset = theme->titlebar_height + theme->border_width + 5;
	if (offset_x <= 0) {
		offset_x = default_offset;
	}
	if (offset_y <= 0) {
		offset_y = default_offset;
	}

	/*
	 * Keep updating the candidate until it doesn't cover any existing views
	 * or doesn't fit within the usable area.
	 */
	bool candidate_updated = true;
	while (candidate_updated) {
		candidate_updated = false;
		struct wlr_box covered = {0};

		/* Iterate over views from top to bottom */
		struct view *other_view;
		for_each_view(other_view, &server.views,
				LAB_VIEW_CRITERIA_CURRENT_WORKSPACE) {
			struct wlr_box other = ssd_max_extents(other_view);
			if (other_view == view
					|| view->minimized
					|| !box_intersects(&candidate, &other)) {
				continue;
			}
			/*
			 * If the candidate covers an existing view whose
			 * top-left corner is not covered by other views,
			 * shift the candidate to bottom-right.
			 */
			if (wlr_box_contains_box(&candidate, &other)
					&& !wlr_box_contains_point(
						&covered, other.x, other.y)) {
				candidate.x = other.x + offset_x;
				candidate.y = other.y + offset_y;
				if (!wlr_box_contains_box(&usable, &candidate)) {
					/*
					 * If the candidate doesn't fit within
					 * the usable area, fall back to center
					 * and finish updating the candidate.
					 */
					candidate = center;
					break;
				} else {
					/* Repeat with the new candidate */
					candidate_updated = true;
					break;
				}
			}
			/*
			 * We use just a bounding box to represent the covered
			 * area, which would be fine for our use-case.
			 */
			box_union(&covered, &covered, &other);
		}
	}

	geom->x = candidate.x + margin.left;
	geom->y = candidate.y + margin.top;
	return true;
}

bool
view_compute_position_by_policy(struct view *view, struct wlr_box *geom,
		bool allow_cursor, enum lab_placement_policy policy)
{
	if (allow_cursor && policy == LAB_PLACE_CURSOR) {
		return view_compute_near_cursor_position(view, geom);
	} else if (policy == LAB_PLACE_AUTOMATIC) {
		return placement_find_best(view, geom);
	} else if (policy == LAB_PLACE_CASCADE) {
		return view_compute_cascaded_position(view, geom);
	} else {
		return view_compute_centered_position(view, NULL,
			geom->width, geom->height, &geom->x, &geom->y);
	}
}

void
view_place_by_policy(struct view *view, bool allow_cursor,
		enum lab_placement_policy policy)
{
	view_set_fullscreen(view, false);
	view_maximize(view, VIEW_AXIS_NONE);
	if (view_is_tiled(view)) {
		view_set_untiled(view);
		view_move_resize(view, view->natural_geometry);
	}

	struct wlr_box geom = view->pending;
	if (view_compute_position_by_policy(view, &geom, allow_cursor, policy)) {
		view_move(view, geom.x, geom.y);
	}
}

void
view_constrain_size_to_that_of_usable_area(struct view *view)
{
	if (!view || !output_is_usable(view->output) || view->fullscreen) {
		return;
	}

	struct wlr_box usable_area =
			output_usable_area_in_layout_coords(view->output);
	struct border margin = ssd_get_margin(view->ssd);

	int available_width = usable_area.width - margin.left - margin.right;
	int available_height = usable_area.height - margin.top - margin.bottom;

	if (available_width <= 0 || available_height <= 0) {
		return;
	}

	if (available_height >= view->pending.height &&
			available_width >= view->pending.width) {
		return;
	}

	int width = MIN(view->pending.width, available_width);
	int height = MIN(view->pending.height, available_height);

	int right_edge = usable_area.x + usable_area.width;
	int bottom_edge = usable_area.y + usable_area.height;

	int x =
		MAX(usable_area.x + margin.left,
			MIN(view->pending.x, right_edge - width - margin.right));

	int y =
		MAX(usable_area.y + margin.top,
			MIN(view->pending.y, bottom_edge - height - margin.bottom));

	struct wlr_box box = {
		.x = x,
		.y = y,
		.width = width,
		.height = height,
	};
	view_move_resize(view, box);
}

void
view_apply_natural_geometry(struct view *view)
{
	assert(view);
	assert(view_is_floating(view));

	struct wlr_box geometry = view->natural_geometry;
	/* Only adjust natural geometry if known (not 0x0) */
	if (!wlr_box_empty(&geometry)) {
		adjust_floating_geometry(view, &geometry,
			/* midpoint_visibility */ false);
	}
	view_move_resize(view, geometry);
}

struct wlr_box
view_get_region_snap_box(struct view *view, struct region *region)
{
	struct wlr_box geo = region->geo;

	/* Adjust for rc.gap */
	if (rc.gap) {
		double half_gap = rc.gap / 2.0;
		struct wlr_fbox offset = {
			.x = half_gap,
			.y = half_gap,
			.width = -rc.gap,
			.height = -rc.gap
		};
		struct wlr_box usable =
			output_usable_area_in_layout_coords(region->output);
		if (geo.x == usable.x) {
			offset.x += half_gap;
			offset.width -= half_gap;
		}
		if (geo.y == usable.y) {
			offset.y += half_gap;
			offset.height -= half_gap;
		}
		if (geo.x + geo.width == usable.x + usable.width) {
			offset.width -= half_gap;
		}
		if (geo.y + geo.height == usable.y + usable.height) {
			offset.height -= half_gap;
		}
		geo.x += offset.x;
		geo.y += offset.y;
		geo.width += offset.width;
		geo.height += offset.height;
	}

	/* And adjust for current view */
	if (view) {
		struct border margin = ssd_get_margin(view->ssd);
		geo.x += margin.left;
		geo.y += margin.top;
		geo.width -= margin.left + margin.right;
		geo.height -= margin.top + margin.bottom;
	}

	return geo;
}

static void
view_apply_region_geometry(struct view *view)
{
	assert(view);
	assert(view->tiled_region || view->tiled_region_evacuate);
	struct output *output = view->output;
	assert(output_is_usable(output));

	if (view->tiled_region_evacuate) {
		/* View was evacuated from a destroying output */
		/* Get new output local region, may be NULL */
		view->tiled_region = regions_from_name(
			view->tiled_region_evacuate, output);

		/* Get rid of the evacuate instruction */
		zfree(view->tiled_region_evacuate);

		if (!view->tiled_region) {
			/* Existing region name doesn't exist in rc.xml anymore */
			view_set_untiled(view);
			view_apply_natural_geometry(view);
			return;
		}
	} else if (view->tiled_region->output != output) {
		struct region *region = regions_from_name(view->tiled_region->name, output);
		if (region) {
			view->tiled_region = region;
		}
	}

	struct wlr_box geo = view_get_region_snap_box(view, view->tiled_region);
	view_move_resize(view, geo);
}

static void
view_apply_tiled_geometry(struct view *view)
{
	assert(view);
	assert(view->tiled);
	assert(output_is_usable(view->output));

	view_move_resize(view, view_get_edge_snap_box(view,
		view->output, view->tiled));
}

static void
view_apply_fullscreen_geometry(struct view *view)
{
	assert(view);
	assert(view->fullscreen);
	assert(output_is_usable(view->output));

	struct wlr_box box = { 0 };
	wlr_output_layout_get_box(server.output_layout,
		view->output->wlr_output, &box);
	view_move_resize(view, box);
}

static void
view_apply_maximized_geometry(struct view *view)
{
	assert(view);
	assert(view->maximized != VIEW_AXIS_NONE);
	struct output *output = view->output;
	assert(output_is_usable(output));

	struct wlr_box box = output_usable_area_in_layout_coords(output);

	/*
	 * If one axis (horizontal or vertical) is unmaximized, it
	 * should use the natural geometry. But if that geometry is not
	 * on-screen on the output where the view is maximized, then
	 * center the unmaximized axis.
	 */
	struct wlr_box natural = view->natural_geometry;
	if (view->maximized != VIEW_AXIS_BOTH
			&& !box_intersects(&box, &natural)) {
		view_compute_centered_position(view, NULL,
			natural.width, natural.height,
			&natural.x, &natural.y);
	}

	if (view->ssd_mode) {
		struct border border = ssd_thickness(view);
		box.x += border.left;
		box.y += border.top;
		box.width -= border.right + border.left;
		box.height -= border.top + border.bottom;
	}

	if (view->maximized == VIEW_AXIS_VERTICAL) {
		box.x = natural.x;
		box.width = natural.width;
	} else if (view->maximized == VIEW_AXIS_HORIZONTAL) {
		box.y = natural.y;
		box.height = natural.height;
	}

	view_move_resize(view, box);
}

static void
view_apply_special_geometry(struct view *view)
{
	assert(view);
	assert(!view_is_floating(view));
	if (!output_is_usable(view->output)) {
		wlr_log(WLR_ERROR, "view has no output, not updating geometry");
		return;
	}

	if (view->fullscreen) {
		view_apply_fullscreen_geometry(view);
	} else if (view->maximized != VIEW_AXIS_NONE) {
		view_apply_maximized_geometry(view);
	} else if (view->tiled) {
		view_apply_tiled_geometry(view);
	} else if (view->tiled_region || view->tiled_region_evacuate) {
		view_apply_region_geometry(view);
	} else {
		assert(false); // not reached
	}
}

/*
 * Sets maximized state without updating geometry. Used in interactive
 * move/resize. In most other cases, use view_maximize() instead.
 */
void
view_set_maximized(struct view *view, enum view_axis maximized)
{
	assert(view);
	if (view->maximized == maximized) {
		return;
	}

	if (((view->maximized == VIEW_AXIS_NONE
					&& maximized == VIEW_AXIS_BOTH)
				|| (view->maximized == VIEW_AXIS_BOTH
					&& maximized == VIEW_AXIS_NONE))
			&& !view->fullscreen && view->tiled == LAB_EDGE_NONE) {
		view->ge_from_x = view->current.x;
		view->ge_from_y = view->current.y;
		view->ge_pending = true;
		view->ge_start_ms = lab_anim_now_ms();
	}

	if (view->impl->maximize) {
		view->impl->maximize(view, maximized);
	}

	view->maximized = maximized;
	wl_signal_emit_mutable(&view->events.maximized, NULL);

	/*
	 * Ensure that follow-up actions like SnapToEdge / SnapToRegion
	 * use up-to-date SSD margin information. Otherwise we will end
	 * up using an outdated ssd->margin to calculate offsets.
	 */
	ssd_update_margin(view->ssd);
}

bool
view_is_tiled(struct view *view)
{
	assert(view);
	return (view->tiled || view->tiled_region
		|| view->tiled_region_evacuate);
}

bool
view_is_tiled_and_notify_tiled(struct view *view)
{
	switch (rc.snap_tiling_events_mode) {
	case LAB_TILING_EVENTS_NEVER:
		return false;
	case LAB_TILING_EVENTS_REGION:
		return view->tiled_region || view->tiled_region_evacuate;
	case LAB_TILING_EVENTS_EDGE:
		return view->tiled;
	case LAB_TILING_EVENTS_ALWAYS:
		return view_is_tiled(view);
	}

	return false;
}

bool
view_is_floating(struct view *view)
{
	assert(view);
	return !(view->fullscreen || (view->maximized != VIEW_AXIS_NONE)
		|| view_is_tiled(view));
}

static void
view_notify_tiled(struct view *view)
{
	assert(view);
	if (view->impl->notify_tiled) {
		view->impl->notify_tiled(view);
	}
}

/* Reset tiled state of view without changing geometry */
void
view_set_untiled(struct view *view)
{
	assert(view);
	view->tiled = LAB_EDGE_NONE;
	view->tiled_region = NULL;
	zfree(view->tiled_region_evacuate);
	view_notify_tiled(view);
}

static bool
in_interactive_move(struct view *view)
{
	return (server.input_mode == LAB_INPUT_STATE_MOVE
		&& server.grabbed_view == view);
}

void
view_maximize(struct view *view, enum view_axis axis)
{
	assert(view);

	if (view->maximized == axis) {
		return;
	}

	if (view->fullscreen) {
		return;
	}

	bool store_natural_geometry = !in_interactive_move(view);
	view_set_shade(view, false);

	/*
	 * Maximize/unmaximize via keybind or client request cancels
	 * interactive move/resize.
	 */
	interactive_cancel(view);

	/*
	 * Update natural geometry for any axis that wasn't already
	 * maximized. This is needed even when unmaximizing, because in
	 * single-axis cases the client may have resized the other axis
	 * while one axis was maximized.
	 */
	if (store_natural_geometry) {
		view_store_natural_geometry(view);
	}

	/*
	 * When natural geometry is unknown (0x0) for an xdg-shell view,
	 * we normally send a configure event of 0x0 to get the client's
	 * preferred size, but this doesn't work if unmaximizing only
	 * one axis. So in that corner case, set a fallback geometry.
	 */
	if ((axis == VIEW_AXIS_HORIZONTAL || axis == VIEW_AXIS_VERTICAL)
			&& wlr_box_empty(&view->natural_geometry)) {
		view->natural_geometry = view_get_fallback_natural_geometry(view);
	}

	view_set_maximized(view, axis);
	if (view_is_floating(view)) {
		view_apply_natural_geometry(view);
	} else {
		view_apply_special_geometry(view);
	}
}

void
view_toggle_maximize(struct view *view, enum view_axis axis)
{
	assert(view);
	switch (axis) {
	case VIEW_AXIS_HORIZONTAL:
	case VIEW_AXIS_VERTICAL:
		/* Toggle one axis (XOR) */
		view_maximize(view, view->maximized ^ axis);
		break;
	case VIEW_AXIS_BOTH:
		/*
		 * Maximize in both directions if unmaximized or partially
		 * maximized, otherwise unmaximize.
		 */
		view_maximize(view, (view->maximized == VIEW_AXIS_BOTH) ?
			VIEW_AXIS_NONE : VIEW_AXIS_BOTH);
		break;
	default:
		break;
	}
}

bool
view_wants_decorations(struct view *view)
{
	/* Window-rules take priority if they exist for this view */
	switch (window_rules_get_property(view, "serverDecoration")) {
	case LAB_PROP_TRUE:
		return true;
	case LAB_PROP_FALSE:
		return false;
	default:
		break;
	}

	/*
	 * view->ssd_preference may be set by the decoration implementation
	 * e.g. src/decorations/xdg-deco.c or src/decorations/kde-deco.c.
	 */
	switch (view->ssd_preference) {
	case LAB_SSD_PREF_SERVER:
		return true;
	case LAB_SSD_PREF_CLIENT:
		return false;
	default:
		/*
		 * We don't know anything about the client preference
		 * so fall back to core.decoration settings in rc.xml
		 */
		return rc.xdg_shell_server_side_deco;
	}
}

void
view_set_decorations(struct view *view, enum lab_ssd_mode mode, bool force_ssd)
{
	assert(view);

	if (force_ssd || view_wants_decorations(view)
			|| mode < view->ssd_mode) {
		view_set_ssd_mode(view, mode);
	}
}

void
view_toggle_decorations(struct view *view)
{
	assert(view);

	if (rc.ssd_keep_border && view->ssd_mode == LAB_SSD_MODE_FULL) {
		view_set_ssd_mode(view, LAB_SSD_MODE_BORDER);
	} else if (view->ssd_mode != LAB_SSD_MODE_NONE) {
		view_set_ssd_mode(view, LAB_SSD_MODE_NONE);
	} else {
		view_set_ssd_mode(view, LAB_SSD_MODE_FULL);
	}
}

void
view_set_layer(struct view *view, enum view_layer layer)
{
	assert(view);
	if (view->layer == layer) {
		return;
	}
	view->layer = layer;
	wlr_scene_node_reparent(&view->scene_tree->node,
		view->workspace->view_trees[layer]);

	wl_signal_emit_mutable(&view->events.always_on_top, NULL);
}

void
view_toggle_always_on_top(struct view *view)
{
	assert(view);
	if (view->layer == VIEW_LAYER_ALWAYS_ON_TOP) {
		view_set_layer(view, VIEW_LAYER_NORMAL);
	} else {
		view_set_layer(view, VIEW_LAYER_ALWAYS_ON_TOP);
	}
}

void
view_toggle_always_on_bottom(struct view *view)
{
	assert(view);
	if (view->layer == VIEW_LAYER_ALWAYS_ON_BOTTOM) {
		view_set_layer(view, VIEW_LAYER_NORMAL);
	} else {
		view_set_layer(view, VIEW_LAYER_ALWAYS_ON_BOTTOM);
	}
}

void
view_toggle_visible_on_all_workspaces(struct view *view)
{
	assert(view);
	view->visible_on_all_workspaces = !view->visible_on_all_workspaces;
	ssd_update_geometry(view->ssd);
}

void
view_move_to_workspace(struct view *view, struct workspace *workspace)
{
	assert(view);
	assert(workspace);
	if (view->workspace != workspace) {
		view->workspace = workspace;
		wlr_scene_node_reparent(&view->scene_tree->node,
			workspace->view_trees[view->layer]);
		if (workspace != server.workspaces.current) {
			if (!view->visible_on_all_workspaces) {
				view_set_suspended(view, true);
			}
		} else {
			view_set_suspended(view, false);
		}
	}
}



/* Dominant-color SSD tinting: sample the client buffer at decorate
 * time (center crop, histogram) and derive titlebar/border colors. */
static void
view_sample_dominant_color(struct view *view)
{
	if (!view->surface) {
		return;
	}
	struct wlr_texture *tex = wlr_surface_get_texture(view->surface);
	if (!tex || tex->width == 0 || tex->height == 0) {
		return;
	}
	uint32_t fmt = wlr_texture_preferred_read_format(tex);
	int bpp, ro, go, bo;
	switch (fmt) {
	case DRM_FORMAT_XRGB8888:
	case DRM_FORMAT_ARGB8888:
		bpp = 4; ro = 2; go = 1; bo = 0; break;
	case DRM_FORMAT_XBGR8888:
	case DRM_FORMAT_ABGR8888:
		bpp = 4; ro = 0; go = 1; bo = 2; break;
	case DRM_FORMAT_RGB888:
		bpp = 3; ro = 0; go = 1; bo = 2; break;
	case DRM_FORMAT_BGR888:
		bpp = 3; ro = 2; go = 1; bo = 0; break;
	default:
		return;
	}
	/* Preferred: most-used color of the buffer's first row
	 * (e.g. a terminal's top row is its background color), which
	 * makes the titlebar seamless with the app's top edge. */
	{
		int ao = bpp == 4 ? 3 : -1;
		int rstride = (int)tex->width * bpp;
		uint8_t *rdata = malloc((size_t)rstride);
		if (rdata) {
			struct wlr_texture_read_pixels_options ropts = {
				.data = rdata, .format = fmt, .stride = rstride,
				.dst_x = 0, .dst_y = 0,
				.src_box = { .x = 0, .y = 0,
					.width = (int)tex->width, .height = 1 },
			};
			if (wlr_texture_read_pixels(tex, &ropts)) {
				uint32_t count[64] = { 0 };
				uint32_t sum[64][3] = { 0 };
				int opaque = 0;
				for (uint32_t x = 0; x < tex->width; x++) {
					const uint8_t *px = rdata + (size_t)x * bpp;
					if (ao >= 0 && px[ao] < 128) {
						continue;
					}
					opaque++;
					int r = px[ro], g = px[go], b = px[bo];
					int bin = ((r >> 6) << 4) | ((g >> 6) << 2) | (b >> 6);
					count[bin]++;
					sum[bin][0] += r; sum[bin][1] += g; sum[bin][2] += b;
				}
				if (opaque >= 64) {
					int best = -1;
					for (int i = 0; i < 64; i++) {
						if (best < 0 || count[i] > count[best]) best = i;
					}
					view->dominant_color[0] = (float)sum[best][0] / count[best] / 255.0f;
					view->dominant_color[1] = (float)sum[best][1] / count[best] / 255.0f;
					view->dominant_color[2] = (float)sum[best][2] / count[best] / 255.0f;
					view->dominant_color[3] = 1.0f;
					view->has_dominant_color = true;
					free(rdata);
					return;
				}
			}
			free(rdata);
		}
	}
	int cw = MIN((int)tex->width, 256);
	int ch = MIN((int)tex->height, 256);
	int stride = cw * bpp;
	uint8_t *data = malloc((size_t)stride * ch);
	if (!data) {
		return;
	}
	struct wlr_texture_read_pixels_options opts = {
		.data = data,
		.format = fmt,
		.stride = stride,
		.dst_x = 0,
		.dst_y = 0,
		.src_box = { .x = (int)(tex->width - cw) / 2,
			.y = (int)(tex->height - ch) / 2, .width = cw, .height = ch },
	};
	if (!wlr_texture_read_pixels(tex, &opts)) {
		free(data);
		return;
	}
	int total = cw * ch;
	int samples = MIN(total, 1024);
	uint32_t count[64] = { 0 };
	uint32_t sum[64][3] = { 0 };
	uint32_t seed = tex->width * 31u + tex->height;
	for (int i = 0; i < samples; i++) {
		seed = seed * 1664525u + 1013904223u;
		const uint8_t *px = data + (size_t)((seed >> 8) % total) * bpp;
		int r = px[ro], g = px[go], b = px[bo];
		int bin = ((r >> 6) << 4) | ((g >> 6) << 2) | (b >> 6);
		count[bin]++;
		sum[bin][0] += r; sum[bin][1] += g; sum[bin][2] += b;
	}
	free(data);
	int best = -1;
	for (int i = 0; i < 64; i++) {
		if (best < 0 || count[i] > count[best]) {
			best = i;
		}
	}
	if (best < 0 || count[best] == 0) {
		return;
	}
	view->dominant_color[0] = (float)sum[best][0] / count[best] / 255.0f;
	view->dominant_color[1] = (float)sum[best][1] / count[best] / 255.0f;
	view->dominant_color[2] = (float)sum[best][2] / count[best] / 255.0f;
	view->dominant_color[3] = 1.0f;
	view->has_dominant_color = true;
}

bool
view_dominant_titlebar_colors(struct view *view, float bg[4],
		float border[4], float text[4])
{
	if (!rc.use_dominant_colors || !view->has_dominant_color) {
		return false;
	}
	memcpy(bg, view->dominant_color, sizeof(view->dominant_color));
	/* Titlebar bg is the app's own first-row color unchanged
	 * (seamless with the app). The window border varies from it
	 * by a small step toward the opposite luminance pole, so the
	 * frame reads as its own color without breaking the match. */
	float lum = 0.2126f * bg[0] + 0.7152f * bg[1] + 0.0722f * bg[2];
	if (lum < 0.5f) {
		for (int i = 0; i < 3; i++) {
			border[i] = bg[i] + (1.0f - bg[i]) * 0.06f;
		}
	} else {
		for (int i = 0; i < 3; i++) {
			border[i] = bg[i] * 0.94f;
		}
	}
	border[3] = 1.0f;
	if (lum > 0.55f) {
		memcpy(text, rc.theme->window[SSD_ACTIVE].label_text_color,
			sizeof(view->dominant_color));
	} else {
		text[0] = text[1] = text[2] = text[3] = 1.0f;
	}
	return true;
}


void
view_maybe_resample_dominant(struct view *view)
{
	if (!rc.use_dominant_colors || !view->ssd_mode || !view->surface) {
		return;
	}
	int64_t now = lab_anim_now_ms();
	if (view->has_dominant_color
			&& now - view->dominant_sample_ms < 2000) {
		return;
	}
	struct wlr_texture *tex = wlr_surface_get_texture(view->surface);
	if (!tex || tex->width < 128 || tex->height < 128) {
		return; /* texture not ready yet; retry on next commit */
	}
	float old_color[4] = { 0, 0, 0, 0 };
	bool had = view->has_dominant_color;
	memcpy(old_color, view->dominant_color, sizeof(old_color));
	view_sample_dominant_color(view);
	view->dominant_sample_ms = now;
	if (!view->has_dominant_color) {
		if (had) {
			memcpy(view->dominant_color, old_color,
				sizeof(view->dominant_color));
			view->has_dominant_color = true;
		}
		return;
	}
	float diff = 0;
	for (int i = 0; i < 3; i++) {
		diff = MAX(diff, fabsf(view->dominant_color[i] - old_color[i]));
	}
	if (!had || diff > 0.08f) {
		view_reload_ssd(view);
	}
}

#if HAVE_SCENEFX
static void
scene_set_radius(struct wlr_scene_node *node, int radius, int vw, int vh)
{
	if (node->type == WLR_SCENE_NODE_BUFFER) {
		struct wlr_scene_buffer *buf = wlr_scene_buffer_from_node(node);
		if (buf && buf->dst_width >= vw - 1 && buf->dst_height >= vh - 1) {
			wlr_scene_buffer_set_corner_radius(buf, radius);
		}
		return;
	}
	if (node->type == WLR_SCENE_NODE_TREE) {
		struct wlr_scene_tree *tree = wlr_scene_tree_from_node(node);
		struct wlr_scene_node *child;
		wl_list_for_each(child, &tree->children, link) {
			scene_set_radius(child, radius, vw, vh);
		}
	}
}
#endif

void
view_update_corner_radius(struct view *view)
{
#if HAVE_SCENEFX
	if (!view || !view->scene_tree) {
		return;
	}
	bool squared = view->fullscreen
		|| view->maximized == VIEW_AXIS_BOTH || view_is_tiled(view);
	int radius = squared ? 0 : rc.corner_radius;
	scene_set_radius(&view->scene_tree->node, radius,
		view->current.width, view->current.height);
#else
	(void)view;
#endif
}

static void
decorate(struct view *view)
{
	if (rc.use_dominant_colors) {
		view_sample_dominant_color(view);
	}
	view_update_corner_radius(view);
	if (!view->ssd) {
		view->ssd = ssd_create(view,
			view == server.active_view);
	}
}

static void
undecorate(struct view *view)
{
	ssd_destroy(view->ssd);
	view->ssd = NULL;
}

bool
view_titlebar_visible(struct view *view)
{
	if (view->maximized == VIEW_AXIS_BOTH
			&& rc.hide_maximized_window_titlebar) {
		return false;
	}
	return view->ssd_mode == LAB_SSD_MODE_FULL;
}

void
view_set_ssd_mode(struct view *view, enum lab_ssd_mode mode)
{
	assert(view);

	if (view->shaded || view->fullscreen
			|| mode == view->ssd_mode) {
		return;
	}

	/*
	 * Set these first since they are referenced
	 * within the call tree of ssd_create() and ssd_thickness()
	 */
	view->ssd_mode = mode;

	if (mode) {
		decorate(view);
		ssd_set_titlebar(view->ssd, view_titlebar_visible(view));
	} else {
		undecorate(view);
	}

	if (!view_is_floating(view)) {
		view_apply_special_geometry(view);
	}
}

void
view_toggle_fullscreen(struct view *view)
{
	assert(view);

	view_set_fullscreen(view, !view->fullscreen);
}

/* For internal use only. Does not update geometry. */
static void
set_fullscreen(struct view *view, bool fullscreen)
{
	/* When going fullscreen, unshade the window */
	if (fullscreen) {
		view_set_shade(view, false);
	}

	/* Hide decorations when going fullscreen */
	if (fullscreen && view->ssd_mode) {
		undecorate(view);
	}

	if (view->impl->set_fullscreen) {
		view->impl->set_fullscreen(view, fullscreen);
	}

	view->fullscreen = fullscreen;
	wl_signal_emit_mutable(&view->events.fullscreened, NULL);

	/* Re-show decorations when no longer fullscreen */
	if (!fullscreen && view->ssd_mode) {
		decorate(view);
	}

	/* Show fullscreen views above top-layer */
	if (view->output) {
		desktop_update_top_layer_visibility();
	}
}

void
view_set_fullscreen(struct view *view, bool fullscreen)
{
	assert(view);
	if (fullscreen == view->fullscreen) {
		return;
	}
	if (fullscreen) {
		if (!output_is_usable(view->output)) {
			/* Prevent fullscreen with no available outputs */
			return;
		}
		/*
		 * Fullscreen via keybind or client request cancels
		 * interactive move/resize since we can't move/resize
		 * a fullscreen view.
		 */
		interactive_cancel(view);
		view_store_natural_geometry(view);
	}

	set_fullscreen(view, fullscreen);
	if (view_is_floating(view)) {
		view_apply_natural_geometry(view);
	} else {
		view_apply_special_geometry(view);
	}
	output_set_has_fullscreen_view(view->output, view->fullscreen);
	/*
	 * Entering/leaving fullscreen might result in a different
	 * scene node ending up under the cursor even if view_moved()
	 * isn't called. Update cursor focus explicitly for that case.
	 */
	cursor_update_focus();
}

void
view_save_last_placement(struct view *view)
{
	assert(view);
	struct output *output = view->output;
	if (!output_is_usable(output)) {
		wlr_log(WLR_ERROR, "cannot save last placement in unusable output");
		return;
	}
	if (!str_equal(view->last_placement.output_name, output->wlr_output->name)) {
		xstrdup_replace(view->last_placement.output_name,
			output->wlr_output->name);
	}
	view->last_placement.layout_geo = view->pending;
	view->last_placement.relative_geo = view->pending;
	view->last_placement.relative_geo.x -= output->scene_output->x;
	view->last_placement.relative_geo.y -= output->scene_output->y;
}

static void
clear_last_placement(struct view *view)
{
	assert(view);
	zfree(view->last_placement.output_name);
	view->last_placement.relative_geo = (struct wlr_box){0};
	view->last_placement.layout_geo = (struct wlr_box){0};
}

void
view_adjust_for_layout_change(struct view *view)
{
	assert(view);
	if (wlr_box_empty(&view->last_placement.layout_geo)) {
		/* Not using assert() just in case */
		wlr_log(WLR_ERROR, "view has no last placement info");
		return;
	}

	view->adjusting_for_layout_change = true;

	struct wlr_box new_geo;
	struct output *output = output_from_name(view->last_placement.output_name);
	if (output_is_usable(output)) {
		/*
		 * When the previous output (which might have been reconnected
		 * or relocated) is available, keep the relative position on it.
		 */
		new_geo = view->last_placement.relative_geo;
		new_geo.x += output->scene_output->x;
		new_geo.y += output->scene_output->y;
		view->output = output;
	} else {
		/*
		 * Otherwise, evacuate the view to another output. Use the last
		 * layout geometry so that the view position is kept when the
		 * user reconnects the previous output in a different connector
		 * or the reconnected output somehow gets a different name.
		 */
		view_discover_output(view, &view->last_placement.layout_geo);
		new_geo = view->last_placement.layout_geo;
	}

	if (!view_is_floating(view)) {
		view_apply_special_geometry(view);
	} else {
		/* Ensure view is on-screen */
		adjust_floating_geometry(view, &new_geo,
			/* midpoint_visibility */ true);
		view_move_resize(view, new_geo);
	}

	view_update_outputs(view);
	view->adjusting_for_layout_change = false;
}

void
view_evacuate_region(struct view *view)
{
	assert(view);
	assert(view->tiled_region);
	if (!view->tiled_region_evacuate) {
		view->tiled_region_evacuate = xstrdup(view->tiled_region->name);
	}
	view->tiled_region = NULL;
}

void
view_on_output_destroy(struct view *view)
{
	assert(view);
	view->output = NULL;
}

static int
shift_view_to_usable_1d(int size,
		int cur_pos, int cur_lo, int cur_extent,
		int next_pos, int next_lo, int next_extent,
		int margin_lo, int margin_hi)
{
	int cur_min = cur_lo + rc.gap + margin_lo;
	int cur_max = cur_lo + cur_extent - rc.gap - margin_hi;

	int next_min = next_lo + rc.gap + margin_lo;
	int next_max = next_lo + next_extent - rc.gap - margin_hi;

	/*
	 * If the view is fully within the usable area of its original display,
	 * ensure that it is also fully within the usable area of the target.
	 */
	if (cur_pos >= cur_min && cur_pos + size <= cur_max) {
		if (next_pos >= next_min && next_pos + size > next_max) {
			next_pos = next_max - size;
		}

		return MAX(next_pos, next_min);
	}

	/*
	 * If the view was not fully within the usable area of its original
	 * display, kick it onscreen if its midpoint will be off the target.
	 */
	int midpoint = next_pos + size / 2;
	if (next_pos >= next_min && midpoint > next_lo + next_extent) {
		next_pos = next_max - size;
	}

	return MAX(next_pos, next_min);
}

void
view_move_to_edge(struct view *view, enum lab_edge direction, bool snap_to_windows)
{
	assert(view);
	if (!output_is_usable(view->output)) {
		wlr_log(WLR_ERROR, "view has no output, not moving to edge");
		return;
	}

	int dx = 0, dy = 0;
	snap_move_to_edge(view, direction, snap_to_windows, &dx, &dy);

	if (dx != 0 || dy != 0) {
		/* Move the window if a change was discovered */
		view_move(view, view->pending.x + dx, view->pending.y + dy);
		return;
	}

	/* If the view is maximized, do not attempt to jump displays */
	if (view->maximized != VIEW_AXIS_NONE) {
		return;
	}

	/* Otherwise, move to edge of next adjacent display, if possible */
	struct output *output =
		output_get_adjacent(view->output, direction, /* wrap */ false);
	if (!output_is_usable(output)) {
		return;
	}

	/* When jumping to next output, attach to edge nearest the motion */
	struct wlr_box usable = output_usable_area_in_layout_coords(output);
	struct border margin = ssd_get_margin(view->ssd);

	/* Bounds of the possible placement zone in this output */
	int left = usable.x + rc.gap + margin.left;
	int right = usable.x + usable.width - rc.gap - margin.right;
	int top = usable.y + rc.gap + margin.top;
	int bottom = usable.y + usable.height - rc.gap - margin.bottom;

	/* Default target position on new output is current target position */
	int destination_x = view->pending.x;
	int destination_y = view->pending.y;

	/* Compute the new position in the direction of motion */
	direction = lab_edge_invert(direction);
	switch (direction) {
	case LAB_EDGE_LEFT:
		destination_x = left;
		break;
	case LAB_EDGE_RIGHT:
		destination_x = right - view->pending.width;
		break;
	case LAB_EDGE_TOP:
		destination_y = top;
		break;
	case LAB_EDGE_BOTTOM:
		destination_y = bottom
			- view_effective_height(view, /* use_pending */ true);
		break;
	default:
		return;
	}

	struct wlr_box original_usable =
		output_usable_area_in_layout_coords(view->output);

	/* Make sure the window is appropriately in view along the x direction */
	destination_x = shift_view_to_usable_1d(view->pending.width,
		view->pending.x, original_usable.x, original_usable.width,
		destination_x, usable.x, usable.width, margin.left, margin.right);

	/* Make sure the window is appropriately in view along the y direction */
	int eff_height = view_effective_height(view, /* use_pending */ true);
	destination_y = shift_view_to_usable_1d(eff_height,
		view->pending.y, original_usable.y, original_usable.height,
		destination_y, usable.y, usable.height, margin.top, margin.bottom);

	view_set_untiled(view);
	view_set_output(view, output);
	view_move(view, destination_x, destination_y);
}

void
view_grow_to_edge(struct view *view, enum lab_edge direction)
{
	assert(view);
	/* TODO: allow grow to edge if maximized along the other axis */
	if (view->fullscreen || view->maximized != VIEW_AXIS_NONE) {
		return;
	}

	if (!output_is_usable(view->output)) {
		wlr_log(WLR_ERROR, "view has no output, not growing view");
		return;
	}

	view_set_shade(view, false);

	struct wlr_box geo;
	snap_grow_to_next_edge(view, direction, &geo);
	view_move_resize(view, geo);
}

void
view_shrink_to_edge(struct view *view, enum lab_edge direction)
{
	assert(view);

	/* TODO: allow shrink to edge if maximized along the other axis */
	if (view->fullscreen || view->maximized != VIEW_AXIS_NONE) {
		return;
	}

	if (!output_is_usable(view->output)) {
		wlr_log(WLR_ERROR, "view has no output, not shrinking view");
		return;
	}

	view_set_shade(view, false);

	struct wlr_box geo = view->pending;
	snap_shrink_to_next_edge(view, direction, &geo);
	view_move_resize(view, geo);
}

enum view_axis
view_axis_parse(const char *direction)
{
	if (!direction) {
		return VIEW_AXIS_INVALID;
	}
	if (!strcasecmp(direction, "horizontal")) {
		return VIEW_AXIS_HORIZONTAL;
	} else if (!strcasecmp(direction, "vertical")) {
		return VIEW_AXIS_VERTICAL;
	} else if (!strcasecmp(direction, "both")) {
		return VIEW_AXIS_BOTH;
	} else if (!strcasecmp(direction, "none")) {
		return VIEW_AXIS_NONE;
	} else {
		return VIEW_AXIS_INVALID;
	}
}

enum lab_placement_policy
view_placement_parse(const char *policy)
{
	if (!policy) {
		return LAB_PLACE_CENTER;
	}

	if (!strcasecmp(policy, "automatic")) {
		return LAB_PLACE_AUTOMATIC;
	} else if (!strcasecmp(policy, "cursor")) {
		return LAB_PLACE_CURSOR;
	} else if (!strcasecmp(policy, "center")) {
		return LAB_PLACE_CENTER;
	} else if (!strcasecmp(policy, "cascade")) {
		return LAB_PLACE_CASCADE;
	}

	return LAB_PLACE_INVALID;
}

void
view_snap_to_edge(struct view *view, enum lab_edge edge,
		bool across_outputs, bool combine)
{
	assert(view);

	if (view->fullscreen) {
		return;
	}

	struct output *output = view->output;
	if (!output_is_usable(output)) {
		wlr_log(WLR_ERROR, "view has no output, not snapping to edge");
		return;
	}

	bool store_natural_geometry = !in_interactive_move(view);
	view_set_shade(view, false);

	if (lab_edge_is_cardinal(edge) && view->maximized == VIEW_AXIS_NONE
			&& view->tiled != LAB_EDGE_CENTER) {
		enum lab_edge invert_edge = lab_edge_invert(edge);
		/* Represents axis of snapping direction */
		enum lab_edge parallel_mask = edge | invert_edge;
		/*
		 * The vector view->tiled is split to components
		 * parallel/orthogonal to snapping direction. For example,
		 * view->tiled=TOP_LEFT is split to parallel_tiled=TOP and
		 * orthogonal_tiled=LEFT when edge=TOP or edge=BOTTOM.
		 */
		enum lab_edge parallel_tiled = view->tiled & parallel_mask;
		enum lab_edge orthogonal_tiled = view->tiled & ~parallel_mask;

		if (across_outputs && view->tiled == edge) {
			/*
			 * E.g. when window is tiled to up and being snapped
			 * to up again, move it to the output above and tile
			 * it to down.
			 */
			output = output_get_adjacent(view->output, edge,
				/* wrap */ false);
			if (!output_is_usable(output)) {
				return;
			}
			edge = invert_edge;
		} else if (combine && parallel_tiled == invert_edge
				&& orthogonal_tiled != LAB_EDGE_NONE) {
			/*
			 * E.g. when window is tiled to downleft/downright and
			 * being snapped to up, tile it to left/right.
			 */
			edge = view->tiled & ~parallel_mask;
		} else if (combine && parallel_tiled == LAB_EDGE_NONE) {
			/*
			 * E.g. when window is tiled to left/right and being
			 * snapped to up, tile it to upleft/upright.
			 */
			edge = view->tiled | edge;
		}
	}

	if (view->maximized != VIEW_AXIS_NONE) {
		/* Unmaximize + keep using existing natural_geometry */
		view_maximize(view, VIEW_AXIS_NONE);
	} else if (store_natural_geometry) {
		/* store current geometry as new natural_geometry */
		view_store_natural_geometry(view);
	}
	view_set_untiled(view);
	view_set_output(view, output);
	view->tiled = edge;
	view_notify_tiled(view);
	view_apply_tiled_geometry(view);
}

void
view_snap_to_region(struct view *view, struct region *region)
{
	assert(view);
	assert(region);

	if (view->fullscreen) {
		return;
	}

	/* view_apply_region_geometry() needs a usable output */
	if (!output_is_usable(view->output)) {
		wlr_log(WLR_ERROR, "view has no output, not snapping to region");
		return;
	}

	bool store_natural_geometry = !in_interactive_move(view);
	view_set_shade(view, false);

	if (view->maximized != VIEW_AXIS_NONE) {
		/* Unmaximize + keep using existing natural_geometry */
		view_maximize(view, VIEW_AXIS_NONE);
	} else if (store_natural_geometry) {
		/* store current geometry as new natural_geometry */
		view_store_natural_geometry(view);
	}
	view_set_untiled(view);
	view->tiled_region = region;
	view_notify_tiled(view);
	view_apply_region_geometry(view);
}

void
view_move_to_output(struct view *view, struct output *output)
{
	assert(view);

	view_set_output(view, output);
	if (view_is_floating(view)) {
		struct wlr_box output_area = output_usable_area_in_layout_coords(output);
		view->pending.x = output_area.x;
		view->pending.y = output_area.y;
		view_place_by_policy(view,
				/* allow_cursor */ false, rc.placement_policy);
	} else if (view->fullscreen) {
		view_apply_fullscreen_geometry(view);
	} else if (view->maximized != VIEW_AXIS_NONE) {
		view_apply_maximized_geometry(view);
	} else if (view->tiled) {
		view_apply_tiled_geometry(view);
	} else if (view->tiled_region) {
		struct region *region = regions_from_name(view->tiled_region->name, output);
		view_snap_to_region(view, region);
	}
}

static void
for_each_subview(struct view *view, void (*action)(struct view *))
{
	struct wl_array subviews;
	struct view **subview;

	wl_array_init(&subviews);
	view_append_children(view, &subviews);
	wl_array_for_each(subview, &subviews) {
		action(*subview);
	}
	wl_array_release(&subviews);
}

static void
move_to_front(struct view *view)
{
	wl_list_remove(&view->link);
	wl_list_insert(&server.views, &view->link);
	wlr_scene_node_raise_to_top(&view->scene_tree->node);
}

static void
move_to_back(struct view *view)
{
	wl_list_remove(&view->link);
	wl_list_append(&server.views, &view->link);
	wlr_scene_node_lower_to_bottom(&view->scene_tree->node);
}

/*
 * In the view_move_to_{front,back} functions, a modal dialog is always
 * shown above its parent window, and the two always move together, so
 * other windows cannot come between them.
 * This is consistent with GTK3/Qt5 applications on mutter and openbox.
 */
void
view_move_to_front(struct view *view)
{
	assert(view);
	assert(!wl_list_empty(&server.views));

	/*
	 * Check whether the view is already in front, or is the root
	 * parent of the view in front (in which case we don't want to
	 * raise it in front of its sub-view).
	 */
	struct view *front = wl_container_of(server.views.next, front, link);
	if (view == front || view == view_get_root(front)) {
		return;
	}

	struct view *root = view_get_root(view);
	assert(root);

	move_to_front(root);
	for_each_subview(root, move_to_front);
	/* make sure view is in front of other sub-views */
	if (view != root) {
		move_to_front(view);
	}

#if HAVE_XWAYLAND
	/*
	 * view_move_to_front() is typically called on each mouse press
	 * via Raise action. This means we are restacking windows just
	 * about at the same time we send the mouse press input to the
	 * X server, and creates a race where the mouse press could go
	 * to an incorrect X window depending on timing. To mitigate the
	 * race, perform an explicit flush after restacking.
	 */
	if (view->type == LAB_XWAYLAND_VIEW) {
		xwayland_flush();
	}
#endif
	cursor_update_focus();
	desktop_update_top_layer_visibility();
}

void
view_move_to_back(struct view *view)
{
	assert(view);
	struct view *root = view_get_root(view);
	assert(root);

	for_each_subview(root, move_to_back);
	move_to_back(root);

	cursor_update_focus();
	desktop_update_top_layer_visibility();
}

bool
view_is_modal_dialog(struct view *view)
{
	assert(view);
	assert(view->impl->is_modal_dialog);
	return view->impl->is_modal_dialog(view);
}

struct view *
view_get_modal_dialog(struct view *view)
{
	assert(view);
	/* check view itself first */
	if (view_is_modal_dialog(view)) {
		return view;
	}

	/* check sibling views */
	struct view *dialog = NULL;
	struct view *root = view_get_root(view);
	struct wl_array children;
	struct view **child;

	wl_array_init(&children);
	view_append_children(root, &children);
	wl_array_for_each(child, &children) {
		if (view_is_modal_dialog(*child)) {
			dialog = *child;
			break;
		}
	}
	wl_array_release(&children);
	return dialog;
}

bool
view_has_strut_partial(struct view *view)
{
	assert(view);
	return view->impl->has_strut_partial &&
		view->impl->has_strut_partial(view);
}

void
view_set_title(struct view *view, const char *title)
{
	assert(view);
	if (!title) {
		title = "";
	}

	if (!strcmp(view->title, title)) {
		return;
	}
	xstrdup_replace(view->title, title);

	ssd_update_title(view->ssd);
	wl_signal_emit_mutable(&view->events.new_title, NULL);
}

void
view_set_app_id(struct view *view, const char *app_id)
{
	assert(view);
	if (!app_id) {
		app_id = "";
	}

	if (!strcmp(view->app_id, app_id)) {
		return;
	}
	xstrdup_replace(view->app_id, app_id);

	wl_signal_emit_mutable(&view->events.new_app_id, NULL);
}

void
view_reload_ssd(struct view *view)
{
	assert(view);
	if (view->ssd_mode && !view->fullscreen) {
		undecorate(view);
		decorate(view);
	}
}

void
view_toggle_keybinds(struct view *view)
{
	assert(view);
	view->inhibits_keybinds = !view->inhibits_keybinds;

	if (view->ssd_mode) {
		ssd_enable_keybind_inhibit_indicator(view->ssd,
			view->inhibits_keybinds);
	}
}

bool
view_inhibits_actions(struct view *view, struct wl_list *actions)
{
	return view && server.active_view == view && view->inhibits_keybinds &&
		!actions_contain_toggle_keybinds(actions);
}

void
mappable_connect(struct mappable *mappable, struct wlr_surface *surface,
		wl_notify_func_t notify_map, wl_notify_func_t notify_unmap)
{
	assert(mappable);
	assert(!mappable->connected);
	mappable->map.notify = notify_map;
	wl_signal_add(&surface->events.map, &mappable->map);
	mappable->unmap.notify = notify_unmap;
	wl_signal_add(&surface->events.unmap, &mappable->unmap);
	mappable->connected = true;
}

void
mappable_disconnect(struct mappable *mappable)
{
	assert(mappable);
	assert(mappable->connected);
	wl_list_remove(&mappable->map.link);
	wl_list_remove(&mappable->unmap.link);
	mappable->connected = false;
}

/* Used in both (un)map and (un)minimize */
void
view_update_visibility(struct view *view)
{
	bool visible = view->mapped && !view->minimized;
	if (visible == view->scene_tree->node.enabled) {
		return;
	}

	wlr_scene_node_set_enabled(&view->scene_tree->node, visible);

	/*
	 * Show top layer when a fullscreen view is hidden.
	 * Hide it if a fullscreen view is shown (or uncovered).
	 */
	desktop_update_top_layer_visibility();

	/*
	 * We may need to disable adaptive sync if view was fullscreen.
	 *
	 * FIXME: this logic doesn't account for multiple fullscreen
	 * views. It should probably be combined with the existing
	 * logic in desktop_update_top_layer_visibility().
	 */
	if (view->fullscreen && !visible) {
		output_set_has_fullscreen_view(view->output, false);
	}

	/* Update usable area to account for XWayland "struts" (panels) */
	if (view_has_strut_partial(view)) {
		output_update_all_usable_areas(false);
	}

	/* View might have been unmapped/minimized during move/resize */
	if (!visible) {
		interactive_cancel(view);
	}
}

void
view_set_shade(struct view *view, bool shaded)
{
	assert(view);

	if (view->shaded == shaded) {
		return;
	}

	/* Views without a title-bar or SSD cannot be shaded */
	if (shaded && (!view->ssd || !view_titlebar_visible(view))) {
		return;
	}

	/* If this window is being resized, cancel the resize when shading */
	if (shaded && server.input_mode == LAB_INPUT_STATE_RESIZE) {
		interactive_cancel(view);
	}

	view->shaded = shaded;
	ssd_enable_shade(view->ssd, view->shaded);
	/*
	 * An unmapped view may not have a content tree. When the view
	 * is mapped again, the new content tree will be hidden by the
	 * map handler, if the view is still shaded at that point.
	 */
	if (view->content_tree) {
		wlr_scene_node_set_enabled(&view->content_tree->node,
			!view->shaded);
	}
}

void
view_set_icon(struct view *view, const char *icon_name, struct wl_array *buffers)
{
	/* Update icon name */
	zfree(view->icon.name);
	if (icon_name) {
		view->icon.name = xstrdup(icon_name);
	}

	/* Update icon images */
	struct lab_data_buffer **buffer;
	wl_array_for_each(buffer, &view->icon.buffers) {
		wlr_buffer_drop(&(*buffer)->base);
	}
	wl_array_release(&view->icon.buffers);
	wl_array_init(&view->icon.buffers);
	if (buffers) {
		wl_array_copy(&view->icon.buffers, buffers);
	}

	wl_signal_emit_mutable(&view->events.set_icon, NULL);
}

void
view_init(struct view *view)
{
	assert(view);

	wl_signal_init(&view->events.new_app_id);
	wl_signal_init(&view->events.new_title);
	wl_signal_init(&view->events.new_outputs);
	wl_signal_init(&view->events.maximized);
	wl_signal_init(&view->events.minimized);
	wl_signal_init(&view->events.fullscreened);
	wl_signal_init(&view->events.activated);
	wl_signal_init(&view->events.always_on_top);
	wl_signal_init(&view->events.set_icon);
	wl_signal_init(&view->events.destroy);

	view->title = xstrdup("");
	view->app_id = xstrdup("");

	view->capture.scene = wlr_scene_create();
	view->capture.scene->restack_xwayland_surfaces = false;
	wl_list_init(&view->capture.on_capture_source_destroy.link);
}

void
view_destroy(struct view *view)
{
	assert(view);

	wl_signal_emit_mutable(&view->events.destroy, NULL);
	if (view->close_snapshot) {
		wlr_buffer_drop(&view->close_snapshot->base);
		view->close_snapshot = NULL;
	}
	snap_constraints_invalidate(view);

	if (view->mappable.connected) {
		mappable_disconnect(&view->mappable);
	}

	wl_list_remove(&view->request_move.link);
	wl_list_remove(&view->request_resize.link);
	wl_list_remove(&view->request_minimize.link);
	wl_list_remove(&view->request_maximize.link);
	wl_list_remove(&view->request_fullscreen.link);
	wl_list_remove(&view->set_title.link);
	wl_list_remove(&view->destroy.link);
	wl_list_remove(&view->capture.on_capture_source_destroy.link);

	wlr_scene_node_destroy(&view->capture.scene->tree.node);

	if (view->foreign_toplevel) {
		foreign_toplevel_destroy(view->foreign_toplevel);
		view->foreign_toplevel = NULL;
	}

	/*
	 * This check is (in theory) redundant since interactive_cancel()
	 * is called at unmap. Leaving it here just to be sure.
	 */
	if (server.grabbed_view == view) {
		interactive_cancel(view);
	}

	if (server.active_view == view) {
		server.active_view = NULL;
	}

	if (server.pending_auto_raise_view == view) {
		desktop_cancel_pending_auto_raise();
	}

	if (server.session_lock_manager->last_active_view == view) {
		server.session_lock_manager->last_active_view = NULL;
	}

	if (view->tiled_region_evacuate) {
		zfree(view->tiled_region_evacuate);
	}

	/* TODO: call this on map/unmap instead */
	cycle_reinitialize();

	undecorate(view);

	clear_last_placement(view);
	view_set_icon(view, NULL, NULL);
	menu_on_view_destroy(view);

	/*
	 * Destroy the view's scene tree. View methods assume this is non-NULL,
	 * so we should avoid any calls to those between this and freeing the
	 * view.
	 */
	if (view->scene_tree) {
		wlr_scene_node_destroy(&view->scene_tree->node);
		view->scene_tree = NULL;
	}

	assert(wl_list_empty(&view->events.new_app_id.listener_list));
	assert(wl_list_empty(&view->events.new_title.listener_list));
	assert(wl_list_empty(&view->events.new_outputs.listener_list));
	assert(wl_list_empty(&view->events.maximized.listener_list));
	assert(wl_list_empty(&view->events.minimized.listener_list));
	assert(wl_list_empty(&view->events.fullscreened.listener_list));
	assert(wl_list_empty(&view->events.activated.listener_list));
	assert(wl_list_empty(&view->events.always_on_top.listener_list));
	assert(wl_list_empty(&view->events.set_icon.listener_list));
	assert(wl_list_empty(&view->events.destroy.listener_list));

	zfree(view->title);
	zfree(view->app_id);

	/* Remove view from server.views */
	wl_list_remove(&view->link);
	free(view);

	cursor_update_focus();
}
