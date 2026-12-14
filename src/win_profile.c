/* win_profile.c — Radial profile window (annulus regions). */
#include "brewer.h"

/* =========================================================================
 * Radial profiles of annulus regions: mean, standard deviation or median of
 * the finite pixels (NaN/Inf excluded) whose centres fall in each ring
 * ========================================================================= */

enum { PQ_MEAN = 0, PQ_STD, PQ_MEDIAN };

/* Ring index of distance d (pixels) or -1 */
static int annulus_ring(const DS9Region *r, double d) {
    int nb = r->ann_n - 1;
    if (nb < 1 || d < r->ann_r[0] || d > r->ann_r[nb]) return -1;
    int lo = 0, hi = nb - 1;                 /* largest k with ann_r[k] <= d */
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (r->ann_r[mid] <= d) lo = mid; else hi = mid - 1;
    }
    return lo;
}

/* Returns the number of rings; bins[] gets the per-ring statistics (raw image units). */
static int radial_profile(const Frame *f, const DS9Region *reg, ProfBin *bins) {
    int nb = reg->ann_n - 1;
    if (!f->data || reg->type != REG_ANNULUS || nb < 1) return 0;
    long w = f->img.width, h = f->img.height, x0, x1, y0, y1;
    for (int k = 0; k < nb; k++) {
        memset(&bins[k], 0, sizeof(bins[k]));
        bins[k].r0 = reg->ann_r[k];
        bins[k].r1 = reg->ann_r[k + 1];
        bins[k].mean = bins[k].std = bins[k].median = bins[k].min = bins[k].max = NAN;
    }
    if (!region_bbox(reg, w, h, &x0, &x1, &y0, &y1)) return nb;
    const float *d = f->data;
    long *cnt = calloc((size_t)nb, sizeof(long)), *off = calloc((size_t)nb + 1, sizeof(long));
    if (!cnt || !off) { free(cnt); free(off); return nb; }
    for (long y = y0; y <= y1; y++)                 /* pass 1: counts */
        for (long x = x0; x <= x1; x++) {
            float v = d[(size_t)y * w + x];
            if (!isfinite(v)) continue;
            int k = annulus_ring(reg, hypot((double)x - reg->cx, (double)y - reg->cy));
            if (k >= 0) cnt[k]++;
        }
    for (int k = 0; k < nb; k++) off[k + 1] = off[k] + cnt[k];
    float *vals = malloc((size_t)(off[nb] > 0 ? off[nb] : 1) * sizeof(float));
    if (!vals) { free(cnt); free(off); return nb; }
    memset(cnt, 0, (size_t)nb * sizeof(long));
    for (long y = y0; y <= y1; y++)                 /* pass 2: values per ring */
        for (long x = x0; x <= x1; x++) {
            float v = d[(size_t)y * w + x];
            if (!isfinite(v)) continue;
            int k = annulus_ring(reg, hypot((double)x - reg->cx, (double)y - reg->cy));
            if (k >= 0) vals[off[k] + cnt[k]++] = v;
        }
    double ppb = get_pixels_per_beam(f);
    if (!(ppb > 0)) ppb = 1.0;
    for (int k = 0; k < nb; k++) {
        PixStats ps;
        pix_stats(vals + off[k], cnt[k], &ps);
        bins[k].n = cnt[k];
        bins[k].nind = fmax(1.0, (double)cnt[k] / ppb);
        if (cnt[k] > 0) {
            bins[k].mean = ps.mean; bins[k].std = ps.std; bins[k].median = ps.median;
            bins[k].min = ps.min; bins[k].max = ps.max;
        }
    }
    free(vals); free(cnt); free(off);
    return nb;
}

/* value and 1σ uncertainty of the chosen quantity (raw units) */
static bool prof_value(const ProfBin *b, int q, double *y, double *e) {
    if (b->n <= 0) return false;
    double se = b->std / sqrt(b->nind);
    switch (q) {
    case PQ_STD:    *y = b->std;    *e = b->nind > 1 ? b->std / sqrt(2.0 * (b->nind - 1.0)) : NAN; break;
    case PQ_MEDIAN: *y = b->median; *e = 1.2533 * se; break;
    default:        *y = b->mean;   *e = se; break;
    }
    return isfinite(*y);
}

