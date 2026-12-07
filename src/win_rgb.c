/* win_rgb.c — RGB composition dialog. */
#include "brewer.h"

/* =========================================================================
 * RGB composition dialog: combine up to three frames (e.g. X-ray, optical,
 * radio) on the WCS grid of one of them into an RGB frame
 * ========================================================================= */

/* bilinear sample at 0-based pixel (x, y); NaN outside; nearest if a corner is NaN */
static float sample_bilinear(const float *d, long w, long h, double x, double y) {
    if (!(x >= -0.5 && y >= -0.5 && x <= w - 0.5 && y <= h - 0.5)) return NAN;
    long x0 = (long)floor(x), y0 = (long)floor(y);
    double fx = x - x0, fy = y - y0;
    if (x0 < 0) { x0 = 0; fx = 0; }
    if (y0 < 0) { y0 = 0; fy = 0; }
    if (x0 >= w - 1) { x0 = w > 1 ? w - 2 : 0; fx = w > 1 ? 1 : 0; }
    if (y0 >= h - 1) { y0 = h > 1 ? h - 2 : 0; fy = h > 1 ? 1 : 0; }
    long x1 = w > 1 ? x0 + 1 : x0, y1 = h > 1 ? y0 + 1 : y0;
    float a = d[y0 * w + x0], b = d[y0 * w + x1], c = d[y1 * w + x0], e = d[y1 * w + x1];
    if (!isfinite(a) || !isfinite(b) || !isfinite(c) || !isfinite(e)) {
        long nx = (long)floor(x + 0.5), ny = (long)floor(y + 0.5);
        nx = nx < 0 ? 0 : (nx >= w ? w - 1 : nx);
        ny = ny < 0 ? 0 : (ny >= h ? h - 1 : ny);
        return d[ny * w + nx];
    }
    return (float)((a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + e * fx) * fy);
}

/* Resample frame s (its shown plane) onto the pixel grid of `ref`. */
static bool rgb_resample(const Frame *s, const FITSImage *ref, float *out, char *err, size_t nerr) {
    const FITSImage *si = &s->img;
    long W = ref->width, H = ref->height;
    if (s->img.width == W && s->img.height == H &&
        (!ref->has_wcs || !si->has_wcs ||
         (fabs(si->crpix1 - ref->crpix1) < 1e-6 && fabs(si->crpix2 - ref->crpix2) < 1e-6 &&
          fabs(si->crval1 - ref->crval1) < 1e-9 && fabs(si->crval2 - ref->crval2) < 1e-9 &&
          fabs(si->cd11 - ref->cd11) < 1e-12 && fabs(si->cd22 - ref->cd22) < 1e-12 &&
          fabs(si->cd12 - ref->cd12) < 1e-12 && fabs(si->cd21 - ref->cd21) < 1e-12 &&
          si->is_galactic == ref->is_galactic && si->is_sin_proj == ref->is_sin_proj))) {
        memcpy(out, s->data, (size_t)W * H * sizeof(float));      /* same grid */
        return true;
    }
    if (!ref->has_wcs || !si->has_wcs) {
        char *bn = g_path_get_basename(si->filepath);
        snprintf(err, nerr, "%s has a different size and no celestial WCS to regrid it.", bn);
        g_free(bn);
        return false;
    }
#pragma omp parallel for schedule(dynamic, 16)
    for (long y = 0; y < H; y++)
        for (long x = 0; x < W; x++) {
            double ra, dec, px, py;
            float v = NAN;
            if (pix_to_icrs(ref, (double)x, (double)y, &ra, &dec) && icrs_to_pix(si, ra, dec, &px, &py))
                v = sample_bilinear(s->data, si->width, si->height, px, py);
            out[y * W + x] = v;
        }
    return true;
}

