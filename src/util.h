/* util.h — Small helpers: alerts, strings, Pango layouts. */
#pragma once

extern const double kIntervalFrac[];

/* Esc / Ctrl+W closes auxiliary windows (header, export, tables, spectra) */
void add_close_keys(GtkWidget *win);

/* CFITSIO may not be built thread-safe; serialise every call through this lock. */
extern GMutex g_fits_lock;

void show_alert(GtkWindow *parent, const char *title, const char *detail);

void redraw_frames(AppState *app);

void redraw_all(AppState *app);

int cmp_float(const void *a, const void *b);

int cmp_double(const void *a, const void *b);

void str_lower(const char *src, char *dst, size_t n);

/* Compact flux formatting with sensible precision for mJy values */
void fmt_mjy(double v, char *buf, size_t n);

void fmt_angle_arcsec(double as, char *buf, size_t n);

PangoLayout *make_layout(cairo_t *cr, const char *font);

void text_at(cairo_t *cr, PangoLayout *lay, const char *text,
        double x, double y, double xalign, double yalign, int *ow, int *oh);

int frame_number(const AppState *app, const Frame *f);

bool frame_loaded(const Frame *f);
