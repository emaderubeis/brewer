/* contours.h — Contours: levels, marching squares, .ctr/.lev files, drawing. */
#pragma once

/* Parse "-3, 3, 5 10;20" → sorted unique non-zero levels. Returns count. */
int parse_levels(const char *s, double *out, int max);

void format_levels(const double *lv, int n, char *buf, size_t len);

Frame *contour_source(Frame *t);

double contour_sigma(Frame *t, Frame *s);

/* Marching squares on a regular sub-grid (stride `step`) of the source plane.
 * Output segments are in the displaying frame's pixel coords (cross-frame via ICRS). */
void march_level(const float *d, long w, long x0, long y0, long nx, long ny, long step,
        double L, SegBuf *out, const FITSImage *src, const FITSImage *tgt);

void contour_cache_free(ContourCache *cc);

GPtrArray *chain_segments(const SegBuf *b);

void on_cont_load_clicked(GtkButton *b, gpointer user_data);

void on_cont_save_clicked(GtkButton *b, gpointer user_data);

void draw_contours(cairo_t *cr, Frame *t, int W, int H);