/* Recompute from the current frame's selected annulus */
void prof_refresh(AppState *app) {
    ProfWin *p = app->prof;
    if (!p) return;
    Frame *f = app->cur;
    DS9Region *r = (f && f->data && f->selected_region >= 0 && f->selected_region < f->num_regions)
                   ? &f->regions[f->selected_region] : NULL;
    p->have = false;
    if (r && r->type == REG_ANNULUS) {
        region_prepare(r);
        p->nb = radial_profile(f, r, p->bins);
        p->have = p->nb > 0;
        region_label(f, r, p->reg_name, sizeof(p->reg_name));
        snprintf(p->file, sizeof(p->file), "%s", f->img.filepath);
        stat_unit(&f->img, &p->ysc, p->unit, sizeof(p->unit));
        p->xsc = f->img.has_wcs ? pixel_scale_arcsec(&f->img) : 1.0;
        snprintf(p->xunit, sizeof(p->xunit), "%s", f->img.has_wcs ? "arcsec" : "px");
        p->npix_region = r->npix;
        char a[48], b[48];
        region_world(&f->img, r, a, sizeof(a), b, sizeof(b), NULL, NULL);
        snprintf(p->centre, sizeof(p->centre), "%s %s", a, b);
        p->chan[0] = 0;
        if (f->img.nslices > 1 && !f->img.is_rgb) {
            char spec[140];
            format_spectral(&f->img, f->shown_slice, spec, sizeof(spec));
            if (spec[0]) snprintf(p->chan, sizeof(p->chan), "%s", spec);
            else snprintf(p->chan, sizeof(p->chan), "channel %ld", f->shown_slice + 1);
        } else if (f->img.is_rgb) {
            snprintf(p->chan, sizeof(p->chan), "%s channel", kRgbNames[f->shown_slice]);
        }
    }
    if (p->hover >= p->nb) p->hover = -1;
    gtk_widget_queue_draw(p->area);
    char msg[400];
    if (!p->have) snprintf(msg, sizeof(msg), "Select an annulus region (◎ Annulus tool) to see its profile.");
    else {
        long tot = 0;
        for (int k = 0; k < p->nb; k++) tot += p->bins[k].n;
        snprintf(msg, sizeof(msg), "%s · %d rings · %ld finite pixels (NaN excluded)%s%s", p->reg_name, p->nb, tot,
                 p->chan[0] ? " · " : "", p->chan);
    }
    gtk_label_set_text(GTK_LABEL(p->status), msg);
}

static const char *const kProfQ[] = {"Mean", "Standard deviation", "Median", NULL};

static void prof_plot(cairo_t *cr, ProfWin *p, double W, double H, bool print, const GdkRGBA *fgc) {
    int q = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(p->q_dd));
    bool errs = gtk_check_button_get_active(GTK_CHECK_BUTTON(p->err_check));
    bool logy = gtk_check_button_get_active(GTK_CHECK_BUTTON(p->logy_check));
    Plot P;
    plot_begin(&P, cr, print, fgc);

    /* points in display units */
    double xs[MAX_ANN_RADII], ys[MAX_ANN_RADII], es[MAX_ANN_RADII], xa[MAX_ANN_RADII], xb[MAX_ANN_RADII];
    int idx[MAX_ANN_RADII], np = 0;
    for (int k = 0; p->have && k < p->nb; k++) {
        double y, e;
        if (!prof_value(&p->bins[k], q, &y, &e)) continue;
        y *= p->ysc;
        e = isfinite(e) ? e * p->ysc : 0.0;
        if (logy && y <= 0) continue;
        xa[np] = p->bins[k].r0 * p->xsc; xb[np] = p->bins[k].r1 * p->xsc;
        xs[np] = 0.5 * (xa[np] + xb[np]);
        ys[np] = y; es[np] = e; idx[np] = k; np++;
    }
    if (np == 0) {
        plot_message(&P, W, H, !p->have ? "Select an annulus region" : (logy ? "No positive values (log scale)" : "No finite pixels in the rings"));
        plot_end(&P);
        return;
    }
    double xmin = xa[0], xmax = xb[0], ymin = INFINITY, ymax = -INFINITY;
    for (int i = 0; i < np; i++) {
        xmin = fmin(xmin, xa[i]); xmax = fmax(xmax, xb[i]);
        double lo = errs ? ys[i] - es[i] : ys[i], hi = errs ? ys[i] + es[i] : ys[i];
        if (logy && lo <= 0) lo = ys[i];
        ymin = fmin(ymin, lo); ymax = fmax(ymax, hi);
    }
    xmin = fmin(xmin, 0.0);
    if (!(xmax > xmin)) xmax = xmin + 1;
    plot_set_x(&P, xmin, xmax, 0.0);
    if (logy) {
        double ly0 = floor(log10(ymin) * 10) / 10 - 0.05, ly1 = ceil(log10(ymax) * 10) / 10 + 0.05;
        if (ly1 - ly0 < 0.3) { ly0 -= 0.15; ly1 += 0.15; }
        plot_set_y_log(&P, ly0, ly1);
    } else {
        plot_pad_y(&ymin, &ymax);
        plot_set_y_lin(&P, ymin, ymax);
    }
    char ylab[200], xlab[96], title[400];
    char *uesc = g_markup_escape_text(p->unit, -1);
    snprintf(ylab, sizeof(ylab), "%s%s%s%s", kProfQ[q], uesc[0] ? " (" : "", uesc, uesc[0] ? ")" : "");
    g_free(uesc);
    snprintf(xlab, sizeof(xlab), "Radius (%s)", p->xunit);
    char *bn = g_path_get_basename(p->file);
    snprintf(title, sizeof(title), "%s · %s%s%s", p->reg_name, bn, p->chan[0] ? " · " : "", p->chan);
    g_free(bn);
    if (!plot_layout(&P, W, H, xlab, ylab, title)) { plot_end(&P); return; }
    if (!print) { p->pl_x0 = P.px0; p->pl_w = P.pw; p->pl_xmin = P.xmin; p->pl_xmax = P.xmax; }
