/* win_gfit.c — Gaussian fit window: fit 1–3 elliptical Gaussians to the selected region of the
 * shown plane; results on the sky with errors; fitted ellipses drawn while the window is open. */
#include "brewer.h"

struct GfitWin {
    AppState *app;
    GtkWidget *win, *ncomp_dd, *bg_check, *fit_btn, *text, *status, *add_btn, *copy_btn, *csv_btn;
    int slot, gen, ridx;             /* frame and region of the shown fit */
    char rname[64];
    bool have;
    GFitResult r;
    GSky s[GFIT_MAX];
    double noise, sc;                /* noise (image units), statistics scale (→ mJy) */
    char unit[64], noise_src[40], flux_unit[32], why[160];
    const float *data;               /* plane the fit was made on */
};

/* Noise as photometry takes it: background regions if any, else the plane's clipped rms */
static double frame_noise(const Frame *f, const char **src) {
    double s = 0, ss = 0;
    long n = 0, w = f->img.width, h = f->img.height;
    for (int k = 0; k < f->num_regions; k++) {
        const DS9Region *g = &f->regions[k];
        long x0, x1, y0, y1;
        if (g->role != ROLE_BACKGROUND || !region_bbox(g, w, h, &x0, &x1, &y0, &y1)) continue;
        for (long y = y0; y <= y1; y++)
            for (long x = x0; x <= x1; x++) {
                double v = f->data[(size_t)y * w + x];
                if (isfinite(v) && point_in_region(g, (double)x, (double)y)) { s += v; ss += v * v; n++; }
            }
    }
    if (n > 2) { *src = "background regions"; return sqrt(fmax(0, (ss - s * s / n) / (n - 1))); }
    *src = "clipped rms of the plane";
    return f->stats ? (f->stats->clip_rms > 0 ? f->stats->clip_rms : f->stats->mad_sigma) : NAN;
}

static Frame *gfit_frame(GfitWin *g) {
    if (g->slot < 0) return NULL;
    Frame *f = &g->app->frames[g->slot];
    return f->in_use && f->file_gen == g->gen && frame_loaded(f) ? f : NULL;
}

/* value ± error, the error to two significant figures and the value to the same decimal place */
static void fmt_err(double v, double e, const char *fmt, char *buf, size_t n) {
    if (isfinite(e) && e > 0 && isfinite(v)) {
        int dec = CLAMP(1 - (int)floor(log10(e)), 0, 8);
        snprintf(buf, n, "%.*f ± %.*f", dec, v, dec, e);
    } else snprintf(buf, n, fmt, v);
}

/* The results as text (also what Copy puts on the clipboard) */
static char *gfit_text(GfitWin *g) {
    Frame *f = gfit_frame(g);
    if (!g->have || !f) return g_strdup("");
    GString *t = g_string_new(NULL);
    const FITSImage *im = &f->img;
    for (int k = 0; k < g->r.ncomp; k++) {
        const GSky *s = &g->s[k];
        const GComp *c = &g->r.c[k];
        char a[96], b[96], buf[200];
        g_string_append_printf(t, "Component %d\n", k + 1);
        if (s->sky && !im->is_galactic) {
            fmt_hms(s->ra, true, a, sizeof a);
            fmt_hms(s->dec, false, b, sizeof b);
            g_string_append_printf(t, "  RA, Dec     %s ± %.2f″   %s ± %.2f″  (ICRS)\n", a, s->e_ra, b, s->e_dec);
        } else if (s->sky) {
            g_string_append_printf(t, "  l, b        %.6f° ± %.2f″   %+.6f° ± %.2f″\n", s->ra, s->e_ra, s->dec, s->e_dec);
        } else {
            g_string_append_printf(t, "  x, y        %.3f ± %.3f   %.3f ± %.3f  (pixels)\n", s->ra, s->e_ra, s->dec, s->e_dec);
        }
        fmt_err(s->peak * g->sc, s->e_peak * g->sc, "%.4g", buf, sizeof buf);
        g_string_append_printf(t, "  Peak        %s %s\n", buf, g->unit);
        if (isfinite(s->flux)) {
            fmt_err(s->flux, s->e_flux, "%.4g", buf, sizeof buf);
            g_string_append_printf(t, "  Flux        %s %s\n", buf, g->flux_unit);
        }
        const char *u = s->sky ? "″" : " px";
        char m1[64], m2[64], p1[64];
        fmt_err(s->fwhm_maj, s->e_maj, "%.3g", m1, sizeof m1);
        fmt_err(s->fwhm_min, s->e_min, "%.3g", m2, sizeof m2);
        fmt_err(s->pa, s->e_pa, "%.1f", p1, sizeof p1);
        g_string_append_printf(t, "  FWHM        %s%s × %s%s, PA %s°\n", m1, u, m2, u, p1);
        if (s->deconv_ok) {
            if (s->unresolved) g_string_append_printf(t, "  Deconvolved point source (< %.2g″)\n", s->d_ul);
            else if (s->d_min <= 0)
                g_string_append_printf(t, "  Deconvolved %.3g″ × 0, PA %.1f° (resolved along one axis only)\n", s->d_maj,
                                       s->d_pa);
            else g_string_append_printf(t, "  Deconvolved %.3g″ × %.3g″, PA %.1f°\n", s->d_maj, s->d_min, s->d_pa);
        }
        g_string_append_printf(t, "  Pixel       x %.2f  y %.2f\n", c->x0 + 1, c->y0 + 1);
    }
    char nb[64];
    fmt_noise(g->noise, &f->img, nb, sizeof nb);
    if (g->r.fit_bg) g_string_append_printf(t, "Background    %.4g %s\n", g->r.bg * g->sc, g->unit);
    g_string_append_printf(t, "Residual      rms %.4g, max %.4g %s over %ld pixels\n", g->r.rms_resid * g->sc,
                           g->r.max_resid * g->sc, g->unit, g->r.npix);
    g_string_append_printf(t, "Noise σ       %s (%s)\n", nb, g->noise_src);
    g_string_append_printf(t, "Errors        %s\n", g->s[0].condon ? "Condon (1997), for noise correlated over the beam"
                                                                  : "formal fit errors (independent pixels)");
    if (g->why[0]) g_string_append_printf(t, "%s\n", g->why);
    return g_string_free(t, FALSE);
}

