/* vectors.c — Vector overlay from an angle map (e.g. polarization angles).
 *
 * Angles are position angles, from north through east in the angle map's own sky frame (IAU
 * convention, as CARTA and casaviewer); a rotation offset is added (90° turns E-vectors into
 * magnetic-field orientations). Each vector is drawn
 * through its pixel of the angle map, oriented with that map's WCS, and placed on the displayed
 * image by sky position, so the two images may have different grids, projections and frames. */
#include "brewer.h"

#define VEC_DEFAULT_WIDTH 1.5

double nice_round(double v) {
    if (!(v > 0) || !isfinite(v)) return 1.0;
    double e = pow(10.0, floor(log10(v))), m = v / e;
    static const double steps[] = {1, 2, 2.5, 5, 10};
    double best = 1, bd = INFINITY;
    for (size_t i = 0; i < G_N_ELEMENTS(steps); i++)
        if (fabs(log(m / steps[i])) < bd) { bd = fabs(log(m / steps[i])); best = steps[i]; }
    return best * e;
}

static bool unit_is_radian(const char *bunit) {
    char l[72];
    str_lower(bunit, l, sizeof l);
    return strstr(l, "rad") != NULL;
}

long vectors_geometry(const FITSImage *aimg, const float *ang, const float *len, const FITSImage *disp,
                      const float *ddata, double dsigma, const VecParams *p, float **out, char *err, size_t n) {
    *out = NULL;
    long aw = aimg->width, ah = aimg->height;
    bool same;
    if (aimg->has_wcs && disp->has_wcs) same = wcs_same_grid(aimg, disp);
    else if (aw == disp->width && ah == disp->height) same = true;     /* no WCS: same pixels */
    else {
        snprintf(err, n, "The angle map and the image differ in size and %s no celestial WCS to match them.",
                 aimg->has_wcs ? "the image has" : "the angle map has");
        return -1;
    }
    bool rad = p->unit == VU_RAD || (p->unit == VU_AUTO && unit_is_radian(aimg->bunit));
    int step = MAX(1, p->step), off = step / 2;
    size_t cap = (size_t)(aw / step + 1) * (size_t)(ah / step + 1);
    float *seg = malloc(cap * 4 * sizeof(float));
    if (!seg) { snprintf(err, n, "Not enough memory for the vectors."); return -1; }
    bool cut = ddata && dsigma > 0 && isfinite(dsigma) && p->sigma_cut > 0;
    long k = 0;
    for (long j = off; j < ah; j += step)
        for (long i = off; i < aw; i += step) {
            double a = ang[j * aw + i];
            if (!isfinite(a)) continue;
            double scl = 1.0;
            if (len) {
                double v = len[j * aw + i];
                if (!isfinite(v) || v <= 0 || (isfinite(p->len_min) && v < p->len_min)) continue;
                scl = p->ref > 0 ? fmin(v / p->ref, 4.0) : 1.0;
            }
            double h = 0.5 * p->length * scl, pa = rad ? a * 180.0 / M_PI : a, dx, dy;
            pa += p->rot;
            if (!(h > 0) || !wcs_pa_direction(aimg, (double)i, (double)j, pa, &dx, &dy)) continue;
            double x0 = i - h * dx, y0 = j - h * dy, x1 = i + h * dx, y1 = j + h * dy, cx = i, cy = j;
            if (!same) {
                double ra, de;
                if (!pix_to_icrs(aimg, (double)i, (double)j, &ra, &de) || !icrs_to_pix(disp, ra, de, &cx, &cy) ||
                    !pix_to_icrs(aimg, x0, y0, &ra, &de) || !icrs_to_pix(disp, ra, de, &x0, &y0) ||
                    !pix_to_icrs(aimg, x1, y1, &ra, &de) || !icrs_to_pix(disp, ra, de, &x1, &y1))
                    continue;
            }
            if (cut) {
                long qx = lround(cx), qy = lround(cy);
                if (qx < 0 || qy < 0 || qx >= disp->width || qy >= disp->height) continue;
                float v = ddata[qy * disp->width + qx];
                if (!isfinite(v) || v < p->sigma_cut * dsigma) continue;
            }
            float *q = seg + 4 * k++;
            q[0] = (float)x0; q[1] = (float)y0; q[2] = (float)x1; q[3] = (float)y1;
        }
    *out = seg;
    return k;
}

