/* render.h — Screen <-> image transforms and the viewport renderer. */
#pragma once

void frame_dims(const Frame *f, int *W, int *H);

double base_scale_for(const Frame *f, double W, double H);

double view_scale(const Frame *f);

void image_to_screen(const Frame *f, double fx, double fy, double *sx, double *sy);

void screen_to_image(const Frame *f, double sx, double sy, double *fx, double *fy);

/* Make frame g show the same sky position at its centre, at the same angular
 * scale (arcsec per screen pixel), as frame f. Without WCS on both: pixel match. */
void sync_frame_from(Frame *g, Frame *f);

void sync_views_from(AppState *app, Frame *f);

/* Zoom to a new factor keeping the image point under (sx, sy) fixed */
void zoom_to(Frame *f, double new_zoom, double sx, double sy);

void render_view(Frame *f, int W, int H);
