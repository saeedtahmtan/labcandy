/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LABWC_BACKGROUND_H
#define LABWC_BACKGROUND_H

struct output;

/* Resolved wallpaper path (rc.xml or default), or NULL. Caller frees. */
char *background_image_path(void);

/*
 * Built-in wallpaper: draws rc.background_image (or
 * ~/.config/background (the file itself) when unset) as a full-output
 * image on the background layer. No external client needed.
 * Recreating on reconfigure picks up config/image changes.
 */
void background_create(struct output *output);
void background_destroy(struct output *output);
void background_reconfigure(void);


#endif /* LABWC_BACKGROUND_H */