/* -------------------------------------------------------------------------
 * The overlay of a frame
 * ------------------------------------------------------------------------- */
/* A round value near the 95th percentile of the positive values */
static double length_ref(const float *v, size_t n) {
    size_t stride = MAX(1, n / 200000), m = 0;
    float *s = malloc((n / stride + 1) * sizeof(float));
    if (!s) return 1.0;
    for (size_t i = 0; i < n; i += stride)
        if (isfinite(v[i]) && v[i] > 0) s[m++] = v[i];
    double r = 1.0;
    if (m) {
        qsort(s, m, sizeof(float), cmp_float);
        r = nice_round(s[(size_t)(0.95 * (m - 1))]);
    }
    free(s);
    return r;
}

static void free_maps(VecOverlay *v, bool angles, bool lengths) {
    if (angles) { free(v->ang); v->ang = NULL; image_free(&v->aimg); memset(&v->aimg, 0, sizeof v->aimg); }
    if (lengths) { free(v->len); v->len = NULL; image_free(&v->limg); memset(&v->limg, 0, sizeof v->limg); }
    free(v->seg);
    v->seg = NULL;
    v->nseg = 0;
    v->dirty = true;
}

void vectors_free(Frame *f) {
    if (!f->vec) return;
    free_maps(f->vec, true, true);
    g_free(f->vec);
    f->vec = NULL;
}

static bool read_map(const char *path, FITSImage *im, float **data, char *err, size_t n) {
    memset(im, 0, sizeof *im);
    if (!read_fits_header(path, im, err, n)) { image_free(im); return false; }
    *data = fits_read_first_plane(im, err, n);
    if (!*data) { image_free(im); return false; }
    return true;
}

bool vectors_load_angles(Frame *f, const char *path, char *err, size_t n) {
    FITSImage im;
    float *a;
    if (!read_map(path, &im, &a, err, n)) return false;
    bool first = !f->vec;
    if (first) {
        f->vec = g_new0(VecOverlay, 1);
        VecOverlay *v = f->vec;
        v->p.unit = VU_AUTO;
        v->p.len_min = NAN;
        double ps = im.has_wcs ? pixel_scale_arcsec(&im) : 0;    /* about one vector per beam */
        int step = im.bmaj_arcsec > 0 && ps > 0 ? (int)lround(sqrt(im.bmaj_arcsec * im.bmin_arcsec) / ps) : 0;
        v->p.step = step >= 2 ? MIN(step, 64) : (int)MAX(2, MAX(im.width, im.height) / 50);
        v->p.length = v->p.step;
        v->style.r = 1.0; v->style.g = 0.85; v->style.b = 0.2;
        v->style.width = VEC_DEFAULT_WIDTH;
    }
    VecOverlay *v = f->vec;
    bool keep_len = v->len && v->limg.width == im.width && v->limg.height == im.height;
    free_maps(v, true, !keep_len);
    v->aimg = im;
    v->ang = a;
    v->on = true;
    v->status[0] = 0;
    /* a hint when degrees are assumed but the values look like radians */
    if (!unit_is_radian(im.bunit) && v->p.unit == VU_AUTO) {
        double mx = 0;
        size_t np = (size_t)im.width * im.height, cnt = 0;
        for (size_t i = 0; i < np; i += MAX(1, np / 100000))
            if (isfinite(a[i])) { mx = fmax(mx, fabs(a[i])); cnt++; }
        if (cnt > 20 && mx <= 3.1416)
            snprintf(v->status, sizeof v->status, "All angles are within ±π: if they are radians, choose Radians.");
    }
    vectors_changed(f);
    return true;
}

bool vectors_load_lengths(Frame *f, const char *path, char *err, size_t n) {
    VecOverlay *v = f->vec;
    if (!v || !v->ang) { snprintf(err, n, "Open the angle map first."); return false; }
    FITSImage im;
    float *l;
    if (!read_map(path, &im, &l, err, n)) return false;
    if (im.width != v->aimg.width || im.height != v->aimg.height) {
        snprintf(err, n, "The length map is %ld × %ld; the angle map is %ld × %ld. They must match.", im.width,
                 im.height, v->aimg.width, v->aimg.height);
        free(l);
        image_free(&im);
        return false;
    }
    free_maps(v, false, true);
    v->limg = im;
    v->len = l;
    v->len_auto_ref = length_ref(l, (size_t)im.width * im.height);
    vectors_changed(f);
    return true;
}