static void gfit_show(GfitWin *g) {
    char *t = gfit_text(g);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(g->text)), t, -1);
    g_free(t);
    gtk_widget_set_sensitive(g->add_btn, g->have);
    gtk_widget_set_sensitive(g->copy_btn, g->have);
    gtk_widget_set_sensitive(g->csv_btn, g->have);
}

static DS9Region *selected_closed(AppState *app, Frame **pf) {
    Frame *f = app->cur;
    if (!frame_loaded(f) || !f->data || f->selected_region < 0 || f->selected_region >= f->num_regions) return NULL;
    DS9Region *r = &f->regions[f->selected_region];
    if (r->type == REG_LINE || r->type == REG_ANNULUS) return NULL;
    *pf = f;
    return r;
}

static void gfit_run(GfitWin *g) {
    AppState *app = g->app;
    Frame *f = NULL;
    DS9Region *reg = selected_closed(app, &f);
    g->have = false;
    if (!reg) {
        gtk_label_set_text(GTK_LABEL(g->status), "Select a circle, ellipse, box or polygon around the source.");
        gfit_show(g);
        if (app->cur && app->cur->area) gtk_widget_queue_draw(app->cur->area);
        return;
    }
    const FITSImage *im = &f->img;
    long w = im->width, h = im->height, x0, x1, y0, y1;
    region_prepare(reg);
    if (!region_bbox(reg, w, h, &x0, &x1, &y0, &y1)) {
        gtk_label_set_text(GTK_LABEL(g->status), "The region is outside the image.");
        gfit_show(g);
        return;
    }
    long cap = (x1 - x0 + 1) * (y1 - y0 + 1);
    if (cap > 400000) {
        gtk_label_set_text(GTK_LABEL(g->status), "The region is too large (over 400 000 pixels): draw it closer around the source.");
        gfit_show(g);
        return;
    }
    double *xs = g_new(double, cap), *ys = g_new(double, cap), *vs = g_new(double, cap);
    long n = 0;
    for (long y = y0; y <= y1; y++)
        for (long x = x0; x <= x1; x++) {
            float v = f->data[(size_t)y * w + x];
            if (isfinite(v) && point_in_region(reg, (double)x, (double)y)) { xs[n] = x; ys[n] = y; vs[n] = v; n++; }
        }
    int nc = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(g->ncomp_dd)) + 1;
    bool bg = gtk_check_button_get_active(GTK_CHECK_BUTTON(g->bg_check));
    double ps = im->has_wcs ? pixel_scale_arcsec(im) : 0;
    double sigma0 = im->bmaj_arcsec > 0 && ps > 0 ? sqrt(im->bmaj_arcsec * im->bmin_arcsec) / 2.3548200450309493 / ps : 0;
    bool ok = gfit_fit(xs, ys, vs, n, nc, bg, sigma0, &g->r);
    g_free(xs); g_free(ys); g_free(vs);

    g->slot = f->slot;
    g->gen = f->file_gen;
    g->ridx = f->selected_region;
    g->data = f->data;
    snprintf(g->rname, sizeof g->rname, "%s", reg->name);
    const char *src;
    g->noise = frame_noise(f, &src);
    snprintf(g->noise_src, sizeof g->noise_src, "%s", src);
    stat_unit(im, &g->sc, g->unit, sizeof g->unit);
    FluxUnits fu;
    flux_units(f, &fu);
    snprintf(g->flux_unit, sizeof g->flux_unit, "%s", fu.flux_unit[0] ? fu.flux_unit : "mJy");
    snprintf(g->why, sizeof g->why, "%s", fu.ok ? "" : fu.why);
    if (ok)
        for (int k = 0; k < g->r.ncomp; k++)
            gfit_sky(&g->r, k, im, g->noise, im->bmaj_arcsec, im->bmin_arcsec, im->bpa_deg, fu.ok ? fu.ppb : NAN,
                     fu.to_mjy, &g->s[k]);
    g->have = ok;
    char lbl[80], st[512];
    region_label(f, reg, lbl, sizeof lbl);
    if (!ok) snprintf(st, sizeof st, "%s", g->r.msg);
    else snprintf(st, sizeof st, "%s · %d component%s · channel %ld%s%s", lbl, nc, nc > 1 ? "s" : "", f->shown_slice + 1,
                  g->r.msg[0] ? " · " : "", g->r.msg);
    gtk_label_set_text(GTK_LABEL(g->status), st);
    char title[120];
    snprintf(title, sizeof title, "Gaussian fit · %s", lbl);
    gtk_window_set_title(GTK_WINDOW(g->win), title);
    gfit_show(g);
    gtk_widget_queue_draw(f->area);
}

