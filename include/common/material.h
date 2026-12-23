/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LABWC_MATERIAL_H
#define LABWC_MATERIAL_H

#include <stdbool.h>

/*
 * Material-3-style harmonious color schemes generated from a seed
 * color (e.g. dominant color of the wallpaper or of an app window).
 * Original implementation using OKLCH tonal palettes: palettes keep
 * the seed hue with fixed chromas, roles pick tones by light/dark
 * scheme. Colors are plain sRGB triples in [0,1].
 */
struct material_scheme {
	float primary[3], on_primary[3];
	float primary_container[3], on_primary_container[3];
	float secondary_container[3], on_secondary_container[3];
	float tertiary_container[3], on_tertiary_container[3];
	float surface[3], on_surface[3];
	float surface_container[3];
	float surface_variant[3], on_surface_variant[3];
	float outline[3], outline_variant[3];
	float separator[3]; /* between container and outline lightness */
};

/* seed_rgb: sRGB floats in [0,1] */
void material_scheme_from_seed(const float seed_rgb[3], bool dark,
	struct material_scheme *out);

/* Extract dominant seed color from an image file (PNG via img-png).
 * Returns false when the file cannot be loaded. */
bool material_seed_from_image(const char *path, float seed_rgb[3]);

#endif /* LABWC_MATERIAL_H */
