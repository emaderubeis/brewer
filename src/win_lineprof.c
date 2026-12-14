/* win_lineprof.c — Line profile window (line regions). */
#include "brewer.h"

/* =========================================================================
 * Line regions: values along the line (current plane), NaN-aware
 * ========================================================================= */

#define LP_MAX_SAMPLES 20001

enum { LI_BILINEAR = 0, LI_NEAREST };
enum { LW_MEAN = 0, LW_MEDIAN, LW_MAX };

/* One sample of the image at (x, y) (0-based pixel coordinates). Nearest: the pixel containing the point.
 * Bilinear: weights over the finite neighbours, but NaN where the nearest pixel is NaN or off the image,
 * so blanked areas stay blank and edges do not bleed. */
static double line_sample(const Frame *f, double x, double y, int interp) {
    long w = f->img.width, h = f->img.height;
    long ix = lround(x), iy = lround(y);
    if (ix < 0 || iy < 0 || ix >= w || iy >= h) return NAN;
    double vn = f->data[(size_t)iy * w + ix];
    if (!isfinite(vn) || interp == LI_NEAREST) return vn;
    long x0 = (long)floor(x), y0 = (long)floor(y);
    double tx = x - x0, ty = y - y0, s = 0, ws = 0;
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 2; i++) {
            long xx = x0 + i, yy = y0 + j;
            if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
            double v = f->data[(size_t)yy * w + xx];
            if (!isfinite(v)) continue;
            double wt = (i ? tx : 1 - tx) * (j ? ty : 1 - ty);
            s += wt * v;
            ws += wt;
        }
    return ws > 1e-12 ? s / ws : vn;
}

static void line_profile(LineWin *p, const Frame *f, const DS9Region *r, int width, int acc, int interp) {
    double ax, ay, bx, by;
    line_ends(r, &ax, &ay, &bx, &by);
    double L = hypot(bx - ax, by - ay);
    int n = (int)ceil(L / 0.5) + 1;                    /* half-pixel spacing */
    if (n < 2) n = 2;
    if (n > LP_MAX_SAMPLES) n = LP_MAX_SAMPLES;
    p->d = g_renew(double, p->d, n);
    p->x = g_renew(double, p->x, n);
    p->y = g_renew(double, p->y, n);
    p->v = g_renew(double, p->v, n);
    p->cnt = g_renew(int, p->cnt, n);
    double ux = L > 0 ? (bx - ax) / L : 1, uy = L > 0 ? (by - ay) / L : 0;
    int m = width < 1 ? 1 : width;
    double *buf = g_new(double, m);
    p->nnan = 0;
    for (int i = 0; i < n; i++) {
        double t = (double)i / (n - 1);
        double x = ax + t * (bx - ax), y = ay + t * (by - ay);
        int k = 0;
        for (int j = 0; j < m; j++) {               /* 1-pixel steps across the line */
            double o = j - 0.5 * (m - 1);
            double v = line_sample(f, x - uy * o, y + ux * o, interp);
            if (isfinite(v)) buf[k++] = v;
        }
        double val = NAN;
        if (k > 0) {
            if (acc == LW_MAX) { val = buf[0]; for (int j = 1; j < k; j++) if (buf[j] > val) val = buf[j]; }
            else if (acc == LW_MEDIAN) {
                for (int a = 1; a < k; a++) {            /* insertion sort: k is small */
                    double c = buf[a]; int b = a - 1;
                    while (b >= 0 && buf[b] > c) { buf[b + 1] = buf[b]; b--; }
                    buf[b + 1] = c;
                }
                val = k % 2 ? buf[k / 2] : 0.5 * (buf[k / 2 - 1] + buf[k / 2]);
            } else { double s = 0; for (int j = 0; j < k; j++) s += buf[j]; val = s / k; }
        } else p->nnan++;
        p->d[i] = t * L; p->x[i] = x; p->y[i] = y; p->v[i] = val; p->cnt[i] = k;
    }
    g_free(buf);
    p->n = n;
    p->len_px = L;
    p->step_px = L / (n - 1);
}