static void fits_write_wcs2(fitsfile *fp, const FITSImage *o, int *st) {
    const char *proj = o->is_sin_proj ? "SIN" : "TAN";
    char c1[16], c2[16];
    snprintf(c1, sizeof(c1), "%s-%s", o->is_galactic ? "GLON" : "RA--", proj);
    snprintf(c2, sizeof(c2), "%s-%s", o->is_galactic ? "GLAT" : "DEC-", proj);
    double v;
    fits_update_key(fp, TSTRING, "CTYPE1", c1, NULL, st);
    fits_update_key(fp, TSTRING, "CTYPE2", c2, NULL, st);
    v = o->crval1; fits_update_key(fp, TDOUBLE, "CRVAL1", &v, NULL, st);
    v = o->crval2; fits_update_key(fp, TDOUBLE, "CRVAL2", &v, NULL, st);
    v = o->crpix1; fits_update_key(fp, TDOUBLE, "CRPIX1", &v, NULL, st);
    v = o->crpix2; fits_update_key(fp, TDOUBLE, "CRPIX2", &v, NULL, st);
    v = o->cd11; fits_update_key(fp, TDOUBLE, "CD1_1", &v, NULL, st);
    v = o->cd12; fits_update_key(fp, TDOUBLE, "CD1_2", &v, NULL, st);
    v = o->cd21; fits_update_key(fp, TDOUBLE, "CD2_1", &v, NULL, st);
    v = o->cd22; fits_update_key(fp, TDOUBLE, "CD2_2", &v, NULL, st);
    if (!o->is_galactic) {
        fits_update_key(fp, TSTRING, "RADESYS", "ICRS", NULL, st);
        v = 2000.0; fits_update_key(fp, TDOUBLE, "EQUINOX", &v, NULL, st);
    }
}

/* Per-channel keywords of an RGB cube */
void fits_write_rgb_keys(fitsfile *fp, const char *names[3], const char *units[3],
                         const double bmaj[3], const double bmin[3], const double bpa[3], int *st) {
    int t = 1;
    fits_update_key(fp, TLOGICAL, "BRWRGB", &t, "Brewer RGB cube: planes = red, green, blue", st);
    for (int c = 0; c < 3; c++) {
        char key[24];
        snprintf(key, sizeof(key), "BRWNAME%d", c + 1);
        fits_update_key_longstr(fp, key, names[c] ? names[c] : "", NULL, st);
        snprintf(key, sizeof(key), "BRWUNIT%d", c + 1);
        fits_update_key(fp, TSTRING, key, (char *)(units[c] ? units[c] : ""), NULL, st);
        if (bmaj && bmaj[c] > 0) {
            double v = bmaj[c] / 3600.0;
            snprintf(key, sizeof(key), "BRWBMAJ%d", c + 1);
            fits_update_key(fp, TDOUBLE, key, &v, "deg", st);
            v = (bmin[c] > 0 ? bmin[c] : bmaj[c]) / 3600.0;
            snprintf(key, sizeof(key), "BRWBMIN%d", c + 1);
            fits_update_key(fp, TDOUBLE, key, &v, "deg", st);
            v = bpa[c];
            snprintf(key, sizeof(key), "BRWBPA%d", c + 1);
            fits_update_key(fp, TDOUBLE, key, &v, "deg", st);
        }
    }
}

static void rgb_fill_models(RgbWin *w) {
    AppState *app = w->app;
    GtkStringList *sl = gtk_string_list_new(NULL);
    gtk_string_list_append(sl, "— none —");
    w->nmap = 1;
    w->map[0] = -1;
    for (int i = 0; i < app->nframes; i++) {
        Frame *g = &app->frames[app->order[i]];
        if (!frame_loaded(g) || !g->data) continue;
        char *bn = g_path_get_basename(g->img.filepath), lab[300];
        if (g->img.is_rgb) snprintf(lab, sizeof(lab), "%d: %s (%s)", i + 1, bn, kRgbNames[g->shown_slice]);
        else if (g->img.nslices > 1) snprintf(lab, sizeof(lab), "%d: %s (channel %ld)", i + 1, bn, g->shown_slice + 1);
        else snprintf(lab, sizeof(lab), "%d: %s", i + 1, bn);
        g_free(bn);
        gtk_string_list_append(sl, lab);
        w->map[w->nmap++] = g->slot;
    }
    for (int c = 0; c < 3; c++) {
        gtk_drop_down_set_model(GTK_DROP_DOWN(w->dd[c]), G_LIST_MODEL(sl));
        guint def = (guint)(c + 1 < w->nmap ? c + 1 : 0);        /* frames 1, 2, 3 by default */
        gtk_drop_down_set_selected(GTK_DROP_DOWN(w->dd[c]), def);
    }
    g_object_unref(sl);
}