void vectors_changed(Frame *f) {
    if (f->vec) f->vec->dirty = true;
    if (f->area) gtk_widget_queue_draw(f->area);
}

const float *vectors_segments(Frame *f, size_t *n) {
    VecOverlay *v = f->vec;
    *n = 0;
    if (!v || !v->ang || !frame_loaded(f)) return NULL;
    if (v->dirty || (v->p.sigma_cut > 0 && v->seg_data != f->data)) {
        free(v->seg);
        v->seg = NULL;
        v->nseg = 0;
        v->p.ref = v->ref_user > 0 ? v->ref_user : v->len_auto_ref;
        char err[200];
        float *seg;
        double sig = f->stats ? f->stats->clip_rms : NAN;
        long k = vectors_geometry(&v->aimg, v->ang, v->len ? v->len : NULL, &f->img, f->data, sig, &v->p, &seg, err,
                                  sizeof err);
        if (k < 0) snprintf(v->status, sizeof v->status, "%s", err);
        else {
            v->seg = seg;
            v->nseg = (size_t)k;
            if (!strstr(v->status, "radians")) snprintf(v->status, sizeof v->status, "%zu vectors", v->nseg);
        }
        v->seg_data = f->data;
        v->dirty = false;
        if (f == f->app->cur && f->app->vec_status_label)
            gtk_label_set_text(GTK_LABEL(f->app->vec_status_label), v->status);
    }
    *n = v->nseg;
    return v->seg;
}

bool vectors_legend(Frame *f, double *len_px, char *label, size_t n) {
    VecOverlay *v = f->vec;
    if (!v || !v->on || !v->len || !v->nseg) return false;
    double r = 1.0;
    if (v->aimg.has_wcs && f->img.has_wcs) {
        double pa = pixel_scale_arcsec(&v->aimg), pd = pixel_scale_arcsec(&f->img);
        if (pa > 0 && pd > 0) r = pa / pd;
    }
    *len_px = v->p.length * r;
    snprintf(label, n, "%g%s%.30s", v->p.ref, v->limg.bunit[0] ? " " : "", v->limg.bunit);
    return true;
}

void draw_vectors(cairo_t *cr, Frame *f, int W, int H) {
    VecOverlay *v = f->vec;
    if (!v || !v->on) return;
    size_t n;
    const float *s = vectors_segments(f, &n);
    if (!s || !n) return;
    double scale = base_scale_for(f, W, H) * f->view_zoom;
    double ox = W * 0.5 + f->view_pan_x - (f->img.width - 1) * 0.5 * scale;
    double oy = H * 0.5 + f->view_pan_y + (f->img.height - 1) * 0.5 * scale;
    cairo_save(cr);
    cairo_rectangle(cr, 0, 0, W, H);
    cairo_clip(cr);
    cairo_set_line_width(cr, v->style.width > 0 ? v->style.width : VEC_DEFAULT_WIDTH);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_source_rgba(cr, v->style.r, v->style.g, v->style.b, 0.95);
    cairo_new_path(cr);
    for (size_t i = 0; i < n; i++) {
        const float *q = s + 4 * i;
        double ax = ox + q[0] * scale, ay = oy - q[1] * scale, bx = ox + q[2] * scale, by = oy - q[3] * scale;
        if ((ax < -2 && bx < -2) || (ax > W + 2 && bx > W + 2) || (ay < -2 && by < -2) || (ay > H + 2 && by > H + 2))
            continue;
        cairo_move_to(cr, ax, ay);
        cairo_line_to(cr, bx, by);
    }
    cairo_stroke(cr);
    double lp;
    char lab[64];
    if (vectors_legend(f, &lp, lab, sizeof lab)) {      /* scale bar, lower right */
        double L = lp * scale;
        PangoLayout *pl = pango_cairo_create_layout(cr);
        PangoFontDescription *fd = pango_font_description_from_string("Sans 10");
        pango_layout_set_font_description(pl, fd);
        pango_font_description_free(fd);
        pango_layout_set_text(pl, lab, -1);
        int tw, th;
        pango_layout_get_pixel_size(pl, &tw, &th);
        double bw = fmax(L, tw) + 16, bh = th + 18, bx = W - bw - 10, by = H - bh - 10;
        cairo_set_source_rgba(cr, 0, 0, 0, 0.55);
        cairo_rectangle(cr, bx, by, bw, bh);
        cairo_fill(cr);
        cairo_set_source_rgb(cr, v->style.r, v->style.g, v->style.b);
        cairo_move_to(cr, bx + (bw - L) / 2, by + 8);
        cairo_line_to(cr, bx + (bw + L) / 2, by + 8);
        cairo_stroke(cr);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_move_to(cr, bx + (bw - tw) / 2, by + 12);
        pango_cairo_show_layout(cr, pl);
        g_object_unref(pl);
    }
    cairo_restore(cr);
}