void lprof_refresh(AppState *app) {
    LineWin *p = app->lprof;
    if (!p) return;
    Frame *f = app->cur;
    DS9Region *r = (f && f->data && f->selected_region >= 0 && f->selected_region < f->num_regions)
                   ? &f->regions[f->selected_region] : NULL;
    bool was = p->have;
    p->have = false;
    if (r && r->type == REG_LINE) {
        line_profile(p, f, r, gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(p->width_spin)),
                     (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(p->acc_dd)),
                     (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(p->interp_dd)));
        p->have = true;
        region_label(f, r, p->reg_name, sizeof(p->reg_name));
        snprintf(p->file, sizeof(p->file), "%s", f->img.filepath);
        stat_unit(&f->img, &p->ysc, p->unit, sizeof(p->unit));
        double ps = f->img.has_wcs ? pixel_scale_arcsec(&f->img) : 0;
        if (ps <= 0) { p->xsc = 1.0; snprintf(p->xunit, sizeof(p->xunit), "px"); }
        else if (p->len_px * ps > 600) { p->xsc = ps / 60.0; snprintf(p->xunit, sizeof(p->xunit), "arcmin"); }
        else { p->xsc = ps; snprintf(p->xunit, sizeof(p->xunit), "arcsec"); }
        p->chan[0] = 0;
        if (f->img.nslices > 1 && !f->img.is_rgb) {
            char spec[140];
            format_spectral(&f->img, f->shown_slice, spec, sizeof(spec));
            if (spec[0]) snprintf(p->chan, sizeof(p->chan), "%s", spec);
            else snprintf(p->chan, sizeof(p->chan), "channel %ld", f->shown_slice + 1);
        } else if (f->img.is_rgb) {
            snprintf(p->chan, sizeof(p->chan), "%s channel", kRgbNames[f->shown_slice]);
        }
        char title[120];
        snprintf(title, sizeof(title), "Line profile · %s", p->reg_name);
        gtk_window_set_title(GTK_WINDOW(p->win), title);
    }
    if (p->hover >= p->n || !p->have) p->hover = -1;
    if (was != p->have && app->lp_mark) { app->lp_mark = false; if (app->cur) gtk_widget_queue_draw(app->cur->area); }
    gtk_widget_queue_draw(p->area);
    char msg[400];
    if (!p->have) snprintf(msg, sizeof(msg), "Select a line region (╱ Line tool) to see the values along it.");
    else {
        char len[32];
        snprintf(len, sizeof(len), "%.4g %s", p->len_px * p->xsc, p->xunit);
        snprintf(msg, sizeof(msg), "%s · length %s · %d samples every %.2f px · %d without finite pixels (NaN)%s%s",
                 p->reg_name, len, p->n, p->step_px, p->nnan, p->chan[0] ? " · " : "", p->chan);
    }
    gtk_label_set_text(GTK_LABEL(p->status), msg);
}

