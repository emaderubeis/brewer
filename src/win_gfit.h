/* win_gfit.h — Gaussian fit window. */
#pragma once

typedef struct GfitWin GfitWin;

void on_gfit_clicked(GtkButton *b, gpointer app);       /* open, and fit the selected region */
void draw_gfit(cairo_t *cr, Frame *f, int W, int H);    /* fitted ellipses on the image */