/* -------------------------------------------------------------------------
 * Panel
 * ------------------------------------------------------------------------- */
static void set_entry_num(GtkWidget *e, double v) {
    char buf[32] = "";
    if (isfinite(v) && v != 0) snprintf(buf, sizeof buf, "%g", v);
    gtk_editable_set_text(GTK_EDITABLE(e), buf);
}

void vectors_ui_sync(AppState *app) {
    if (!app->vec_check) return;
    Frame *f = app->cur;
    VecOverlay *v = f ? f->vec : NULL;
    bool was = app->ui_syncing;
    app->ui_syncing = true;
    bool has = v && v->ang;
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->vec_check), has && v->on);
    char *an = has ? image_display_name(&v->aimg) : NULL, *ln = v && v->len ? image_display_name(&v->limg) : NULL;
    gtk_label_set_text(GTK_LABEL(app->vec_file_label), an ? an : "none");
    gtk_label_set_text(GTK_LABEL(app->vec_len_label), ln ? ln : "constant");
    g_free(an);
    g_free(ln);
    gtk_widget_set_sensitive(app->vec_clear_btn, has);
    gtk_widget_set_sensitive(app->vec_len_open_btn, has);
    gtk_widget_set_sensitive(app->vec_len_clear_btn, v && v->len);
    gtk_widget_set_sensitive(app->vec_opts, has);
    gtk_widget_set_sensitive(app->vec_ref_entry, v && v->len);
    gtk_widget_set_sensitive(app->vec_min_entry, v && v->len);
    if (v) {
        gtk_drop_down_set_selected(GTK_DROP_DOWN(app->vec_unit_dd), (guint)v->p.unit);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->vec_rot_spin), v->p.rot);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->vec_step_spin), v->p.step);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->vec_size_spin), v->p.length);
        set_entry_num(app->vec_ref_entry, v->ref_user);
        set_entry_num(app->vec_min_entry, v->p.len_min);
        set_entry_num(app->vec_sigma_entry, v->p.sigma_cut);
        color_button_set(app->vec_color_btn, v->style.r, v->style.g, v->style.b);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->vec_width_spin), v->style.width > 0 ? v->style.width : VEC_DEFAULT_WIDTH);
    }
    char ph[64] = "auto";
    if (v && v->len) snprintf(ph, sizeof ph, "auto: %g", v->len_auto_ref);
    gtk_entry_set_placeholder_text(GTK_ENTRY(app->vec_ref_entry), ph);
    gtk_label_set_text(GTK_LABEL(app->vec_status_label), v ? v->status : "");
    app->ui_syncing = was;
}

static double entry_num(GtkWidget *e, double empty) {
    const char *t = gtk_editable_get_text(GTK_EDITABLE(e));
    char *end;
    double v = g_ascii_strtod(t, &end);
    return end != t && isfinite(v) ? v : empty;
}

void on_vec_param_changed(GtkWidget *w, gpointer u) {
    (void)w;
    AppState *app = u;
    Frame *f = app->cur;
    if (app->ui_syncing || !f || !f->vec) return;
    VecOverlay *v = f->vec;
    v->p.unit = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(app->vec_unit_dd));
    v->p.rot = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->vec_rot_spin));
    v->p.step = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(app->vec_step_spin));
    v->p.length = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->vec_size_spin));
    v->ref_user = entry_num(app->vec_ref_entry, 0);
    v->p.len_min = entry_num(app->vec_min_entry, NAN);
    v->p.sigma_cut = entry_num(app->vec_sigma_entry, 0);
    const GdkRGBA *c = gtk_color_dialog_button_get_rgba(GTK_COLOR_DIALOG_BUTTON(app->vec_color_btn));
    v->style.r = c->red; v->style.g = c->green; v->style.b = c->blue;
    v->style.width = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->vec_width_spin));
    if (strstr(v->status, "radians") && v->p.unit != VU_AUTO) v->status[0] = 0;
    vectors_changed(f);
}