static void lprof_plot(cairo_t *cr, LineWin *p, double W, double H, bool print, const GdkRGBA *fgc) {
    bool pts = gtk_check_button_get_active(GTK_CHECK_BUTTON(p->pts_check));
    Plot P;
    plot_begin(&P, cr, print, fgc);
    double ymin = INFINITY, ymax = -INFINITY;
    int nf = 0;
    for (int i = 0; p->have && i < p->n; i++)
        if (isfinite(p->v[i])) { double y = p->v[i] * p->ysc; ymin = fmin(ymin, y); ymax = fmax(ymax, y); nf++; }
    if (nf == 0) {
        plot_message(&P, W, H, p->have ? "No finite pixels along the line" : "Select a line region");
        plot_end(&P);
        return;
    }
    double xmin = 0, xmax = p->len_px * p->xsc;
    if (!(xmax > xmin)) xmax = xmin + 1;
    plot_pad_y(&ymin, &ymax);
    plot_set_x(&P, xmin, xmax, 0.0);
    plot_set_y_lin(&P, ymin, ymax);
    char ylab[200], xlab[96], title[400];
    char *uesc = g_markup_escape_text(p->unit, -1);
    snprintf(ylab, sizeof(ylab), "Value%s%s%s", uesc[0] ? " (" : "", uesc, uesc[0] ? ")" : "");
    g_free(uesc);
    snprintf(xlab, sizeof(xlab), "Distance along the line (%s)", p->xunit);
    char *bn = g_path_get_basename(p->file);
    snprintf(title, sizeof(title), "%s · %s%s%s", p->reg_name, bn, p->chan[0] ? " · " : "", p->chan);
    g_free(bn);
    if (!plot_layout(&P, W, H, xlab, ylab, title)) { plot_end(&P); return; }
    if (!print) { p->pl_x0 = P.px0; p->pl_w = P.pw; p->pl_xmin = P.xmin; p->pl_xmax = P.xmax; }
#define LPX(v) plot_px(&P, (v))
#define LPY(v) plot_py(&P, (v))
    plot_clip(&P);
    plot_zero_line(&P);
    if (!print && p->hover >= 0 && p->hover < p->n) {   /* hover cursor */
        cairo_set_source_rgba(cr, 0.95, 0.55, 0.1, 0.6);
        cairo_set_line_width(cr, 1.0);
        double X = LPX(p->d[p->hover] * p->xsc);
        cairo_move_to(cr, X, P.py0); cairo_line_to(cr, X, P.py0 + P.ph);
        cairo_stroke(cr);
    }
    const double lr = 0.16, lg = 0.42, lb = 0.85;
    cairo_set_source_rgb(cr, lr, lg, lb);
    cairo_set_line_width(cr, 1.2);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_new_path(cr);
    bool pen = false;
    for (int i = 0; i < p->n; i++) {             /* gaps at NaN samples */
        if (!isfinite(p->v[i])) { pen = false; continue; }
        double X = LPX(p->d[i] * p->xsc), Y = LPY(p->v[i] * p->ysc);
        if (pen) cairo_line_to(cr, X, Y); else cairo_move_to(cr, X, Y);
        pen = true;
    }
    cairo_stroke(cr);
    if (pts)
        for (int i = 0; i < p->n; i++) {
            if (!isfinite(p->v[i])) continue;
            cairo_new_path(cr);
            cairo_arc(cr, LPX(p->d[i] * p->xsc), LPY(p->v[i] * p->ysc), 1.6, 0, 2 * M_PI);
            cairo_fill(cr);
        }
    if (!print && p->hover >= 0 && p->hover < p->n && isfinite(p->v[p->hover])) {
        cairo_set_source_rgb(cr, 0.95, 0.55, 0.1);
        cairo_new_path(cr);
        cairo_arc(cr, LPX(p->d[p->hover] * p->xsc), LPY(p->v[p->hover] * p->ysc), 4.0, 0, 2 * M_PI);
        cairo_fill(cr);
    }
#undef LPX
#undef LPY
    plot_unclip(&P);
    plot_axes(&P);
    plot_end(&P);
}

static void on_lprof_draw(GtkDrawingArea *a, cairo_t *cr, int W, int H, gpointer u) {
    GdkRGBA fg;
    gtk_widget_get_color(GTK_WIDGET(a), &fg);
    lprof_plot(cr, u, W, H, false, &fg);
}

