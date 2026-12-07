/* plot.c — Shared 2D plots: axes, figure files, save dialog. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * Shared 2D plots (spectrum, radial profile, line profile): axes, ticks,
 * labels, figure files (PDF/PNG) and the Save dialog.
 *
 * Use: plot_begin → plot_set_x / plot_set_y_lin or plot_set_y_log → plot_layout
 *      → draw the data between plot_clip and plot_unclip (plot_px / plot_py)
 *      → plot_axes → plot_end.
 * ------------------------------------------------------------------------- */

static void fmt_axis_num(double v, double step, char *buf, size_t n) {
    int dec = step >= 1.0 ? 0 : (int)fmin(8, ceil(-log10(step) - 1e-9));
    if (fabs(v) < step * 1e-6) v = 0.0;
    char num[48];
    snprintf(num, sizeof(num), "%.*f", dec, v);
    snprintf(buf, n, "%s%s", num[0] == '-' ? "−" : "", num[0] == '-' ? num + 1 : num);
}

void plot_begin(Plot *P, cairo_t *cr, bool print, const GdkRGBA *fg) {
    memset(P, 0, sizeof(*P));
    P->cr = cr;
    P->print = print;
    P->fs = 9.0;
    P->fr = print ? 0 : fg->red; P->fg = print ? 0 : fg->green; P->fb = print ? 0 : fg->blue;
    if (print) {
        ExportOpts o;
        memset(&o, 0, sizeof(o));
        o.font_pt = P->fs;
        P->L = x_layout(cr, &o, P->fs);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_paint(cr);
    } else {
        P->L = make_layout(cr, "Sans 9");
    }
}

void plot_end(Plot *P) { if (P->L) g_object_unref(P->L); P->L = NULL; }

/* Centred message instead of a plot ("No data", …) */
void plot_message(Plot *P, double W, double H, const char *msg) {
    cairo_set_source_rgb(P->cr, P->fr, P->fg, P->fb);
    x_text(P->cr, P->L, msg, false, W / 2, H / 2, 0.5, 0.5, 0);
}

/* Widen an empty y range and add 6 % margins */
void plot_pad_y(double *ymin, double *ymax) {
    if (!(*ymax > *ymin)) { double d = fabs(*ymax) > 0 ? fabs(*ymax) * 0.1 : 1.0; *ymin -= d; *ymax += d; }
    double pad = 0.06 * (*ymax - *ymin);
    *ymin -= pad; *ymax += pad;
}

void plot_set_x(Plot *P, double xmin, double xmax, double min_step) {
    P->xmin = xmin; P->xmax = xmax;
    P->xstep = nice_125((xmax - xmin) / 6.0);
    if (P->xstep < min_step) P->xstep = min_step;
}

void plot_set_y_lin(Plot *P, double ymin, double ymax) {
    P->logy = false;
    P->Y0 = ymin; P->Y1 = ymax;
    P->ystep = nice_125((ymax - ymin) / 5.0);
    P->nyt = 0;
    for (double v = ceil(ymin / P->ystep - 1e-9) * P->ystep; v <= ymax + 1e-9 * P->ystep && P->nyt < 60; v += P->ystep)
        P->yt[P->nyt++] = v;
}

/* ly0..ly1 in log10 units: ticks at decades, or 1-2-5 / 1..9 for narrow ranges */
void plot_set_y_log(Plot *P, double ly0, double ly1) {
    P->logy = true;
    P->Y0 = ly0; P->Y1 = ly1;
    P->ystep = 1;
    P->nyt = 0;
    for (int e10 = (int)floor(ly0); e10 <= (int)ceil(ly1) && P->nyt < 60; e10++)
        for (int m = 1; m <= 9; m++) {
            if ((ly1 - ly0) > 2.5 && m != 1) continue;
            if ((ly1 - ly0) > 1.2 && m != 1 && m != 2 && m != 5) continue;
            double v = log10(m * pow(10.0, e10));
            if (v >= ly0 && v <= ly1 && P->nyt < 60) P->yt[P->nyt++] = v;
        }
}

static void plot_ytick_label(const Plot *P, int i, char *buf, size_t n) {
    if (P->logy) snprintf(buf, n, "%g", pow(10.0, P->yt[i]));
    else fmt_axis_num(P->yt[i], P->ystep, buf, n);
}