static void on_gfit_fit(GtkButton *b, gpointer u) { (void)b; gfit_run(u); }

/* The fitted ellipses as regions (FWHM size), one step of undo */
static void on_gfit_add(GtkButton *b, gpointer u) {
    (void)b;
    GfitWin *g = u;
    Frame *f = gfit_frame(g);
    if (!g->have || !f) return;
    regions_checkpoint(f);
    f->batch_regions = true;
    for (int k = 0; k < g->r.ncomp; k++) {
        const GComp *c = &g->r.c[k];
        DS9Region r = {0};
        r.type = REG_ELLIPSE;
        r.cx = c->x0; r.cy = c->y0;
        r.r1 = c->sx * 2.3548200450309493 / 2;
        r.r2 = c->sy * 2.3548200450309493 / 2;
        r.angle_deg = c->theta * 180.0 / M_PI;
        r.role = ROLE_SOURCE;
        r.style = f->app->reg_new_style;
        snprintf(r.name, sizeof r.name, "%.48s%sFit%d", g->rname, g->rname[0] ? "_" : "", k + 1);
        add_region(f, r);
    }
    f->batch_regions = false;
    recalc_fluxes(f);
    gtk_widget_queue_draw(f->area);
    gtk_label_set_text(GTK_LABEL(g->status), "Added the fitted ellipses (FWHM) as regions.");
}

static void on_gfit_copy(GtkButton *b, gpointer u) {
    (void)b;
    GfitWin *g = u;
    char *t = gfit_text(g);
    gdk_clipboard_set_text(gtk_widget_get_clipboard(g->win), t);
    g_free(t);
    gtk_label_set_text(GTK_LABEL(g->status), "Copied.");
}