static void on_rgb_create(GtkButton *b, gpointer u) {
    (void)b;
    RgbWin *w = u;
    AppState *app = w->app;
    Frame *src[3] = {NULL, NULL, NULL};
    int nsel = 0;
    for (int c = 0; c < 3; c++) {
        guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(w->dd[c]));
        if (i > 0 && (int)i < w->nmap) {
            Frame *g = &app->frames[w->map[i]];
            if (g->in_use && g->data) { src[c] = g; nsel++; }
        }
    }
    if (!nsel) { gtk_label_set_text(GTK_LABEL(w->status), "Choose at least one frame."); return; }
    int rc = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(w->ref_dd));
    Frame *ref = src[rc];
    for (int c = 0; !ref && c < 3; c++) ref = src[c];
    const FITSImage *ri = &ref->img;
    long W = ri->width, H = ri->height;
    size_t npx = (size_t)W * H;
    float *cube = malloc(3 * npx * sizeof(float));
    if (!cube) { gtk_label_set_text(GTK_LABEL(w->status), "Out of memory."); return; }
    char err[400] = "";
    for (int c = 0; c < 3; c++) {
        float *plane = cube + c * npx;
        if (!src[c]) { for (size_t i = 0; i < npx; i++) plane[i] = NAN; continue; }
        if (!rgb_resample(src[c], ri, plane, err, sizeof(err))) {
            free(cube);
            gtk_label_set_text(GTK_LABEL(w->status), err);
            return;
        }
    }
    /* channel metadata */
    const char *names[3], *units[3];
    char nbuf[3][300];
    double bmaj[3] = {0}, bmin[3] = {0}, bpa[3] = {0};
    for (int c = 0; c < 3; c++) {
        if (!src[c]) { names[c] = "(empty)"; units[c] = ""; continue; }
        char *bn = g_path_get_basename(src[c]->img.filepath);
        if (src[c]->img.nslices > 1)
            snprintf(nbuf[c], sizeof(nbuf[c]), "%s [%s %ld]", bn, src[c]->img.is_rgb ? "plane" : "channel", src[c]->shown_slice + 1);
        else snprintf(nbuf[c], sizeof(nbuf[c]), "%s", bn);
        g_free(bn);
        names[c] = nbuf[c];
        units[c] = src[c]->img.bunit;
        bmaj[c] = src[c]->img.bmaj_arcsec; bmin[c] = src[c]->img.bmin_arcsec; bpa[c] = src[c]->img.bpa_deg;
    }
    /* write the cube */
    char *dir = hips_cache_dir("rgb");
    GDateTime *now = g_date_time_new_now_local();
    char *ts = g_date_time_format(now, "%Y%m%d-%H%M%S");
    g_date_time_unref(now);
    char *fname = g_strdup_printf("rgb_%s.fits", ts);
    char *path = g_build_filename(dir, fname, NULL);
    g_free(ts); g_free(fname); g_free(dir);
    fitsfile *fp = NULL;
    int st = 0;
    char fn[PATH_MAX + 2];
    snprintf(fn, sizeof(fn), "!%s", path);
    g_mutex_lock(&g_fits_lock);
    long ax[3] = {W, H, 3};
    fits_create_file(&fp, fn, &st);
    fits_create_img(fp, FLOAT_IMG, 3, ax, &st);
    if (ri->has_wcs) fits_write_wcs2(fp, ri, &st);
    fits_update_key(fp, TSTRING, "BUNIT", (char *)(units[0] && units[0][0] ? units[0] : ""), "unit of the red plane", &st);
    fits_write_rgb_keys(fp, names, units, bmaj, bmin, bpa, &st);
    fits_update_key(fp, TSTRING, "ORIGIN", "Brewer RGB composition", NULL, &st);
    fits_write_history(fp, "Planes resampled (bilinear) onto the WCS grid of the reference channel", &st);
    fits_write_date(fp, &st);
    fits_write_img(fp, TFLOAT, 1, (LONGLONG)(3 * npx), cube, &st);
    int s2 = 0;
    fits_close_file(fp, &s2);
    g_mutex_unlock(&g_fits_lock);
    free(cube);
    if (st || s2) {
        char e[FLEN_STATUS];
        fits_get_errstatus(st ? st : s2, e);
        snprintf(err, sizeof(err), "Writing the RGB cube failed: %s", e);
        gtk_label_set_text(GTK_LABEL(w->status), err);
        g_free(path);
        return;
    }
    Frame *f = frame_new(app);
    if (f) {
        set_current_frame(app, f);
        open_fits_into(f, path);
        char msg[PATH_MAX + 64];
        snprintf(msg, sizeof(msg), "Created frame %d. Saved as %s", frame_number(app, f), path);
        gtk_label_set_text(GTK_LABEL(w->status), msg);
    } else gtk_label_set_text(GTK_LABEL(w->status), "No free frame (close one first).");
    g_free(path);
}

