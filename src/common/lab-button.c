// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include "common/lab-button.h"
#include "scene.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "common/font.h"
#include "common/graphic-helpers.h"
#include "common/list.h"
#include "common/mem.h"
#include "common/scene-helpers.h"
#include "common/string-helpers.h"
#include "img/img.h"
#include "scaled-buffer/scaled-font-buffer.h"
#include "scaled-buffer/scaled-icon-buffer.h"
#include "scaled-buffer/scaled-img-buffer.h"
#include "view.h"

static char *
find_icon_file(const char *name)
{
	if (!name || !*name) {
		return NULL;
	}
	if (name[0] == '/') {
		return access(name, R_OK) == 0 ? xstrdup(name) : NULL;
	}
	const char *xdg = getenv("XDG_DATA_HOME");
	const char *home = getenv("HOME");
	char *candidates[32];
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
		for (size_t si = 0; si < sizeof(sizes) / sizeof(sizes[0]) && n < 32; si++) {
			candidates[n++] = strdup_printf("%s/%s/%s/apps/%s.png",
				bases[b], subs[b], sizes[si], name);
		}
	}
	if (n < 32) candidates[n++] = strdup_printf("/usr/share/pixmaps/%s.png", name);
	if (n < 32) candidates[n++] = strdup_printf("/usr/share/pixmaps/%s.xpm", name);
	if (xdg && *xdg && n < 32) {
		candidates[n++] = strdup_printf("%s/icons/hicolor/scalable/apps/%s.svg", xdg, name);
	}
	if (home && *home && n < 32) {
		candidates[n++] = strdup_printf("%s/.icons/hicolor/scalable/apps/%s.svg", home, name);
	}
	if (n < 32) candidates[n++] = strdup_printf("/usr/share/icons/hicolor/scalable/apps/%s.svg", name);
	if (n < 32) candidates[n++] = strdup_printf("/usr/share/pixmaps/%s.svg", name);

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
load_icon_by_ext(const char *path)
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
button_state_tree(const struct lab_button_opts *o, const float *bg,
	const float *text, struct wlr_scene_tree *tree)
{
	create_rounded_rect_bg(tree, o->width, o->height,
		(float *)bg, o->radius, false, o->corner_mask);

	int icon_size = o->icon_size > 0 ? o->icon_size
		: MAX(o->height - 2 * o->padding_x, 0);
	int icon_width = 0;

	if (o->icon_view) {
#if HAVE_LIBSFDO
		struct scaled_icon_buffer *icon_buffer =
			scaled_icon_buffer_create(tree, icon_size, icon_size);
		scaled_icon_buffer_set_view(icon_buffer, o->icon_view);
		icon_width = o->padding_x + icon_size;
		wlr_scene_node_set_position(&icon_buffer->scene_buffer->node,
			o->padding_x, (o->height - icon_size) / 2);
#endif
	} else if (o->icon) {
		char *path = find_icon_file(o->icon);
		struct lab_img *img = path ? load_icon_by_ext(path) : NULL;
		zfree(path);
		if (img) {
			struct scaled_img_buffer *icon_buffer =
				scaled_img_buffer_create(tree, img,
					icon_size, icon_size);
			lab_img_destroy(img);
			icon_width = o->padding_x + icon_size;
			wlr_scene_node_set_position(
				&icon_buffer->scene_buffer->node,
				o->padding_x, (o->height - icon_size) / 2);
		}
#if HAVE_LIBSFDO
		else {
			struct scaled_icon_buffer *icon_buffer =
				scaled_icon_buffer_create(tree, icon_size, icon_size);
			scaled_icon_buffer_set_icon_name(icon_buffer, o->icon);
			icon_width = o->padding_x + icon_size;
			wlr_scene_node_set_position(
				&icon_buffer->scene_buffer->node,
				o->padding_x, (o->height - icon_size) / 2);
		}
#endif
	}

	int arrow_width = o->arrow ? font_width(o->font, o->arrow) : 0;
	int label_max = o->width - 2 * o->padding_x - icon_width
		- (o->arrow ? arrow_width + o->padding_x : 0);
	if (label_max <= 0) {
		return;
	}
	struct scaled_font_buffer *label_buffer =
		scaled_font_buffer_create(tree);
	assert(label_buffer);
	scaled_font_buffer_update_markup(label_buffer, o->label,
		label_max, o->font, text, bg, o->markup);
	int lx = o->padding_x + icon_width;
	int ly = (o->height - label_buffer->height) / 2;
	wlr_scene_node_set_position(&label_buffer->scene_buffer->node, lx, ly);

	if (o->arrow) {
		struct scaled_font_buffer *arrow_buffer =
			scaled_font_buffer_create(tree);
		assert(arrow_buffer);
		scaled_font_buffer_update(arrow_buffer, o->arrow, -1,
			o->font, text, bg);
		int ax = o->width - o->padding_x - arrow_width;
		int ay = (o->height - arrow_buffer->height) / 2;
		wlr_scene_node_set_position(
			&arrow_buffer->scene_buffer->node, ax, ay);
	}
}

struct lab_button *
lab_button_create(const struct lab_button_opts *opts)
{
	assert(opts && opts->parent && opts->label && opts->font);
	struct lab_button *button = znew(*button);
	button->label = xstrdup(opts->label);
	button->icon = opts->icon ? xstrdup(opts->icon) : NULL;

	button->normal_tree = lab_wlr_scene_tree_create(opts->parent);
	button_state_tree(opts, opts->bg, opts->text, button->normal_tree);

	button->active_tree = lab_wlr_scene_tree_create(opts->parent);
	button_state_tree(opts, opts->bg_active, opts->text_active,
		button->active_tree);
	wlr_scene_node_set_enabled(&button->active_tree->node, false);
	return button;
}

void
lab_button_set_active(struct lab_button *button, bool active)
{
	assert(button);
	wlr_scene_node_set_enabled(&button->normal_tree->node, !active);
	wlr_scene_node_set_enabled(&button->active_tree->node, active);
}

void
lab_button_destroy(struct lab_button *button)
{
	if (!button) {
		return;
	}
	zfree(button->label);
	zfree(button->icon);
	free(button);
}
