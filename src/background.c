// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include "background.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <malloc.h>
#include <wlr/types/wlr_output_layout.h>
#include "scene.h"
#include "buffer.h"
#include <wlr/util/log.h>
#include "common/list.h"
#include "common/mem.h"
#include "common/scene-helpers.h"
#include "common/string-helpers.h"
#include "config/rcxml.h"
#include "img/img.h"
#include "labwc.h"
#include "node.h"
#include "output.h"

char *
background_image_path(void)
{
	const char *path = rc.background_image;
	if (path && *path) {
		if (path[0] == '~' && path[1] == '/') {
			const char *home = getenv("HOME");
			if (home) {
				return strdup_printf("%s/%s", home, path + 2);
			}
			return NULL;
		}
		return xstrdup(path);
	}
	const char *xdg = getenv("XDG_CONFIG_HOME");
	if (xdg && *xdg) {
		return strdup_printf("%s/background", xdg);
	}
	const char *home = getenv("HOME");
	if (home && *home) {
		return strdup_printf("%s/.config/background", home);
	}
	return NULL;
}

static struct lab_img *
load_wallpaper(const char *path)
{
	struct lab_img *img = lab_img_load(LAB_IMG_PNG, path, NULL);
	if (!img) {
		img = lab_img_load(LAB_IMG_XPM, path, NULL);
	}
#if HAVE_RSVG
	if (!img) {
		img = lab_img_load(LAB_IMG_SVG, path, NULL);
	}
#endif
	return img;
}

static void
output_box(struct output *output, struct wlr_box *box)
{
	wlr_output_layout_get_box(server.output_layout,
		output->wlr_output, box);
	if (box->width <= 0 || box->height <= 0) {
		/* Output not yet in layout (handle_new_output): use mode size */
		double scale = output->wlr_output->scale;
		if (scale <= 0) {
			scale = 1.0;
		}
		box->width = (int)lround(output->wlr_output->width / scale);
		box->height = (int)lround(output->wlr_output->height / scale);
		box->x = 0;
		box->y = 0;
	}
}

void
background_create(struct output *output)
{
	assert(output);
	if (output->background_tree) {
		return;
	}
	char *path = background_image_path();
	if (!path || access(path, R_OK) != 0) {
		zfree(path);
		return;
	}
	struct lab_img *img = load_wallpaper(path);
	zfree(path);
	if (!img) {
		wlr_log(WLR_INFO, "background: failed to load image");
		return;
	}

	struct wlr_box box;
	output_box(output, &box);

	output->background_tree =
		lab_wlr_scene_tree_create(&server.scene->tree);
	wlr_scene_node_set_position(&output->background_tree->node,
		box.x, box.y);
	node_descriptor_create(&output->background_tree->node,
		LAB_NODE_ROOT, /*view*/ NULL, /*data*/ NULL);
	/* Static wallpaper system: decode, render once at output
	 * size, drop the full-resolution source (retaining it in a
	 * scaled-buffer cache costs ~65MB for a 5504x3072 image).
	 * Reconfigure re-renders from the file at the new size. */
	{
		double scale = output->wlr_output->scale;
		if (scale <= 0) {
			scale = 1.0;
		}
		struct lab_data_buffer *buf = lab_img_render(img,
			box.width, box.height, scale);
		lab_img_destroy(img);
		if (!buf) {
			wlr_scene_node_destroy(&output->background_tree->node);
			output->background_tree = NULL;
			return;
		}
		/* Return the freed full-res decode pages to the OS so
		 * idle RSS reflects the output-sized render only. */
		malloc_trim(0);
		output->background_buffer = buf;
		struct wlr_scene_buffer *sb = lab_wlr_scene_buffer_create(
			output->background_tree, &buf->base);
		if (sb) {
			wlr_scene_buffer_set_dest_size(sb,
				box.width, box.height);
		}
	}
	wlr_scene_node_lower_to_bottom(&output->background_tree->node);
	wlr_log(WLR_INFO, "background: wallpaper shown on output");
}

void
background_destroy(struct output *output)
{
	if (!output) {
		return;
	}
	if (output->background_buffer) {
		wlr_buffer_drop(&output->background_buffer->base);
		output->background_buffer = NULL;
	}
	if (!output->background_tree) {
		return;
	}
	wlr_scene_node_destroy(&output->background_tree->node);
	output->background_tree = NULL;
}

void
background_reconfigure(void)
{
	struct output *output;
	wl_list_for_each(output, &server.outputs, link) {
		background_destroy(output);
		background_create(output);
	}
}