#define PPX(v) plot_px(&P, (v))
#define PPY(v) plot_py(&P, (v))
    plot_clip(&P);
    plot_zero_line(&P);
    const double lr = 0.16, lg = 0.42, lb = 0.85;
    cairo_set_source_rgb(cr, lr, lg, lb);
    cairo_set_line_width(cr, 0.8);
    for (int i = 0; i < np; i++) {              /* ring extent (horizontal) and ±1σ (vertical) */
        cairo_move_to(cr, PPX(xa[i]), PPY(ys[i])); cairo_line_to(cr, PPX(xb[i]), PPY(ys[i]));
        if (errs && es[i] > 0) {
            double lo = ys[i] - es[i];
            if (logy && lo <= 0) lo = pow(10.0, P.Y0);
            cairo_move_to(cr, PPX(xs[i]), PPY(lo)); cairo_line_to(cr, PPX(xs[i]), PPY(ys[i] + es[i]));
        }
    }
    cairo_stroke(cr);
    cairo_set_line_width(cr, 1.2);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_new_path(cr);
    for (int i = 0; i < np; i++) cairo_line_to(cr, PPX(xs[i]), PPY(ys[i]));
    cairo_stroke(cr);
    for (int i = 0; i < np; i++) {
        bool hov = !print && idx[i] == p->hover;
        if (hov) cairo_set_source_rgb(cr, 0.95, 0.55, 0.1);
        else cairo_set_source_rgb(cr, lr, lg, lb);
        cairo_new_path(cr);
        cairo_arc(cr, PPX(xs[i]), PPY(ys[i]), hov ? 4.0 : (np <= 40 ? 2.4 : 1.6), 0, 2 * M_PI);
        cairo_fill(cr);
    }
#undef PPX
#undef PPY
    plot_unclip(&P);
    plot_axes(&P);
    plot_end(&P);
}

static void on_prof_draw(GtkDrawingArea *a, cairo_t *cr, int W, int H, gpointer u) {
    GdkRGBA fg;
    gtk_widget_get_color(GTK_WIDGET(a), &fg);
    prof_plot(cr, u, W, H, false, &fg);
}