static void on_rgb_open_finish(GObject *src, GAsyncResult *res, gpointer user_data) {
    AppState *app = user_data;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path) return;
    Frame *f = frame_new(app);
    if (f) {
        set_current_frame(app, f);
        app->force_rgb = true;
        open_fits_into(f, path);
        app->force_rgb = false;
    }
    g_free(path);
}

static void on_rgb_open_cube(GtkButton *b, gpointer u) {
    (void)b;
    RgbWin *w = u;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Open a 3-plane FITS cube as RGB");
    static const char *const pats[] = {"*.fits", "*.fit", "*.fts", "*.FITS", "*.fits.gz", NULL};
    GListModel *flt = make_filters("FITS files", pats);
    gtk_file_dialog_set_filters(dlg, flt);
    g_object_unref(flt);
    gtk_file_dialog_open(dlg, GTK_WINDOW(w->app->window), NULL, on_rgb_open_finish, w->app);
    g_object_unref(dlg);
}

static void on_rgb_win_destroy(GtkWidget *wd, gpointer u) {
    (void)wd;
    RgbWin *w = u;
    w->app->rgb_win = NULL;
    g_free(w);
}

void on_rgb_clicked(GtkButton *btn, gpointer u) {
    (void)btn;
    AppState *app = u;
    if (app->rgb_win) {
        rgb_fill_models(app->rgb_win);
        gtk_window_present(GTK_WINDOW(app->rgb_win->win));
        return;
    }
    RgbWin *w = g_new0(RgbWin, 1);
    w->app = app;
    app->rgb_win = w;
    GtkWidget *win = gtk_window_new();
    add_close_keys(win);
    w->win = win;
    gtk_window_set_title(GTK_WINDOW(win), "RGB image");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_default_size(GTK_WINDOW(win), 480, -1);
    g_signal_connect(win, "destroy", G_CALLBACK(on_rgb_win_destroy), w);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(box, 14); gtk_widget_set_margin_bottom(box, 14);
    gtk_widget_set_margin_start(box, 14); gtk_widget_set_margin_end(box, 14);
    gtk_window_set_child(GTK_WINDOW(win), box);

    GtkWidget *intro = gtk_label_new("Combine loaded frames into a colour image, e.g. X-ray, optical and radio. "
                                     "Each channel uses the plane currently shown in its frame and is resampled "
                                     "onto the sky grid of the reference channel.");
    gtk_label_set_wrap(GTK_LABEL(intro), TRUE);
    gtk_label_set_xalign(GTK_LABEL(intro), 0);
    gtk_widget_add_css_class(intro, "dim-label");
    gtk_box_append(GTK_BOX(box), intro);

    GtkWidget *g = grid_new();
    static const char *const lbl[3] = {"Red", "Green", "Blue"};
    for (int c = 0; c < 3; c++) {
        w->dd[c] = gtk_drop_down_new(NULL, NULL);
        gtk_widget_set_hexpand(w->dd[c], TRUE);
        labeled(g, c, lbl[c], w->dd[c]);
    }
    static const char *const refs[] = {"Red channel", "Green channel", "Blue channel", NULL};
    w->ref_dd = gtk_drop_down_new_from_strings(refs);
    gtk_widget_set_tooltip_text(w->ref_dd, "Pixel grid (WCS, size, pixel scale) of the RGB image");
    labeled(g, 3, "Grid of", w->ref_dd);
    gtk_box_append(GTK_BOX(box), g);
    rgb_fill_models(w);

    w->status = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(w->status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(w->status), 0);
    gtk_label_set_selectable(GTK_LABEL(w->status), TRUE);
    gtk_box_append(GTK_BOX(box), w->status);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *open = gtk_button_new_with_label("Open RGB cube…");
    gtk_widget_set_tooltip_text(open, "Open a FITS cube with three planes (red, green, blue), e.g. saved by ds9 or Brewer");
    g_signal_connect(open, "clicked", G_CALLBACK(on_rgb_open_cube), w);
    GtkWidget *sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(sp, TRUE);
    GtkWidget *go = gtk_button_new_with_label("Create RGB frame");
    gtk_widget_add_css_class(go, "suggested-action");
    g_signal_connect(go, "clicked", G_CALLBACK(on_rgb_create), w);
    gtk_box_append(GTK_BOX(row), open);
    gtk_box_append(GTK_BOX(row), sp);
    gtk_box_append(GTK_BOX(row), go);
    gtk_box_append(GTK_BOX(box), row);
    gtk_window_present(GTK_WINDOW(win));
}