static void lprof_update_info(LineWin *p) {
    if (!p->have || p->hover < 0 || p->hover >= p->n) {
        gtk_label_set_text(GTK_LABEL(p->info), "Hover over the plot: the position is marked on the image.");
        return;
    }
    int i = p->hover;
    Frame *f = p->app->cur;
    char pos[160] = "", val[96], buf[400];
    double lon, lat;
    if (f && pix_to_world(&f->img, p->x[i], p->y[i], &lon, &lat)) {
        char a[48], b[48];
        if (f->img.is_galactic) { snprintf(a, sizeof(a), "l %.5f°", lon); snprintf(b, sizeof(b), "b %+.5f°", lat); }
        else format_sexagesimal(lon, lat, a, sizeof(a), b, sizeof(b));
        snprintf(pos, sizeof(pos), " · %s %s", a, b);
    }
    if (isfinite(p->v[i])) snprintf(val, sizeof(val), "%.6g %s (%d finite sample%s)", p->v[i] * p->ysc, p->unit,
                                    p->cnt[i], p->cnt[i] == 1 ? "" : "s");
    else snprintf(val, sizeof(val), "NaN / outside the image");
    snprintf(buf, sizeof(buf), "d = %.4g %s · pixel (%.2f, %.2f)%s\nvalue %s", p->d[i] * p->xsc, p->xunit,
             p->x[i] + 1.0, p->y[i] + 1.0, pos, val);
    gtk_label_set_text(GTK_LABEL(p->info), buf);
}

static void lprof_set_mark(LineWin *p, bool on) {
    AppState *app = p->app;
    bool want = on && p->have && p->hover >= 0 && p->hover < p->n;
    if (!want && !app->lp_mark) return;
    app->lp_mark = want;
    if (want) { app->lp_mx = p->x[p->hover]; app->lp_my = p->y[p->hover]; }
    if (app->cur) gtk_widget_queue_draw(app->cur->area);
}

static void on_lprof_motion(GtkEventControllerMotion *c, double x, double y, gpointer u) {
    (void)c; (void)y;
    LineWin *p = u;
    int old = p->hover;
    p->hover = -1;
    if (p->have && p->pl_w > 0 && p->n > 1) {
        double d = (p->pl_xmin + (x - p->pl_x0) / p->pl_w * (p->pl_xmax - p->pl_xmin)) / p->xsc;
        if (d >= -0.5 * p->step_px && d <= p->len_px + 0.5 * p->step_px) {
            int i = (int)lround(d / p->step_px);
            p->hover = i < 0 ? 0 : (i >= p->n ? p->n - 1 : i);
        }
    }
    if (p->hover != old) { lprof_update_info(p); gtk_widget_queue_draw(p->area); lprof_set_mark(p, true); }
}

static void on_lprof_leave(GtkEventControllerMotion *c, gpointer u) {
    (void)c;
    LineWin *p = u;
    p->hover = -1;
    lprof_update_info(p);
    gtk_widget_queue_draw(p->area);
    lprof_set_mark(p, false);
}

static void on_lprof_param(GObject *o, GParamSpec *ps, gpointer u) {
    (void)o; (void)ps;
    LineWin *p = u;
    lprof_refresh(p->app);
}
static void on_lprof_width(GtkSpinButton *s, gpointer u) {
    LineWin *p = u;
    gtk_widget_set_sensitive(p->acc_dd, gtk_spin_button_get_value_as_int(s) > 1);
    lprof_refresh(p->app);
}
static void on_lprof_check(GtkCheckButton *c, gpointer u) { (void)c; gtk_widget_queue_draw(((LineWin *)u)->area); }