static void prof_update_info(ProfWin *p) {
    if (!p->have || p->hover < 0 || p->hover >= p->nb) {
        gtk_label_set_text(GTK_LABEL(p->info), "Hover over the plot for the values of a ring.");
        return;
    }
    const ProfBin *b = &p->bins[p->hover];
    char buf[400], u[64];
    snprintf(u, sizeof(u), "%s", p->unit);
    if (b->n == 0) {
        snprintf(buf, sizeof(buf), "Ring %d: %.4g – %.4g %s · no finite pixels", p->hover + 1,
                 b->r0 * p->xsc, b->r1 * p->xsc, p->xunit);
    } else {
        double em = b->std / sqrt(b->nind) * p->ysc;
        snprintf(buf, sizeof(buf), "Ring %d: %.4g – %.4g %s · N = %ld (%.3g beams)\n"
                 "mean %.5g ± %.2g · std %.5g · median %.5g · min %.5g · max %.5g %s",
                 p->hover + 1, b->r0 * p->xsc, b->r1 * p->xsc, p->xunit, b->n, b->nind,
                 b->mean * p->ysc, em, b->std * p->ysc, b->median * p->ysc, b->min * p->ysc, b->max * p->ysc, u);
    }
    gtk_label_set_text(GTK_LABEL(p->info), buf);
}

static void on_prof_motion(GtkEventControllerMotion *c, double x, double y, gpointer u) {
    (void)c; (void)y;
    ProfWin *p = u;
    int old = p->hover;
    p->hover = -1;
    if (p->have && p->pl_w > 0) {
        double r = (p->pl_xmin + (x - p->pl_x0) / p->pl_w * (p->pl_xmax - p->pl_xmin)) / p->xsc;
        for (int k = 0; k < p->nb; k++)
            if (r >= p->bins[k].r0 && r <= p->bins[k].r1) { p->hover = k; break; }
    }
    if (p->hover != old) { prof_update_info(p); gtk_widget_queue_draw(p->area); }
}

static void on_prof_param(GObject *o, GParamSpec *ps, gpointer u) { (void)o; (void)ps; gtk_widget_queue_draw(((ProfWin *)u)->area); }
static void on_prof_check(GtkCheckButton *c, gpointer u) { (void)c; gtk_widget_queue_draw(((ProfWin *)u)->area); }

static bool prof_write_csv(ProfWin *p, const char *path) {
    FILE *fp = g_fopen(path, "w");
    if (!fp) return false;
    char *bn = g_path_get_basename(p->file);
    fprintf(fp, "# Brewer radial profile\n# File: %s\n# Region: %s (centre %s)\n", bn, p->reg_name, p->centre);
    if (p->chan[0]) fprintf(fp, "# Plane: %s\n", p->chan);
    fprintf(fp, "# Pixels whose centres lie in each ring; NaN/Inf pixels excluded. Std with ddof=1.\n");
    fprintf(fp, "# Errors: mean std/sqrt(Nind), median 1.2533*std/sqrt(Nind), std std/sqrt(2(Nind-1)); "
                "Nind = max(1, N/pixels-per-beam)\n");
    fprintf(fp, "# Values in %s; radii in %s\n", p->unit, p->xunit);
    fprintf(fp, "Ring,R_inner,R_outer,R_mid,N_pix,N_beams,Mean,Mean_err,Std,Std_err,Median,Median_err,Min,Max\n");
    for (int k = 0; k < p->nb; k++) {
        const ProfBin *b = &p->bins[k];
        double ym, em, ys, es, yd, ed;
        bool ok = prof_value(b, PQ_MEAN, &ym, &em);
        prof_value(b, PQ_STD, &ys, &es);
        prof_value(b, PQ_MEDIAN, &yd, &ed);
        fprintf(fp, "%d,%.6g,%.6g,%.6g,%ld,%.4g", k + 1, b->r0 * p->xsc, b->r1 * p->xsc,
                0.5 * (b->r0 + b->r1) * p->xsc, b->n, b->nind);
        if (ok)
            fprintf(fp, ",%.7g,%.3g,%.7g,%.3g,%.7g,%.3g,%.7g,%.7g\n", ym * p->ysc, em * p->ysc, ys * p->ysc,
                    isfinite(es) ? es * p->ysc : NAN, yd * p->ysc, ed * p->ysc, b->min * p->ysc, b->max * p->ysc);
        else fprintf(fp, ",,,,,,,,\n");
    }
    g_free(bn);
    bool ok = !ferror(fp);
    fclose(fp);
    return ok;
}

static void prof_draw_print(cairo_t *cr, void *p, double W, double H) { prof_plot(cr, p, W, H, true, NULL); }
static bool prof_csv_cb(void *p, const char *path) { return prof_write_csv(p, path); }