/* Measure labels and place the plot box in W × H; false if there is no room */
bool plot_layout(Plot *P, double W, double H, const char *xlab, const char *ylab, const char *title) {
    char lbl[64];
    double w, h, t_h = 0, title_h = 0, xlw = 0;
    P->xlab = xlab; P->ylab = ylab; P->title = title;
    P->ylw = 0; P->lab_h = 0;
    for (int i = 0; i < P->nyt; i++) {
        plot_ytick_label(P, i, lbl, sizeof(lbl));
        x_set(P->L, lbl, false, &w, &h);
        P->ylw = fmax(P->ylw, w); P->lab_h = fmax(P->lab_h, h);
    }
    for (double v = ceil(P->xmin / P->xstep - 1e-9) * P->xstep; v <= P->xmax + 1e-9 * P->xstep; v += P->xstep) {
        fmt_axis_num(v, P->xstep, lbl, sizeof(lbl));
        x_set(P->L, lbl, false, &w, &h);
        xlw = fmax(xlw, w);
    }
    x_set(P->L, xlab, true, NULL, &t_h);
    P->tick = 0.35 * P->fs; P->pad = 0.35 * P->fs;
    if (P->print) x_set(P->L, title, false, NULL, &title_h);
    double left = 0.5 * P->fs + t_h + P->pad + P->ylw + P->pad + P->tick;
    double bottom = P->tick + P->pad + P->lab_h + P->pad + t_h + 0.5 * P->fs;
    double top = P->print ? title_h + 0.8 * P->fs : 0.8 * P->fs;
    double right = fmax(1.2 * P->fs, 0.5 * xlw + 0.4 * P->fs);   /* room for the last tick label */
    P->px0 = left; P->py0 = top; P->pw = W - left - right; P->ph = H - top - bottom;
    return P->pw >= 30 && P->ph >= 30;
}

double plot_px(const Plot *P, double v) { return P->px0 + (v - P->xmin) / (P->xmax - P->xmin) * P->pw; }
double plot_py(const Plot *P, double v) {
    return P->py0 + P->ph - ((P->logy ? log10(v) : v) - P->Y0) / (P->Y1 - P->Y0) * P->ph;
}

void plot_clip(Plot *P) {
    cairo_save(P->cr);
    cairo_rectangle(P->cr, P->px0, P->py0, P->pw, P->ph);
    cairo_clip(P->cr);
}
void plot_unclip(Plot *P) { cairo_restore(P->cr); }

/* Dotted y = 0 line (linear axes crossing zero) */
void plot_zero_line(Plot *P) {
    if (P->logy || !(P->Y0 < 0 && P->Y1 > 0)) return;
    cairo_t *cr = P->cr;
    double d[] = {1.0, 2.0};
    cairo_set_dash(cr, d, 2, 0);
    cairo_set_source_rgba(cr, P->fr, P->fg, P->fb, 0.45);
    cairo_set_line_width(cr, 0.6);
    cairo_move_to(cr, P->px0, plot_py(P, 0)); cairo_line_to(cr, P->px0 + P->pw, plot_py(P, 0));
    cairo_stroke(cr);
    cairo_set_dash(cr, NULL, 0, 0);
}

/* Frame, ticks, tick labels, axis titles and (print) figure title */
void plot_axes(Plot *P) {
    cairo_t *cr = P->cr;
    PangoLayout *L = P->L;
    double px0 = P->px0, py0 = P->py0, pw = P->pw, ph = P->ph, tick = P->tick, pad = P->pad, w, h;
    char lbl[64];
    cairo_set_source_rgb(cr, P->fr, P->fg, P->fb);
    cairo_set_line_width(cr, 0.7);
    cairo_rectangle(cr, px0, py0, pw, ph);
    cairo_stroke(cr);
    cairo_set_line_width(cr, 0.6);
    double last = -1e9;
    for (double v = ceil(P->xmin / P->xstep - 1e-9) * P->xstep; v <= P->xmax + 1e-9 * P->xstep; v += P->xstep) {
        double X = plot_px(P, v);
        cairo_move_to(cr, X, py0 + ph); cairo_rel_line_to(cr, 0, tick);
        cairo_move_to(cr, X, py0); cairo_rel_line_to(cr, 0, -tick * 0.6);
        cairo_stroke(cr);
        fmt_axis_num(v, P->xstep, lbl, sizeof(lbl));
        x_set(L, lbl, false, &w, &h);
        if (X - w / 2 < last + 0.6 * P->fs) continue;          /* skip overlapping labels */
        x_text(cr, L, lbl, false, X, py0 + ph + tick + pad, 0.5, 0, 0);
        last = X + w / 2;
    }
    for (int i = 0; i < P->nyt; i++) {
        double Y = py0 + ph - (P->yt[i] - P->Y0) / (P->Y1 - P->Y0) * ph;
        cairo_move_to(cr, px0, Y); cairo_rel_line_to(cr, -tick, 0);
        cairo_move_to(cr, px0 + pw, Y); cairo_rel_line_to(cr, tick * 0.6, 0);
        cairo_stroke(cr);
        plot_ytick_label(P, i, lbl, sizeof(lbl));
        x_text(cr, L, lbl, false, px0 - tick - pad, Y, 1.0, 0.5, 0);
    }
    x_text(cr, L, P->xlab, true, px0 + pw / 2, py0 + ph + tick + pad + P->lab_h + pad, 0.5, 0, 0);
    x_text(cr, L, P->ylab, true, px0 - tick - pad - P->ylw - pad, py0 + ph / 2, 0.5, 1.0, -M_PI / 2);
    if (P->print) x_text(cr, L, P->title, false, px0, 0.4 * P->fs, 0, 0, 0);
}

