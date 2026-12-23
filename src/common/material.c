// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include "common/material.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <cairo.h>
#include "buffer.h"
#include "common/macros.h"
#include "common/mem.h"
#include "img/img-png.h"

struct oklch {
	float l, c, h; /* h in degrees */
};

static float
srgb_to_linear(float c)
{
	return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

static float
linear_to_srgb(float c)
{
	return c <= 0.0031308f ? 12.92f * c
		: 1.055f * powf(MAX(c, 0.0f), 1.0f / 2.4f) - 0.055f;
}

static struct oklch
rgb_to_oklch(const float rgb[3])
{
	float r = srgb_to_linear(rgb[0]);
	float g = srgb_to_linear(rgb[1]);
	float b = srgb_to_linear(rgb[2]);
	float l = 0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b;
	float m = 0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b;
	float s = 0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b;
	l = cbrtf(l); m = cbrtf(m); s = cbrtf(s);
	struct oklch out;
	out.l = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
	float a = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
	float b2 = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
	out.c = hypotf(a, b2);
	out.h = atan2f(b2, a) * 57.295779513f;
	if (out.h < 0) out.h += 360.0f;
	return out;
}

/* Returns false when out of sRGB gamut */
static bool
oklch_to_rgb_raw(float l, float c, float h_deg, float rgb[3])
{
	float hr = h_deg * 0.017453292519943295f;
	float a = c * cosf(hr), b = c * sinf(hr);
	float l_ = l + 0.3963377774f * a + 0.2158037573f * b;
	float m_ = l - 0.1055613458f * a - 0.0638541728f * b;
	float s_ = l - 0.0894841775f * a - 1.2914855480f * b;
	float l3 = l_ * l_ * l_, m3 = m_ * m_ * m_, s3 = s_ * s_ * s_;
	float lr = 4.0767416621f * l3 - 3.3077115913f * m3 + 0.2309699292f * s3;
	float lg = -1.2684380046f * l3 + 2.6097574011f * m3 - 0.3413193965f * s3;
	float lb = -0.0041960863f * l3 - 0.7034186147f * m3 + 1.7076147010f * s3;
	if (lr < -0.001f || lr > 1.001f || lg < -0.001f || lg > 1.001f
			|| lb < -0.001f || lb > 1.001f) {
		return false;
	}
	rgb[0] = linear_to_srgb(MIN(MAX(lr, 0.0f), 1.0f));
	rgb[1] = linear_to_srgb(MIN(MAX(lg, 0.0f), 1.0f));
	rgb[2] = linear_to_srgb(MIN(MAX(lb, 0.0f), 1.0f));
	return true;
}

static void
tone_rgb(float hue, float chroma, float tone, float rgb[3])
{
	float l = tone / 100.0f;
	float c = chroma;
	for (int i = 0; i < 16; i++) {
		if (oklch_to_rgb_raw(l, c, hue, rgb)) {
			return;
		}
		c *= 0.85f;
	}
	rgb[0] = rgb[1] = rgb[2] = l; /* fallback: neutral gray */
}

void
material_scheme_from_seed(const float seed_rgb[3], bool dark,
	struct material_scheme *out)
{
	struct oklch seed = rgb_to_oklch(seed_rgb);
	float h = seed.c > 0.004f ? seed.h : 250.0f; /* achromatic: default blue-gray hue */
	float sc = seed.c;
	/* Tonal-spot style palettes (own chroma values in OKLCH space) */
	float primary_c = MIN(sc > 0.02f ? sc : 0.10f, 0.135f);
	float secondary_c = MIN(primary_c * 0.45f, 0.055f);
	float tertiary_c = MIN(primary_c * 0.65f, 0.08f);
	float neutral_c = MIN(sc * 0.5f, 0.05f);
	float variant_c = MIN(sc * 0.65f, 0.07f);
	float tertiary_h = fmodf(h + 60.0f, 360.0f);
	/* Text near-neutral; outlines carry a moderate seed tint so
	 * borders read as their own color, not as more text. Capped
	 * well below variant chroma to avoid orange/red borders. */
	float text_c = neutral_c * 0.5f;
	float outline_c = MIN(neutral_c * 1.2f, 0.04f);

	/* Material 3 baseline role tones */
	if (!dark) {
		tone_rgb(h, primary_c, 40, out->primary);
		tone_rgb(h, primary_c, 100, out->on_primary);
		tone_rgb(h, primary_c, 90, out->primary_container);
		tone_rgb(h, primary_c, 10, out->on_primary_container);
		tone_rgb(h, secondary_c, 90, out->secondary_container);
		tone_rgb(h, primary_c, 10, out->on_secondary_container);
		tone_rgb(tertiary_h, tertiary_c, 90, out->tertiary_container);
		tone_rgb(tertiary_h, tertiary_c, 10, out->on_tertiary_container);
		tone_rgb(h, neutral_c, 98, out->surface);
		tone_rgb(h, neutral_c, 92, out->surface_container);
		tone_rgb(h, text_c, 10, out->on_surface);
		tone_rgb(h, variant_c, 90, out->surface_variant);
		tone_rgb(h, variant_c, 30, out->on_surface_variant);
		tone_rgb(h, outline_c, 55, out->outline);
		tone_rgb(h, outline_c, 74, out->separator);
		tone_rgb(h, outline_c, 74, out->outline_variant);
	} else {
		tone_rgb(h, primary_c, 80, out->primary);
		tone_rgb(h, primary_c, 20, out->on_primary);
		tone_rgb(h, primary_c, 30, out->primary_container);
		tone_rgb(h, primary_c, 90, out->on_primary_container);
		tone_rgb(h, secondary_c, 30, out->secondary_container);
		tone_rgb(h, primary_c, 90, out->on_secondary_container);
		tone_rgb(tertiary_h, tertiary_c, 30, out->tertiary_container);
		tone_rgb(tertiary_h, tertiary_c, 90, out->on_tertiary_container);
		tone_rgb(h, neutral_c, 6, out->surface);
		tone_rgb(h, neutral_c, 12, out->surface_container);
		tone_rgb(h, text_c, 90, out->on_surface);
		tone_rgb(h, variant_c, 30, out->surface_variant);
		tone_rgb(h, variant_c, 80, out->on_surface_variant);
		tone_rgb(h, outline_c, 20, out->outline);
		tone_rgb(h, outline_c, 26, out->separator);
		tone_rgb(h, outline_c, 15, out->outline_variant);
	}
}

bool
material_seed_from_image(const char *path, float seed_rgb[3])
{
	struct lab_data_buffer *img = img_png_load(path);
	if (!img) {
		return false;
	}
	int w = img->logical_width, h = img->logical_height;
	const uint8_t *data = img->data;
	int stride = img->stride;
	if (!data || w <= 0 || h <= 0) {
		wlr_buffer_drop(&img->base);
		return false;
	}
	uint32_t count[64] = { 0 };
	uint32_t sum[64][3] = { 0 };
	int total = w * h;
	int samples = MIN(total, 8192);
	uint32_t rng = 2166136261u;
	for (int i = 0; i < samples; i++) {
		rng = rng * 1664525u + 1013904223u;
		int idx = (int)((rng >> 8) % (uint32_t)total);
		int x = idx % w, y = idx / w;
		const uint8_t *px = data + y * stride + x * 4; /* BGRA premult */
		int r = px[2], g = px[1], b = px[0];
		int bin = ((r >> 6) << 4) | ((g >> 6) << 2) | (b >> 6);
		count[bin]++;
		sum[bin][0] += r; sum[bin][1] += g; sum[bin][2] += b;
	}
	wlr_buffer_drop(&img->base);
	int best = -1;
	double best_score = -1;
	for (int i = 0; i < 64; i++) {
		if (!count[i]) {
			continue;
		}
		float r = (float)sum[i][0] / count[i];
		float g = (float)sum[i][1] / count[i];
		float b = (float)sum[i][2] / count[i];
		float mx = MAX(MAX(r, g), b), mn = MIN(MIN(r, g), b);
		double chroma = (mx - mn) / 255.0;
		double lum = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0;
		double midtone = 1.0 - fabs(lum - 0.5);
		double score = (double)count[i] * chroma * midtone;
		if (score > best_score) {
			best_score = score;
			best = i;
		}
	}
	if (best < 0 || count[best] == 0) {
		return false;
	}
	seed_rgb[0] = (float)sum[best][0] / count[best] / 255.0f;
	seed_rgb[1] = (float)sum[best][1] / count[best] / 255.0f;
	seed_rgb[2] = (float)sum[best][2] / count[best] / 255.0f;
	return true;
}