void on_vec_param_notify(GObject *o, GParamSpec *ps, gpointer u) { (void)ps; on_vec_param_changed(GTK_WIDGET(o), u); }

void on_vec_toggled(GtkCheckButton *b, gpointer u) {
    AppState *app = u;
    Frame *f = app->cur;
    if (app->ui_syncing || !f) return;
    if (!f->vec || !f->vec->ang) {                    /* nothing loaded yet: ask for the angle map */
        if (gtk_check_button_get_active(b)) {
            vectors_ui_sync(app);
            on_vec_open_clicked(NULL, app);
        }
        return;
    }
    f->vec->on = gtk_check_button_get_active(b);
    gtk_widget_queue_draw(f->area);
}

typedef struct { AppState *app; int slot, gen; bool lengths; } VecOpen;

static void on_vec_open_finish(GObject *src, GAsyncResult *res, gpointer u) {
    VecOpen *o = u;
    AppState *app = o->app;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    Frame *f = &app->frames[o->slot];
    if (file && f->in_use && f->file_gen == o->gen && frame_loaded(f)) {
        char *path = g_file_get_path(file), err[300] = "";
        bool ok = o->lengths ? vectors_load_lengths(f, path, err, sizeof err) : vectors_load_angles(f, path, err, sizeof err);
        if (!ok && f->vec) snprintf(f->vec->status, sizeof f->vec->status, "%s", err);
        if (f == app->cur) {
            vectors_ui_sync(app);
            if (!ok) gtk_label_set_text(GTK_LABEL(app->vec_status_label), err);
        }
        g_free(path);
    }
    if (file) g_object_unref(file);
    g_free(o);
}

static void vec_open(AppState *app, bool lengths) {
    if (!frame_loaded(app->cur)) return;
    VecOpen *o = g_new0(VecOpen, 1);
    o->app = app;
    o->slot = app->cur->slot;
    o->gen = app->cur->file_gen;
    o->lengths = lengths;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, lengths ? "Vector lengths: a map on the angle map's grid (e.g. polarized intensity)"
                                           : "Vector angles: a FITS map of position angles (e.g. polarization angle)");
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, "FITS images");
    gtk_file_filter_add_pattern(ff, "*.fits");
    gtk_file_filter_add_pattern(ff, "*.fit");
    gtk_file_filter_add_pattern(ff, "*.fts");
    gtk_file_filter_add_pattern(ff, "*.fits.gz");
    gtk_file_filter_add_pattern(ff, "*.FITS");
    GListStore *fl = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(fl, ff);
    gtk_file_dialog_set_filters(dlg, G_LIST_MODEL(fl));
    g_object_unref(fl);
    g_object_unref(ff);
    if (app->cur->img.filepath[0]) {
        char *dir = g_path_get_dirname(app->cur->img.filepath);
        GFile *d = g_file_new_for_path(dir);
        gtk_file_dialog_set_initial_folder(dlg, d);
        g_object_unref(d);
        g_free(dir);
    }
    gtk_file_dialog_open(dlg, GTK_WINDOW(app->window), NULL, on_vec_open_finish, o);
    g_object_unref(dlg);
}

void on_vec_open_clicked(GtkButton *b, gpointer u) { (void)b; vec_open(u, false); }
void on_vec_len_open_clicked(GtkButton *b, gpointer u) { (void)b; vec_open(u, true); }

void on_vec_clear_clicked(GtkButton *b, gpointer u) {
    (void)b;
    AppState *app = u;
    if (!app->cur) return;
    vectors_free(app->cur);
    vectors_ui_sync(app);
    gtk_widget_queue_draw(app->cur->area);
}

void on_vec_len_clear_clicked(GtkButton *b, gpointer u) {
    (void)b;
    AppState *app = u;
    Frame *f = app->cur;
    if (!f || !f->vec) return;
    free_maps(f->vec, false, true);
    vectors_ui_sync(app);
    vectors_changed(f);
}
