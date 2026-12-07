/* plot.h — Shared 2D plots: axes, figure files, save dialog. */
#pragma once

void plot_begin(Plot *P, cairo_t *cr, bool print, const GdkRGBA *fg);

void plot_end(Plot *P);

/* Centred message instead of a plot ("No data", …) */
void plot_message(Plot *P, double W, double H, const char *msg);

/* Widen an empty y range and add 6 % margins */
void plot_pad_y(double *ymin, double *ymax);

void plot_set_x(Plot *P, double xmin, double xmax, double min_step);

void plot_set_y_lin(Plot *P, double ymin, double ymax);

/* ly0..ly1 in log10 units: ticks at decades, or 1-2-5 / 1..9 for narrow ranges */
void plot_set_y_log(Plot *P, double ly0, double ly1);

/* Measure labels and place the plot box in W × H; false if there is no room */
bool plot_layout(Plot *P, double W, double H, const char *xlab, const char *ylab, const char *title);

double plot_px(const Plot *P, double v);

double plot_py(const Plot *P, double v);

void plot_clip(Plot *P);

void plot_unclip(Plot *P);

/* Dotted y = 0 line (linear axes crossing zero) */
void plot_zero_line(Plot *P);

/* Frame, ticks, tick labels, axis titles and (print) figure title */
void plot_axes(Plot *P);

/* name: suggested file name (with extension); near_file: start in that file's folder */
void plot_save_dialog(GtkWidget *win, GtkWidget *status, const char *title, const char *name,
        const char *near_file, PlotDrawFn draw, PlotCsvFn write_csv, void *data);
