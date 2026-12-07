/* util.c — Small helpers: alerts, strings, Pango layouts. */
#include "brewer.h"

const double kIntervalFrac[] = {0.999, 0.995, 0.99, 0.95};

/* Esc / Ctrl+W closes auxiliary windows (header, export, tables, spectra) */
void add_close_keys(GtkWidget *win) {
    GtkEventController *sc = gtk_shortcut_controller_new();
    gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(sc),
        gtk_shortcut_new(gtk_shortcut_trigger_parse_string("Escape|<Control>w"),
                         gtk_named_action_new("window.close")));
    gtk_widget_add_controller(win, sc);
}

/* CFITSIO may not be built thread-safe; serialise every call through this lock. */
GMutex g_fits_lock;

/* -------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------- */
void show_alert(GtkWindow *parent, const char *title, const char *detail) {
    GtkAlertDialog *dlg = gtk_alert_dialog_new("%s", title);
    if (detail) gtk_alert_dialog_set_detail(dlg, detail);
    gtk_alert_dialog_show(dlg, parent);
    g_object_unref(dlg);
}

void redraw_frames(AppState *app) {
    for (int i = 0; i < app->nframes; i++) gtk_widget_queue_draw(app->frames[app->order[i]].area);
}

void redraw_all(AppState *app) {
    redraw_frames(app);
    gtk_widget_queue_draw(app->colorbar);
}

int cmp_float(const void *a, const void *b) {
    float fa = *(const float *)a, fb = *(const float *)b;
    return (fa > fb) - (fa < fb);
}

int cmp_double(const void *a, const void *b) {
    double fa = *(const double *)a, fb = *(const double *)b;
    return (fa > fb) - (fa < fb);
}

void str_lower(const char *src, char *dst, size_t n) {
    size_t i = 0;
    for (; i + 1 < n && src[i]; i++) dst[i] = (char)tolower((unsigned char)src[i]);
    dst[i] = '\0';
}

/* Compact flux formatting with sensible precision for mJy values */
void fmt_mjy(double v, char *buf, size_t n) {
    double a = fabs(v);
    if (!isfinite(v)) snprintf(buf, n, "—");
    else if (a >= 1000.0) snprintf(buf, n, "%.1f", v);
    else if (a >= 10.0) snprintf(buf, n, "%.2f", v);
    else if (a >= 0.1) snprintf(buf, n, "%.3f", v);
    else snprintf(buf, n, "%.4f", v);
}

void fmt_angle_arcsec(double as, char *buf, size_t n) {
    if (as <= 0.0) snprintf(buf, n, "—");
    else if (as >= 3600.0) snprintf(buf, n, "%.3g°", as / 3600.0);
    else if (as >= 60.0) snprintf(buf, n, "%.3g′", as / 60.0);
    else snprintf(buf, n, "%.3g″", as);
}

PangoLayout *make_layout(cairo_t *cr, const char *font) {
    PangoLayout *l = pango_cairo_create_layout(cr);
    PangoFontDescription *fd = pango_font_description_from_string(font);
    pango_layout_set_font_description(l, fd);
    pango_font_description_free(fd);
    return l;
}

void text_at(cairo_t *cr, PangoLayout *lay, const char *text,
             double x, double y, double xalign, double yalign, int *ow, int *oh) {
    int w, h;
    pango_layout_set_text(lay, text, -1);
    pango_layout_get_pixel_size(lay, &w, &h);
    cairo_move_to(cr, x - w * xalign, y - h * yalign);
    pango_cairo_show_layout(cr, lay);
    if (ow) *ow = w;
    if (oh) *oh = h;
}

int frame_number(const AppState *app, const Frame *f) {
    for (int i = 0; i < app->nframes; i++)
        if (app->order[i] == f->slot) return i + 1;
    return 0;
}

bool frame_loaded(const Frame *f) { return f && f->in_use && f->img.width > 0; }