static bool lprof_write_csv(LineWin *p, const char *path) {
    FILE *fp = g_fopen(path, "w");
    if (!fp) return false;
    Frame *f = p->app->cur;
    char *bn = g_path_get_basename(p->file);
    static const char *const acc[] = {"mean", "median", "maximum"};
    int width = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(p->width_spin));
    int interp = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(p->interp_dd));
    fprintf(fp, "# Brewer line profile\n# File: %s\n# Region: %s, length %.6g %s\n", bn, p->reg_name,
            p->len_px * p->xsc, p->xunit);
    if (p->chan[0]) fprintf(fp, "# Plane: %s\n", p->chan);
    fprintf(fp, "# Samples every %.4f px; %s interpolation (NaN where the nearest pixel is NaN)\n", p->step_px,
            interp == LI_NEAREST ? "nearest-pixel" : "bilinear");
    if (width > 1) fprintf(fp, "# Width %d px: %s of the finite samples across the line (1 px apart)\n", width,
                           acc[gtk_drop_down_get_selected(GTK_DROP_DOWN(p->acc_dd))]);
    fprintf(fp, "# Pixels are 1-based (FITS); distance in %s; values in %s\n", p->xunit, p->unit);
    bool sky = f && f->img.has_wcs;
    bool gal = sky && f->img.is_galactic;
    fprintf(fp, "Index,Distance,X_pix,Y_pix%s,Value,N_finite\n", sky ? (gal ? ",GLON_deg,GLAT_deg" : ",RA_deg,Dec_deg") : "");
    for (int i = 0; i < p->n; i++) {
        fprintf(fp, "%d,%.6g,%.4f,%.4f", i + 1, p->d[i] * p->xsc, p->x[i] + 1.0, p->y[i] + 1.0);
        if (sky) {
            double lon = NAN, lat = NAN;
            pix_to_world(&f->img, p->x[i], p->y[i], &lon, &lat);
            fprintf(fp, ",%.8f,%.8f", lon, lat);
        }
        if (isfinite(p->v[i])) fprintf(fp, ",%.7g,%d\n", p->v[i] * p->ysc, p->cnt[i]);
        else fprintf(fp, ",,0\n");
    }
    g_free(bn);
    bool ok = !ferror(fp);
    fclose(fp);
    return ok;
}

static void lprof_draw_print(cairo_t *cr, void *p, double W, double H) { lprof_plot(cr, p, W, H, true, NULL); }
static bool lprof_csv_cb(void *p, const char *path) { return lprof_write_csv(p, path); }

static void lprof_save_dialog(LineWin *p, const char *ext) {
    if (!p->have) return;
    char name[200];
    char stem[80];
    region_file_stem(p->reg_name, stem, sizeof(stem));
    snprintf(name, sizeof(name), "%s_profile.%s", stem, ext);
    plot_save_dialog(p->win, p->status, !strcmp(ext, "csv") ? "Save line profile data (CSV)" : "Save line profile plot (PDF or PNG)",
                     name, p->file, lprof_draw_print, lprof_csv_cb, p);
}
static void on_lprof_save_plot(GtkButton *b, gpointer u) { (void)b; lprof_save_dialog(u, "pdf"); }
static void on_lprof_save_csv(GtkButton *b, gpointer u) { (void)b; lprof_save_dialog(u, "csv"); }
static void on_lprof_edit(GtkButton *b, gpointer u) { (void)b; open_region_dialog(((LineWin *)u)->app); }

static void on_lprof_destroy(GtkWidget *w, gpointer u) {
    (void)w;
    LineWin *p = u;
    AppState *app = p->app;
    app->lprof = NULL;
    if (app->lp_mark) { app->lp_mark = false; if (app->cur) gtk_widget_queue_draw(app->cur->area); }
    g_free(p->d); g_free(p->x); g_free(p->y); g_free(p->v); g_free(p->cnt);
    g_free(p);
}