static void gfit_write_csv(GfitWin *g, const char *path) {
    Frame *f = gfit_frame(g);
    FILE *fp = f ? fopen(path, "w") : NULL;
    if (!fp) { gtk_label_set_text(GTK_LABEL(g->status), "Cannot write the file."); return; }
    fprintf(fp, "# file=%s channel=%ld region=%s noise=%.6g errors=%s\n", f->img.filepath, f->shown_slice + 1,
            g->rname, g->noise, g->s[0].condon ? "Condon1997" : "formal");
    fprintf(fp, "component,ra_deg,dec_deg,e_ra_arcsec,e_dec_arcsec,peak,e_peak,peak_unit,flux,e_flux,flux_unit,"
                "fwhm_maj_arcsec,e_maj,fwhm_min_arcsec,e_min,pa_deg,e_pa,deconv_maj_arcsec,deconv_min_arcsec,"
                "deconv_pa_deg,unresolved,x_pix,y_pix,background,rms_resid\n");
    for (int k = 0; k < g->r.ncomp; k++) {
        const GSky *s = &g->s[k];
        const GComp *c = &g->r.c[k];
        fprintf(fp, "%d,%.9f,%.9f,%.4g,%.4g,%.6g,%.3g,%s,", k + 1, s->ra, s->dec, s->e_ra, s->e_dec, s->peak * g->sc,
                s->e_peak * g->sc, g->unit);
        if (isfinite(s->flux)) fprintf(fp, "%.6g,%.3g,%s,", s->flux, s->e_flux, g->flux_unit);
        else fprintf(fp, ",,,");
        fprintf(fp, "%.5g,%.3g,%.5g,%.3g,%.2f,%.2f,", s->fwhm_maj, s->e_maj, s->fwhm_min, s->e_min, s->pa, s->e_pa);
        if (s->deconv_ok && s->unresolved) fprintf(fp, "%.4g,,,1,", s->d_ul);     /* upper limit */
        else if (s->deconv_ok) fprintf(fp, "%.4g,%.4g,%.2f,0,", s->d_maj, s->d_min, s->d_pa);
        else fprintf(fp, ",,,,");
        fprintf(fp, "%.3f,%.3f,%.6g,%.6g\n", c->x0 + 1, c->y0 + 1, g->r.bg * g->sc, g->r.rms_resid * g->sc);
    }
    fclose(fp);
    gtk_label_set_text(GTK_LABEL(g->status), "Saved.");
}

static void on_gfit_csv_done(GObject *src, GAsyncResult *res, gpointer u) {
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, NULL);
    GfitWin *g = u;
    if (file && g == g->app->gfit) {
        char *p = g_file_get_path(file);
        gfit_write_csv(g, p);
        g_free(p);
    }
    if (file) g_object_unref(file);
}

static void on_gfit_csv(GtkButton *b, gpointer u) {
    (void)b;
    GfitWin *g = u;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Save the Gaussian fit");
    char name[96];
    snprintf(name, sizeof name, "%s_gaussfit.csv", g->rname[0] ? g->rname : "region");
    gtk_file_dialog_set_initial_name(dlg, name);
    gtk_file_dialog_save(dlg, GTK_WINDOW(g->win), NULL, on_gfit_csv_done, g);
    g_object_unref(dlg);
}

static void on_gfit_destroy(GtkWidget *w, gpointer u) {
    (void)w;
    GfitWin *g = u;
    AppState *app = g->app;
    app->gfit = NULL;
    Frame *f = gfit_frame(g);
    if (f) gtk_widget_queue_draw(f->area);
    g_free(g);
}