/* sidebar: channel being edited and its visibility */
void rgb_ui_sync(AppState *app) {
    Frame *f = app->cur;
    bool rgb = f && frame_loaded(f) && f->img.is_rgb;
    gtk_widget_set_visible(app->rgb_row, rgb);
    gtk_widget_set_sensitive(app->cmap_dd, !rgb);
    gtk_widget_set_sensitive(app->invert_check, !rgb);
    if (!rgb) return;
    bool was = app->ui_syncing;
    app->ui_syncing = true;
    long a = f->want_slice >= 0 ? f->want_slice : 0;
    for (int c = 0; c < 3; c++) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->rgb_btn[c]), c == a);
    if (f->data && f->shown_slice == a) {          /* limits / stretch of the active channel */
        gtk_drop_down_set_selected(GTK_DROP_DOWN(app->interval_dd), f->interval);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(app->stretch_dd), (guint)f->stretch);
    }
    if (a >= 0 && a < 3) {
        gtk_check_button_set_active(GTK_CHECK_BUTTON(app->rgb_show_check), f->rgb[a].on);
        gtk_label_set_text(GTK_LABEL(app->rgb_name_label), f->img.rgb_name[a]);
    }
    app->ui_syncing = was;
}

void on_rgb_chan_toggled(GtkToggleButton *b, gpointer u) {
    AppState *app = u;
    if (app->ui_syncing || !gtk_toggle_button_get_active(b) || !app->cur) return;
    int c = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "chan"));
    request_slice(app->cur, c);
    rgb_ui_sync(app);
}

void on_rgb_show_toggled(GtkCheckButton *b, gpointer u) {
    AppState *app = u;
    Frame *f = app->cur;
    if (app->ui_syncing || !f || !f->img.is_rgb) return;
    long a = f->want_slice;
    if (a < 0 || a > 2) return;
    f->rgb[a].on = gtk_check_button_get_active(b);
    gtk_widget_queue_draw(f->area);
}