void open_line_profile(AppState *app) {
    if (app->lprof) { lprof_refresh(app); gtk_window_present(GTK_WINDOW(app->lprof->win)); return; }
    LineWin *p = g_new0(LineWin, 1);
    p->app = app;
    p->hover = -1;
    GtkWidget *win = gtk_window_new();
    add_close_keys(win);
    p->win = win;
    gtk_window_set_title(GTK_WINDOW(win), "Line profile");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_default_size(GTK_WINDOW(win), 680, 460);
    g_signal_connect(win, "destroy", G_CALLBACK(on_lprof_destroy), p);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(box, 10); gtk_widget_set_margin_bottom(box, 10);
    gtk_widget_set_margin_start(box, 10); gtk_widget_set_margin_end(box, 10);
    gtk_window_set_child(GTK_WINDOW(win), box);

    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *wl = gtk_label_new("Width");
    p->width_spin = gtk_spin_button_new_with_range(1, 201, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(p->width_spin), 1);
    gtk_widget_set_tooltip_text(p->width_spin, "Width of the strip in pixels: values across the line, 1 px apart, "
                                "are combined at each position (NaN excluded)");
    GtkWidget *wu = gtk_label_new("px");
    static const char *const accs[] = {"Mean", "Median", "Maximum", NULL};
    p->acc_dd = gtk_drop_down_new_from_strings(accs);
    gtk_widget_set_tooltip_text(p->acc_dd, "How the finite values across the strip are combined");
    gtk_widget_set_sensitive(p->acc_dd, FALSE);
    static const char *const ints[] = {"Bilinear", "Nearest pixel", NULL};
    p->interp_dd = gtk_drop_down_new_from_strings(ints);
    gtk_widget_set_tooltip_text(p->interp_dd, "Bilinear: interpolated between the finite neighbouring pixels "
                                "(NaN where the nearest pixel is NaN). Nearest pixel: raw pixel values.");
    p->pts_check = gtk_check_button_new_with_label("Points");
    g_signal_connect(p->width_spin, "value-changed", G_CALLBACK(on_lprof_width), p);
    g_signal_connect(p->acc_dd, "notify::selected", G_CALLBACK(on_lprof_param), p);
    g_signal_connect(p->interp_dd, "notify::selected", G_CALLBACK(on_lprof_param), p);
    g_signal_connect(p->pts_check, "toggled", G_CALLBACK(on_lprof_check), p);
    GtkWidget *sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(sp, TRUE);
    GtkWidget *sv = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(sv, "linked");
    gtk_box_append(GTK_BOX(sv), button_p("Edit…", "Centre, length and angle of the line", G_CALLBACK(on_lprof_edit), p));
    gtk_box_append(GTK_BOX(sv), button_p("Save plot…", "PDF (vector) or PNG (300 dpi)", G_CALLBACK(on_lprof_save_plot), p));
    gtk_box_append(GTK_BOX(sv), button_p("CSV…", "Distance, pixel and sky position and value of every sample", G_CALLBACK(on_lprof_save_csv), p));
    gtk_box_append(GTK_BOX(bar), wl);
    gtk_box_append(GTK_BOX(bar), p->width_spin);
    gtk_box_append(GTK_BOX(bar), wu);
    gtk_box_append(GTK_BOX(bar), p->acc_dd);
    gtk_box_append(GTK_BOX(bar), p->interp_dd);
    gtk_box_append(GTK_BOX(bar), p->pts_check);
    gtk_box_append(GTK_BOX(bar), sp);
    gtk_box_append(GTK_BOX(bar), sv);
    gtk_box_append(GTK_BOX(box), bar);

    p->area = gtk_drawing_area_new();
    gtk_widget_set_vexpand(p->area, TRUE);
    gtk_widget_set_hexpand(p->area, TRUE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(p->area), on_lprof_draw, p, NULL);
    GtkEventController *mc = gtk_event_controller_motion_new();
    g_signal_connect(mc, "motion", G_CALLBACK(on_lprof_motion), p);
    g_signal_connect(mc, "leave", G_CALLBACK(on_lprof_leave), p);
    gtk_widget_add_controller(p->area, mc);
    gtk_box_append(GTK_BOX(box), p->area);

    p->info = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(p->info), 0);
    gtk_label_set_selectable(GTK_LABEL(p->info), TRUE);
    gtk_widget_add_css_class(p->info, "mono-small");
    gtk_box_append(GTK_BOX(box), p->info);
    p->status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(p->status), 0);
    gtk_label_set_wrap(GTK_LABEL(p->status), TRUE);
    gtk_widget_add_css_class(p->status, "dim-label");
    gtk_box_append(GTK_BOX(box), p->status);
    app->lprof = p;
    lprof_update_info(p);
    lprof_refresh(app);
    gtk_widget_set_focusable(p->area, TRUE);          /* keys should not land in the Width field */
    gtk_window_set_focus(GTK_WINDOW(win), p->area);
    gtk_window_present(GTK_WINDOW(win));
}