/* Figure file: 12 × 8 cm, PDF (vector) or PNG (300 dpi). draw() paints the plot with print = true. */

static bool plot_write_figure(const char *path, bool png, PlotDrawFn draw, void *data, char *err, size_t n) {
    const double Wpt = 12.0 / 2.54 * 72.0, Hpt = 8.0 / 2.54 * 72.0, dpi = 300.0;
    cairo_surface_t *s = png ? cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)lround(Wpt * dpi / 72), (int)lround(Hpt * dpi / 72))
                             : cairo_pdf_surface_create(path, Wpt, Hpt);
    if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) {
        snprintf(err, n, "%s", cairo_status_to_string(cairo_surface_status(s)));
        cairo_surface_destroy(s);
        return false;
    }
    cairo_t *cr = cairo_create(s);
    if (png) cairo_scale(cr, dpi / 72, dpi / 72);
    draw(cr, data, Wpt, Hpt);
    cairo_destroy(cr);
    bool ok = true;
    if (png) {
        cairo_status_t st = cairo_surface_write_to_png(s, path);
        if (st) { snprintf(err, n, "%s", cairo_status_to_string(st)); ok = false; }
    } else {
        cairo_surface_finish(s);
        if (cairo_surface_status(s)) { snprintf(err, n, "%s", cairo_status_to_string(cairo_surface_status(s))); ok = false; }
    }
    cairo_surface_destroy(s);
    return ok;
}

/* Save dialog for a plot window. The file name decides the format: .csv → write_csv,
 * .png → PNG, anything else → PDF (".pdf" is added when missing). */

typedef struct {
    GtkWidget *win;                   /* weak: NULL once the plot window is closed */
    GtkWidget *status;                /* label for "Saved …" */
    void *data;
    PlotDrawFn draw;
    PlotCsvFn write_csv;
} PlotSave;

static void on_plot_save_finish(GObject *src, GAsyncResult *res, gpointer u) {
    PlotSave *ps = u;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, NULL);
    char *path = file ? g_file_get_path(file) : NULL;
    if (file) g_object_unref(file);
    if (path && ps->win) {
        char lower[PATH_MAX];
        str_lower(path, lower, sizeof(lower));
        size_t L = strlen(lower);
        bool is_csv = L > 4 && !strcmp(lower + L - 4, ".csv"), is_png = L > 4 && !strcmp(lower + L - 4, ".png"),
             is_pdf = L > 4 && !strcmp(lower + L - 4, ".pdf");
        char *final = (is_csv || is_png || is_pdf) ? g_strdup(path) : g_strconcat(path, ".pdf", NULL);
        char err[200] = "";
        if (is_csv) { if (!ps->write_csv(ps->data, final)) snprintf(err, sizeof(err), "Cannot write %s", final); }
        else plot_write_figure(final, is_png, ps->draw, ps->data, err, sizeof(err));
        if (err[0]) show_alert(GTK_WINDOW(ps->win), "Export failed", err);
        else {
            char *bn = g_path_get_basename(final), msg[300];
            snprintf(msg, sizeof(msg), "Saved %s", bn);
            gtk_label_set_text(GTK_LABEL(ps->status), msg);
            g_free(bn);
        }
        g_free(final);
    }
    g_free(path);
    if (ps->win) g_object_remove_weak_pointer(G_OBJECT(ps->win), (gpointer *)&ps->win);
    g_free(ps);
}

/* name: suggested file name (with extension); near_file: start in that file's folder */
void plot_save_dialog(GtkWidget *win, GtkWidget *status, const char *title, const char *name,
                      const char *near_file, PlotDrawFn draw, PlotCsvFn write_csv, void *data) {
    PlotSave *ps = g_new0(PlotSave, 1);
    ps->win = win; ps->status = status; ps->data = data; ps->draw = draw; ps->write_csv = write_csv;
    g_object_add_weak_pointer(G_OBJECT(win), (gpointer *)&ps->win);
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, title);
    gtk_file_dialog_set_initial_name(dlg, name);
    char *dir = g_path_get_dirname(near_file);
    GFile *gd = g_file_new_for_path(dir);
    gtk_file_dialog_set_initial_folder(dlg, gd);
    g_object_unref(gd);
    g_free(dir);
    gtk_file_dialog_save(dlg, GTK_WINDOW(win), NULL, on_plot_save_finish, ps);
    g_object_unref(dlg);
}