static void prof_save_dialog(ProfWin *p, const char *ext) {
    if (!p->have) return;
    char name[200];
    char stem[80];
    region_file_stem(p->reg_name, stem, sizeof(stem));
    snprintf(name, sizeof(name), "%s_profile.%s", stem, ext);
    plot_save_dialog(p->win, p->status, !strcmp(ext, "csv") ? "Save radial profile data (CSV)" : "Save radial profile plot (PDF or PNG)",
                     name, p->file, prof_draw_print, prof_csv_cb, p);
}
static void on_prof_save_plot(GtkButton *b, gpointer u) { (void)b; prof_save_dialog(u, "pdf"); }
static void on_prof_save_csv(GtkButton *b, gpointer u) { (void)b; prof_save_dialog(u, "csv"); }

static void on_prof_destroy(GtkWidget *w, gpointer u) {
    (void)w;
    ProfWin *p = u;
    p->app->prof = NULL;
    g_free(p);
}

void on_profile_clicked(GtkButton *btn, gpointer u) {
    (void)btn;
    AppState *app = u;
    Frame *cf = app->cur;
    if (cf && cf->selected_region >= 0 && cf->selected_region < cf->num_regions &&
        cf->regions[cf->selected_region].type == REG_LINE) { open_line_profile(app); return; }
    if (app->prof) { prof_refresh(app); gtk_window_present(GTK_WINDOW(app->prof->win)); return; }
    ProfWin *p = g_new0(ProfWin, 1);
    p->app = app;
    p->hover = -1;
    app->prof = p;
    GtkWidget *win = gtk_window_new();
    add_close_keys(win);
    p->win = win;
    gtk_window_set_title(GTK_WINDOW(win), "Radial profile");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_default_size(GTK_WINDOW(win), 640, 460);
    g_signal_connect(win, "destroy", G_CALLBACK(on_prof_destroy), p);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(box, 10); gtk_widget_set_margin_bottom(box, 10);
    gtk_widget_set_margin_start(box, 10); gtk_widget_set_margin_end(box, 10);
    gtk_window_set_child(GTK_WINDOW(win), box);

    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    p->q_dd = gtk_drop_down_new_from_strings(kProfQ);
    gtk_widget_set_tooltip_text(p->q_dd, "Statistic of the finite pixels in each ring");
    g_signal_connect(p->q_dd, "notify::selected", G_CALLBACK(on_prof_param), p);
    p->err_check = gtk_check_button_new_with_label("Error bars");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(p->err_check), TRUE);
    gtk_widget_set_tooltip_text(p->err_check, "1σ uncertainty from the scatter in the ring, counting one independent "
                                "sample per beam area (mean: σ/√N, median: 1.2533σ/√N, std: σ/√(2(N−1)))");
    g_signal_connect(p->err_check, "toggled", G_CALLBACK(on_prof_check), p);
    p->logy_check = gtk_check_button_new_with_label("Log y");
    g_signal_connect(p->logy_check, "toggled", G_CALLBACK(on_prof_check), p);
    GtkWidget *sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(sp, TRUE);
    GtkWidget *sv = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(sv, "linked");
    gtk_box_append(GTK_BOX(sv), button_p("Save plot…", "PDF (vector) or PNG (300 dpi)", G_CALLBACK(on_prof_save_plot), p));
    gtk_box_append(GTK_BOX(sv), button_p("CSV…", "All statistics of every ring", G_CALLBACK(on_prof_save_csv), p));
    gtk_box_append(GTK_BOX(bar), p->q_dd);
    gtk_box_append(GTK_BOX(bar), p->err_check);
    gtk_box_append(GTK_BOX(bar), p->logy_check);
    gtk_box_append(GTK_BOX(bar), sp);
    gtk_box_append(GTK_BOX(bar), sv);
    gtk_box_append(GTK_BOX(box), bar);

    p->area = gtk_drawing_area_new();
    gtk_widget_set_vexpand(p->area, TRUE);
    gtk_widget_set_hexpand(p->area, TRUE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(p->area), on_prof_draw, p, NULL);
    GtkEventController *mc = gtk_event_controller_motion_new();
    g_signal_connect(mc, "motion", G_CALLBACK(on_prof_motion), p);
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
    prof_update_info(p);
    prof_refresh(app);
    gtk_window_present(GTK_WINDOW(win));
}

