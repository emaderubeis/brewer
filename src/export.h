/* export.h — Publication figures (PDF/PNG). */
#pragma once

double nice_125(double target);

PangoLayout *x_layout(cairo_t *cr, const ExportOpts *o, double size_pt);

void x_set(PangoLayout *l, const char *text, bool markup, double *w, double *h);

/* Draw text with its anchor at (x,y): xa/ya = 0 left/top, 0.5 centre, 1 right/bottom */
void x_text(cairo_t *cr, PangoLayout *l, const char *text, bool markup,
        double x, double y, double xa, double ya, double angle);

void on_export_fig_clicked(GtkButton *btn, gpointer u);

/* Coordinate grid with labels over the visible part of the image (screen) */
void draw_screen_grid(cairo_t *cr, Frame *f, int W, int H);