void on_gfit_clicked(GtkButton *b, gpointer u) {
    (void)b;
    AppState *app = u;
    if (app->gfit) { gfit_run(app->gfit); gtk_window_present(GTK_WINDOW(app->gfit->win)); return; }
    GfitWin *g = g_new0(GfitWin, 1);
    g->app = app;
    g->slot = -1;
    app->gfit = g;
    GtkWidget *win = gtk_window_new();
    g->win = win;
    add_close_keys(win);
    gtk_window_set_title(GTK_WINDOW(win), "Gaussian fit");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_default_size(GTK_WINDOW(win), 640, 420);
    g_signal_connect(win, "destroy", G_CALLBACK(on_gfit_destroy), g);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(box, 12); gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_margin_start(box, 12); gtk_widget_set_margin_end(box, 12);
    gtk_window_set_child(GTK_WINDOW(win), box);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *l = gtk_label_new("Components");
    gtk_widget_add_css_class(l, "dim-label");
    g->ncomp_dd = gtk_drop_down_new_from_strings((const char *const[]){"1", "2", "3", NULL});
    gtk_widget_set_tooltip_text(g->ncomp_dd, "Number of Gaussians: each next one starts at the brightest residual");
    g->bg_check = gtk_check_button_new_with_label("Fit a background");
    gtk_widget_set_tooltip_text(g->bg_check, "Add a constant level to the model (a source on diffuse emission)");
    g->fit_btn = gtk_button_new_with_label("Fit");
    gtk_widget_add_css_class(g->fit_btn, "suggested-action");
    gtk_widget_set_tooltip_text(g->fit_btn, "Fit the selected region on the shown plane");
    g_signal_connect(g->fit_btn, "clicked", G_CALLBACK(on_gfit_fit), g);
    GtkWidget *sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(sp, TRUE);
    gtk_box_append(GTK_BOX(row), l);
    gtk_box_append(GTK_BOX(row), g->ncomp_dd);
    gtk_box_append(GTK_BOX(row), g->bg_check);
    gtk_box_append(GTK_BOX(row), sp);
    gtk_box_append(GTK_BOX(row), g->fit_btn);
    gtk_box_append(GTK_BOX(box), row);

    g->text = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(g->text), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(g->text), TRUE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(g->text), 6);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(g->text), 6);
    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), g->text);
    gtk_widget_set_vexpand(sc, TRUE);
    gtk_widget_add_css_class(sc, "frame");
    gtk_box_append(GTK_BOX(box), sc);

    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    g->status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(g->status), 0);
    gtk_label_set_wrap(GTK_LABEL(g->status), TRUE);
    gtk_widget_set_hexpand(g->status, TRUE);
    gtk_widget_add_css_class(g->status, "dim-label");
    GtkWidget *lk = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(lk, "linked");
    g->add_btn = gtk_button_new_with_label("Add as regions");
    gtk_widget_set_tooltip_text(g->add_btn, "The fitted ellipses (FWHM) as ellipse regions");
    g->copy_btn = gtk_button_new_with_label("Copy");
    g->csv_btn = gtk_button_new_with_label("CSV…");
    g_signal_connect(g->add_btn, "clicked", G_CALLBACK(on_gfit_add), g);
    g_signal_connect(g->copy_btn, "clicked", G_CALLBACK(on_gfit_copy), g);
    g_signal_connect(g->csv_btn, "clicked", G_CALLBACK(on_gfit_csv), g);
    gtk_box_append(GTK_BOX(lk), g->add_btn);
    gtk_box_append(GTK_BOX(lk), g->copy_btn);
    gtk_box_append(GTK_BOX(lk), g->csv_btn);
    gtk_box_append(GTK_BOX(brow), g->status);
    gtk_box_append(GTK_BOX(brow), lk);
    gtk_box_append(GTK_BOX(box), brow);

    gtk_window_present(GTK_WINDOW(win));
    gfit_run(g);
}

/* Fitted FWHM ellipses on the image (while the window is open and the plane is the one fitted) */
void draw_gfit(cairo_t *cr, Frame *f, int W, int H) {
    GfitWin *g = f->app->gfit;
    if (!g || !g->have || gfit_frame(g) != f || g->data != f->data) return;
    double scale = base_scale_for(f, W, H) * f->view_zoom;
    double ox = W * 0.5 + f->view_pan_x - (f->img.width - 1) * 0.5 * scale;
    double oy = H * 0.5 + f->view_pan_y + (f->img.height - 1) * 0.5 * scale;
    cairo_save(cr);
    cairo_set_line_width(cr, 1.6);
    double dash[2] = {5, 3};
    for (int k = 0; k < g->r.ncomp; k++) {
        const GComp *c = &g->r.c[k];
        double a = c->sx * 1.17741, b = c->sy * 1.17741, ct = cos(c->theta), st = sin(c->theta);
        cairo_new_path(cr);
        for (int i = 0; i <= 72; i++) {
            double t = i * 2 * M_PI / 72, u = a * cos(t), v = b * sin(t);
            double px = c->x0 + u * ct - v * st, py = c->y0 + u * st + v * ct;
            double X = ox + px * scale, Y = oy - py * scale;
            if (i == 0) cairo_move_to(cr, X, Y);
            else cairo_line_to(cr, X, Y);
        }
        cairo_set_dash(cr, NULL, 0, 0);
        cairo_set_source_rgba(cr, 0, 0, 0, 0.6);
        cairo_stroke_preserve(cr);
        cairo_set_dash(cr, dash, 2, 0);
        cairo_set_source_rgb(cr, 0.2, 1.0, 0.9);
        cairo_stroke(cr);
        double X = ox + c->x0 * scale, Y = oy - c->y0 * scale;
        cairo_set_dash(cr, NULL, 0, 0);
        cairo_move_to(cr, X - 5, Y); cairo_line_to(cr, X + 5, Y);
        cairo_move_to(cr, X, Y - 5); cairo_line_to(cr, X, Y + 5);
        cairo_stroke(cr);
        char lab[8];
        snprintf(lab, sizeof lab, "%d", k + 1);
        if (g->r.ncomp > 1) {
            cairo_move_to(cr, X + 6, Y - 6);
            cairo_show_text(cr, lab);
        }
    }
    cairo_restore(cr);
}
