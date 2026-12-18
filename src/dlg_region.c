/* dlg_region.c — Region dialog: exact centre and size. */
#include "brewer.h"

/* =========================================================================
 * Region dialog: exact centre and size of the selected region, in ICRS,
 * FK5 J2000, FK4 B1950, Galactic or image pixels (double-click a region)
 * ========================================================================= */

static const char *const kCsNames[] = {"ICRS", "FK5 (J2000)", "FK4 (B1950)", "Galactic", "Image (pixels)", NULL};
static const char *const kSizeUnits[] = {"arcsec", "arcmin", "deg", "pixels", NULL};
enum { SU_ARCSEC = 0, SU_ARCMIN, SU_DEG, SU_PIX };

static DS9Region *regdlg_target(RegDlg *d, Frame **pf) {
    AppState *app = d->app;
    Frame *f = app->cur;
    if (!f || !f->data || f->selected_region < 0 || f->selected_region >= f->num_regions) return NULL;
    if (pf) *pf = f;
    return &f->regions[f->selected_region];
}

static void regdlg_signature(const DS9Region *r, double s[8]) {
    s[0] = r->cx; s[1] = r->cy; s[2] = r->r1; s[3] = r->r2; s[4] = r->angle_deg; s[5] = r->type;
    s[6] = r->type == REG_ANNULUS ? r->ann_n : (r->poly_n > 0 ? r->poly_x[0] : 0);
    s[7] = r->role;
}

/* pixels per chosen size unit */
static double regdlg_unit_px(const FITSImage *im, int unit) {
    double ps = im->has_wcs ? pixel_scale_arcsec(im) : 0;
    switch (unit) {
    case SU_ARCSEC: return ps > 0 ? 1.0 / ps : 1.0;
    case SU_ARCMIN: return ps > 0 ? 60.0 / ps : 1.0;
    case SU_DEG:    return ps > 0 ? 3600.0 / ps : 1.0;
    default:        return 1.0;
    }
}

void fmt_hms(double deg, bool hours, char *buf, size_t n) {
    double v = hours ? deg / 15.0 : fabs(deg);
    if (hours) { v = fmod(v, 24.0); if (v < 0) v += 24.0; }
    int a = (int)floor(v);
    double rem = (v - a) * 60.0;
    int b = (int)floor(rem);
    double c = (rem - b) * 60.0;
    int prec = hours ? 4 : 3;
    double lim = 60.0 - 0.5 * pow(10.0, -prec);
    if (c >= lim) { c = 0; b++; }
    if (b >= 60) { b = 0; a++; }
    if (hours) snprintf(buf, n, "%02d:%02d:%0*.*f", a % 24, b, prec + 3, prec, c);
    else snprintf(buf, n, "%c%02d:%02d:%0*.*f", deg < 0 ? '-' : '+', a, b, prec + 3, prec, c);
}

/* "10:00:28.6", "10h00m28.6s", "10 00 28.6", "+02d13m17s", "150.1193" (degrees) */
bool parse_sky_value(const char *in, bool ra_hours, double *deg) {
    char buf[96];
    snprintf(buf, sizeof(buf), "%s", in);
    g_strstrip(buf);
    if (!buf[0]) return false;
    bool sexa = false;
    for (char *p = buf; *p; p++)
        if (strchr("hdms:' \"", *p)) sexa = true;
    if (!sexa) {
        char *end = NULL;
        double v = g_ascii_strtod(buf, &end);
        if (end == buf) return false;
        while (*end && g_ascii_isspace(*end)) end++;
        if (*end == '\xc2' || !strncmp(end, "°", strlen("°"))) end += strlen("°");
        if (*end) return false;
        *deg = v;
        return isfinite(v);
    }
    /* normalise separators, then read up to three numbers */
    char norm[96];
    size_t k = 0;
    for (const char *p = buf; *p && k + 1 < sizeof(norm); p++) {
        if (strchr("hdms:'\" ", *p)) { if (k && norm[k - 1] != ' ') norm[k++] = ' '; }
        else if ((unsigned char)*p >= 0x80) { if (k && norm[k - 1] != ' ') norm[k++] = ' '; }   /* °, ′, ″ */
        else norm[k++] = *p;
    }
    norm[k] = 0;
    const char *p = norm;
    while (*p == ' ') p++;
    bool neg = *p == '-';
    if (*p == '-' || *p == '+') p++;
    double part[3] = {0, 0, 0};
    int np = 0;
    while (*p && np < 3) {
        char *end = NULL;
        double v = g_ascii_strtod(p, &end);
        if (end == p) return false;
        part[np++] = v;
        p = end;
        while (*p == ' ') p++;
    }
    if (*p || np == 0) return false;
    double v = fabs(part[0]) + part[1] / 60.0 + part[2] / 3600.0;
    if (ra_hours) v *= 15.0;
    *deg = neg ? -v : v;
    return true;
}

static void regdlg_set_visible(GtkWidget *l, GtkWidget *e, bool v) {
    gtk_widget_set_visible(l, v);
    gtk_widget_set_visible(e, v);
}

/* Fill the fields from the region, in the chosen system and units */
static void regdlg_load(RegDlg *d) {
    Frame *f = NULL;
    DS9Region *r = regdlg_target(d, &f);
    d->loading = true;
    gtk_widget_set_sensitive(d->apply_btn, r != NULL);
    if (!r) {
        gtk_window_set_title(GTK_WINDOW(d->win), "Region");
        gtk_label_set_text(GTK_LABEL(d->status), "No region selected: click or double-click a region.");
        gtk_widget_set_visible(d->act_row, FALSE);
        d->slot = -1;
        d->loading = false;
        return;
    }
    d->slot = f->slot;
    d->idx = f->selected_region;
    snprintf(d->rname, sizeof(d->rname), "%s", r->name);
    regdlg_signature(r, d->sig);
    const FITSImage *im = &f->img;
    char title[120];
    char lbl[80];
    snprintf(title, sizeof(title), "Region · %s", region_label(f, r, lbl, sizeof(lbl)));
    gtk_window_set_title(GTK_WINDOW(d->win), title);
    gtk_editable_set_text(GTK_EDITABLE(d->name_e), r->name);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(d->role_dd), r->role == ROLE_BACKGROUND ? 1 : 0);
    gtk_widget_set_visible(d->role_dd, r->type != REG_LINE);      /* source/background means nothing for a line */
    {                                                              /* analysis buttons */
        bool closed = r->type != REG_LINE && r->type != REG_ANNULUS;
        bool cube = im->nslices > 1 && !im->is_rgb;
        gtk_widget_set_visible(d->spec_btn, r->type != REG_LINE && cube);
        gtk_widget_set_visible(d->prof_btn, r->type == REG_LINE || r->type == REG_ANNULUS);
        gtk_widget_set_tooltip_text(d->prof_btn, r->type == REG_LINE
            ? "Pixel values along the line"
            : "Radial profile: mean, standard deviation or median of the finite pixels in each ring");
        if (d->fit_btn) gtk_widget_set_visible(d->fit_btn, closed);
        gtk_widget_set_visible(d->act_row, gtk_widget_get_visible(d->spec_btn) || gtk_widget_get_visible(d->prof_btn) ||
                                               (d->fit_btn && gtk_widget_get_visible(d->fit_btn)));
    }

    /* systems available */
    int cs = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(d->sys_dd));
    if (!im->has_wcs && cs != CS_IMAGE) { cs = CS_IMAGE; gtk_drop_down_set_selected(GTK_DROP_DOWN(d->sys_dd), CS_IMAGE); }
    gtk_widget_set_sensitive(d->sys_dd, im->has_wcs);
    int fmt = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(d->fmt_dd));
    bool sky = cs != CS_IMAGE;
    gtk_widget_set_sensitive(d->fmt_dd, sky && cs != CS_GAL);
    if (cs == CS_GAL) fmt = 1;
    int unit = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(d->unit_dd));
    if (!im->has_wcs && unit != SU_PIX) { unit = SU_PIX; gtk_drop_down_set_selected(GTK_DROP_DOWN(d->unit_dd), SU_PIX); }
    gtk_widget_set_sensitive(d->unit_dd, im->has_wcs);

    /* centre */
    double cx, cy;
    region_centre(r, &cx, &cy);
    char a[64], b[64];
    if (!sky) {
        gtk_label_set_text(GTK_LABEL(d->c1_l), "x (pixel)");
        gtk_label_set_text(GTK_LABEL(d->c2_l), "y (pixel)");
        snprintf(a, sizeof(a), "%.3f", cx + 1.0);
        snprintf(b, sizeof(b), "%.3f", cy + 1.0);
    } else {
        double ra, dec, lon, lat;
        pix_to_icrs(im, cx, cy, &ra, &dec);
        icrs_to_sys(cs, ra, dec, &lon, &lat);
        gtk_label_set_text(GTK_LABEL(d->c1_l), cs == CS_GAL ? "l" : (fmt == 0 ? "RA (h:m:s)" : "RA (deg)"));
        gtk_label_set_text(GTK_LABEL(d->c2_l), cs == CS_GAL ? "b" : (fmt == 0 ? "Dec (d:m:s)" : "Dec (deg)"));
        if (fmt == 0) { fmt_hms(lon, true, a, sizeof(a)); fmt_hms(lat, false, b, sizeof(b)); }
        else { snprintf(a, sizeof(a), "%.8f", lon); snprintf(b, sizeof(b), "%+.8f", lat); }
    }
    gtk_editable_set_text(GTK_EDITABLE(d->c1_e), a);
    gtk_editable_set_text(GTK_EDITABLE(d->c2_e), b);

    /* size */
    double upx = regdlg_unit_px(im, unit);          /* pixels per unit */
    const char *un = kSizeUnits[unit];
    char l1[64] = "", l2[64] = "", v1[48] = "", v2[48] = "";
    bool show2 = false, showang = false, shown = false, show1 = true;
    switch (r->type) {
    case REG_CIRCLE:
        snprintf(l1, sizeof(l1), "Radius (%s)", un);
        snprintf(v1, sizeof(v1), "%.6g", r->r1 / upx);
        break;
    case REG_ELLIPSE:
        snprintf(l1, sizeof(l1), "Semi-major (%s)", un);
        snprintf(l2, sizeof(l2), "Semi-minor (%s)", un);
        snprintf(v1, sizeof(v1), "%.6g", r->r1 / upx);
        snprintf(v2, sizeof(v2), "%.6g", r->r2 / upx);
        show2 = showang = true;
        break;
    case REG_RECT:
        snprintf(l1, sizeof(l1), "Width (%s)", un);
        snprintf(l2, sizeof(l2), "Height (%s)", un);
        snprintf(v1, sizeof(v1), "%.6g", 2.0 * r->r1 / upx);
        snprintf(v2, sizeof(v2), "%.6g", 2.0 * r->r2 / upx);
        show2 = showang = true;
        break;
    case REG_ANNULUS:
        snprintf(l1, sizeof(l1), "Inner radius (%s)", un);
        snprintf(l2, sizeof(l2), "Outer radius (%s)", un);
        snprintf(v1, sizeof(v1), "%.6g", r->ann_r[0] / upx);
        snprintf(v2, sizeof(v2), "%.6g", r->ann_r[r->ann_n - 1] / upx);
        show2 = shown = true;
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->n_spin), r->ann_n - 1);
        break;
    case REG_LINE:
        snprintf(l1, sizeof(l1), "Length (%s)", un);
        snprintf(v1, sizeof(v1), "%.6g", 2.0 * r->r1 / upx);
        showang = true;
        break;
    default:
        show1 = false;
        break;
    }
    gtk_label_set_text(GTK_LABEL(d->s1_l), l1);
    gtk_label_set_text(GTK_LABEL(d->s2_l), l2);
    gtk_editable_set_text(GTK_EDITABLE(d->s1_e), v1);
    gtk_editable_set_text(GTK_EDITABLE(d->s2_e), v2);
    regdlg_set_visible(d->s1_l, d->s1_e, show1);
    regdlg_set_visible(d->s2_l, d->s2_e, show2);
    regdlg_set_visible(d->ang_l, d->ang_e, showang);
    regdlg_set_visible(d->n_l, d->n_spin, shown);
    gtk_widget_set_visible(d->unit_dd, show1);
    char ang[32];
    snprintf(ang, sizeof(ang), "%.4g", r->angle_deg);
    gtk_editable_set_text(GTK_EDITABLE(d->ang_e), ang);

    const char *note = "";
    char lnote[400];
    if (r->type == REG_LINE) {             /* show the two ends in the chosen system */
        double e[4], p1, p2;
        line_ends(r, &e[0], &e[1], &e[2], &e[3]);
        char s[2][2][48];
        for (int k = 0; k < 2; k++) {
            if (!sky) {
                snprintf(s[k][0], 48, "%.2f", e[2 * k] + 1.0);
                snprintf(s[k][1], 48, "%.2f", e[2 * k + 1] + 1.0);
                continue;
            }
            double ra, dec;
            pix_to_icrs(im, e[2 * k], e[2 * k + 1], &ra, &dec);
            icrs_to_sys(cs, ra, dec, &p1, &p2);
            if (fmt == 0 && cs != CS_GAL) { fmt_hms(p1, true, s[k][0], 48); fmt_hms(p2, false, s[k][1], 48); }
            else { snprintf(s[k][0], 48, "%.6f", p1); snprintf(s[k][1], 48, "%+.6f", p2); }
        }
        snprintf(lnote, sizeof(lnote), "Line: centre = midpoint; angle from the image x axis, counter-clockwise.\n"
                 "Start  %s  %s\nEnd    %s  %s", s[0][0], s[0][1], s[1][0], s[1][1]);
        note = lnote;
    } else if (r->type == REG_POLYGON) note = "Polygon: the centre (area centroid) moves all vertices; the shape is kept.";
    else if (showang) note = "Angle in degrees from the image x axis, counter-clockwise (as in ds9).";
    else if (r->type == REG_ANNULUS) note = "Rings of equal width between the inner and outer radius.";
    gtk_label_set_text(GTK_LABEL(d->note), note);
    char st[160];
    if (sky && cs == CS_FK4)
        snprintf(st, sizeof(st), "FK4: equinox and epoch B1950 (E-terms of aberration included).");
    else snprintf(st, sizeof(st), "%s", sky ? "" : "Pixels are 1-based (FITS / ds9 convention).");
    gtk_label_set_text(GTK_LABEL(d->status), st);
    d->loading = false;
}

static void regdlg_error(RegDlg *d, const char *msg) {
    char m[256];
    snprintf(m, sizeof(m), "⚠ %s", msg);
    gtk_label_set_text(GTK_LABEL(d->status), m);
}

static void on_regdlg_apply(GtkButton *b, gpointer u) {
    (void)b;
    RegDlg *d = u;
    Frame *f = NULL;
    DS9Region *r = regdlg_target(d, &f);
    if (!r || f->slot != d->slot || f->selected_region != d->idx || strcmp(r->name, d->rname)) {
        regdlg_error(d, "The region changed or was deleted; the dialog now shows the selected one.");
        regdlg_load(d);
        return;
    }
    const FITSImage *im = &f->img;
    int cs = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(d->sys_dd));
    int fmt = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(d->fmt_dd));
    int unit = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(d->unit_dd));
    if (!im->has_wcs) { cs = CS_IMAGE; unit = SU_PIX; }
    (void)fmt;
    /* centre */
    const char *t1 = gtk_editable_get_text(GTK_EDITABLE(d->c1_e)), *t2 = gtk_editable_get_text(GTK_EDITABLE(d->c2_e));
    double ncx, ncy;
    if (cs == CS_IMAGE) {
        char *e1 = NULL, *e2 = NULL;
        double x = g_ascii_strtod(t1, &e1), y = g_ascii_strtod(t2, &e2);
        if (e1 == t1 || e2 == t2 || !isfinite(x) || !isfinite(y)) { regdlg_error(d, "Centre: give pixel coordinates x and y."); return; }
        ncx = x - 1.0; ncy = y - 1.0;
    } else {
        double lon, lat, ra, dec;
        if (!parse_sky_value(t1, cs != CS_GAL, &lon)) { regdlg_error(d, cs == CS_GAL ? "Cannot read l (degrees)." : "Cannot read RA (h:m:s or degrees)."); return; }
        if (!parse_sky_value(t2, false, &lat) || fabs(lat) > 90.0) { regdlg_error(d, cs == CS_GAL ? "Cannot read b (degrees, |b| ≤ 90)." : "Cannot read Dec (d:m:s or degrees, |Dec| ≤ 90)."); return; }
        sys_to_icrs(cs, lon, lat, &ra, &dec);
        if (!icrs_to_pix(im, ra, dec, &ncx, &ncy)) { regdlg_error(d, "That position cannot be projected onto this image."); return; }
    }
    /* size */
    double upx = regdlg_unit_px(im, unit);
    double s1 = 0, s2 = 0, ang = r->angle_deg;
    int nrings = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->n_spin));
    if (r->type != REG_POLYGON) {
        char *e = NULL;
        const char *v = gtk_editable_get_text(GTK_EDITABLE(d->s1_e));
        s1 = g_ascii_strtod(v, &e);
        if (e == v || !isfinite(s1)) { regdlg_error(d, "Cannot read the size."); return; }
        if (gtk_widget_get_visible(d->s2_e)) {
            v = gtk_editable_get_text(GTK_EDITABLE(d->s2_e));
            s2 = g_ascii_strtod(v, &e);
            if (e == v || !isfinite(s2)) { regdlg_error(d, "Cannot read the second size."); return; }
        }
        if (gtk_widget_get_visible(d->ang_e)) {
            v = gtk_editable_get_text(GTK_EDITABLE(d->ang_e));
            ang = g_ascii_strtod(v, &e);
            if (e == v || !isfinite(ang)) { regdlg_error(d, "Cannot read the angle."); return; }
        }
        s1 *= upx;
        s2 *= upx;
        bool ok = true;
        switch (r->type) {
        case REG_ANNULUS: ok = s1 >= 0 && s2 > s1; break;
        case REG_CIRCLE:  ok = s1 > 0; break;
        case REG_LINE:    ok = s1 > 0; break;
        default:          ok = s1 > 0 && s2 > 0; break;
        }
        if (!ok) {
            regdlg_error(d, r->type == REG_ANNULUS ? "Sizes: 0 ≤ inner radius < outer radius." : "Sizes must be positive.");
            return;
        }
    }
    regions_checkpoint(f);
    /* name and role */
    char nm[64];
    snprintf(nm, sizeof(nm), "%s", gtk_editable_get_text(GTK_EDITABLE(d->name_e)));
    g_strstrip(nm);
    for (char *p = nm; *p; p++) if (*p == '{') *p = '('; else if (*p == '}') *p = ')';
    snprintf(r->name, sizeof(r->name), "%s", nm);                 /* empty: the region has no name */
    r->role = gtk_drop_down_get_selected(GTK_DROP_DOWN(d->role_dd)) == 1 ? ROLE_BACKGROUND : ROLE_SOURCE;
    /* geometry */
    double ocx, ocy;
    region_centre(r, &ocx, &ocy);
    switch (r->type) {
    case REG_CIRCLE:  r->cx = ncx; r->cy = ncy; r->r1 = s1; break;
    case REG_ELLIPSE: r->cx = ncx; r->cy = ncy; r->r1 = s1; r->r2 = s2; r->angle_deg = ang; break;
    case REG_RECT:    r->cx = ncx; r->cy = ncy; r->r1 = 0.5 * s1; r->r2 = 0.5 * s2; r->angle_deg = ang; break;
    case REG_ANNULUS: r->cx = ncx; r->cy = ncy; annulus_set_equal(r, s1, s2, nrings); break;
    case REG_LINE:    r->cx = ncx; r->cy = ncy; r->r1 = 0.5 * s1; r->angle_deg = ang; break;
    default:          translate_region(r, ncx - ocx, ncy - ocy); break;
    }
    region_prepare(r);
    snprintf(d->rname, sizeof(d->rname), "%s", r->name);
    recalc_fluxes(f);
    gtk_widget_queue_draw(f->area);
    regdlg_load(d);
    gtk_label_set_text(GTK_LABEL(d->status), "Applied.");
}

static void on_regdlg_view_changed(GObject *o, GParamSpec *ps, gpointer u) {
    (void)o; (void)ps;
    RegDlg *d = u;
    if (!d->loading) regdlg_load(d);
}

static void on_regdlg_destroy(GtkWidget *w, gpointer u) {
    (void)w;
    RegDlg *d = u;
    d->app->regdlg_cs = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(d->sys_dd));
    d->app->regdlg_fmt = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(d->fmt_dd));
    d->app->regdlg_unit = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(d->unit_dd));
    d->app->regdlg = NULL;
    g_free(d);
}

/* Follow the selection; refill only if the region or its geometry changed */
void regdlg_sync(AppState *app) {
    RegDlg *d = app->regdlg;
    if (!d) return;
    Frame *f = NULL;
    DS9Region *r = regdlg_target(d, &f);
    if (!r) { if (d->slot >= 0) regdlg_load(d); return; }
    double s[8];
    regdlg_signature(r, s);
    if (f->slot != d->slot || f->selected_region != d->idx || strcmp(r->name, d->rname) || memcmp(s, d->sig, sizeof(s)))
        regdlg_load(d);
}

static GtkWidget *regdlg_key(const char *t) {
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_widget_add_css_class(l, "dim-label");
    return l;
}

void open_region_dialog(AppState *app) {
    if (app->regdlg) { regdlg_load(app->regdlg); gtk_window_present(GTK_WINDOW(app->regdlg->win)); return; }
    RegDlg *d = g_new0(RegDlg, 1);
    d->app = app;
    d->slot = -1;
    app->regdlg = d;
    GtkWidget *win = gtk_window_new();
    add_close_keys(win);
    d->win = win;
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_default_size(GTK_WINDOW(win), 420, -1);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    g_signal_connect(win, "destroy", G_CALLBACK(on_regdlg_destroy), d);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(box, 14); gtk_widget_set_margin_bottom(box, 14);
    gtk_widget_set_margin_start(box, 14); gtk_widget_set_margin_end(box, 14);
    gtk_window_set_child(GTK_WINDOW(win), box);

    GtkWidget *g = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(g), 6);
    gtk_grid_set_column_spacing(GTK_GRID(g), 10);
    int r = 0;
    d->name_e = gtk_entry_new();
    gtk_widget_set_hexpand(d->name_e, TRUE);
    static const char *const roles[] = {"Source", "Background", NULL};
    d->role_dd = gtk_drop_down_new_from_strings(roles);
    gtk_grid_attach(GTK_GRID(g), regdlg_key("Name"), 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->name_e, 1, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->role_dd, 2, r++, 1, 1);

    d->sys_dd = gtk_drop_down_new_from_strings(kCsNames);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(d->sys_dd), CS_ICRS);
    static const char *const fmts[] = {"Sexagesimal", "Degrees", NULL};
    d->fmt_dd = gtk_drop_down_new_from_strings(fmts);
    gtk_grid_attach(GTK_GRID(g), regdlg_key("System"), 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->sys_dd, 1, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->fmt_dd, 2, r++, 1, 1);

    d->c1_l = regdlg_key("RA");
    d->c2_l = regdlg_key("Dec");
    d->c1_e = gtk_entry_new();
    d->c2_e = gtk_entry_new();
    gtk_widget_add_css_class(d->c1_e, "mono");
    gtk_widget_add_css_class(d->c2_e, "mono");
    gtk_grid_attach(GTK_GRID(g), d->c1_l, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->c1_e, 1, r++, 2, 1);
    gtk_grid_attach(GTK_GRID(g), d->c2_l, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->c2_e, 1, r++, 2, 1);

    d->unit_dd = gtk_drop_down_new_from_strings(kSizeUnits);
    d->s1_l = regdlg_key("Radius");
    d->s1_e = gtk_entry_new();
    gtk_widget_add_css_class(d->s1_e, "mono");
    gtk_grid_attach(GTK_GRID(g), d->s1_l, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->s1_e, 1, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->unit_dd, 2, r++, 1, 1);
    d->s2_l = regdlg_key("");
    d->s2_e = gtk_entry_new();
    gtk_widget_add_css_class(d->s2_e, "mono");
    gtk_grid_attach(GTK_GRID(g), d->s2_l, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->s2_e, 1, r++, 1, 1);
    d->ang_l = regdlg_key("Angle (°)");
    d->ang_e = gtk_entry_new();
    gtk_widget_add_css_class(d->ang_e, "mono");
    gtk_grid_attach(GTK_GRID(g), d->ang_l, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->ang_e, 1, r++, 1, 1);
    d->n_l = regdlg_key("Rings");
    d->n_spin = gtk_spin_button_new_with_range(1, MAX_ANN_RADII - 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->n_l, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), d->n_spin, 1, r++, 1, 1);
    gtk_box_append(GTK_BOX(box), g);

    d->note = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(d->note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(d->note), 0);
    gtk_widget_add_css_class(d->note, "dim-label");
    gtk_box_append(GTK_BOX(box), d->note);

    /* analysis of the region: shown according to its shape and the image */
    d->act_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(d->act_row, "linked");
    d->spec_btn = gtk_button_new_with_label("Spectrum…");
    gtk_widget_set_tooltip_text(d->spec_btn, "The region against the cube's spectral axis (frequency, velocity, "
                                "Faraday depth or channel)");
    g_signal_connect(d->spec_btn, "clicked", G_CALLBACK(on_spectrum_clicked), app);
    d->prof_btn = gtk_button_new_with_label("Profile…");
    g_signal_connect(d->prof_btn, "clicked", G_CALLBACK(on_profile_clicked), app);
    d->fit_btn = gtk_button_new_with_label("Fit Gaussian…");
    gtk_widget_set_tooltip_text(d->fit_btn, "Fit elliptical Gaussians to the region: position, peak, flux density, "
                                "size and position angle, deconvolved from the beam");
    g_signal_connect(d->fit_btn, "clicked", G_CALLBACK(on_gfit_clicked), app);
    gtk_box_append(GTK_BOX(d->act_row), d->spec_btn);
    gtk_box_append(GTK_BOX(d->act_row), d->prof_btn);
    gtk_box_append(GTK_BOX(d->act_row), d->fit_btn);
    gtk_box_append(GTK_BOX(box), d->act_row);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    d->status = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(d->status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(d->status), 0);
    gtk_widget_set_hexpand(d->status, TRUE);
    d->apply_btn = gtk_button_new_with_label("Apply");
    gtk_widget_add_css_class(d->apply_btn, "suggested-action");
    gtk_widget_set_valign(d->apply_btn, GTK_ALIGN_START);
    g_signal_connect(d->apply_btn, "clicked", G_CALLBACK(on_regdlg_apply), d);
    gtk_box_append(GTK_BOX(row), d->status);
    gtk_box_append(GTK_BOX(row), d->apply_btn);
    gtk_box_append(GTK_BOX(box), row);

    /* Enter in any field applies */
    GtkWidget *ents[] = {d->name_e, d->c1_e, d->c2_e, d->s1_e, d->s2_e, d->ang_e};
    for (size_t i = 0; i < G_N_ELEMENTS(ents); i++)
        g_signal_connect_swapped(ents[i], "activate", G_CALLBACK(gtk_widget_activate), d->apply_btn);

    gtk_drop_down_set_selected(GTK_DROP_DOWN(d->sys_dd), (guint)app->regdlg_cs);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(d->fmt_dd), (guint)app->regdlg_fmt);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(d->unit_dd), (guint)app->regdlg_unit);
    regdlg_load(d);
    g_signal_connect(d->sys_dd, "notify::selected", G_CALLBACK(on_regdlg_view_changed), d);
    g_signal_connect(d->fmt_dd, "notify::selected", G_CALLBACK(on_regdlg_view_changed), d);
    g_signal_connect(d->unit_dd, "notify::selected", G_CALLBACK(on_regdlg_view_changed), d);
    gtk_window_present(GTK_WINDOW(win));
}

void on_region_edit_clicked(GtkButton *b, gpointer u) { (void)b; open_region_dialog(u); }

void on_region_row_activated(GtkListBox *lb, GtkListBoxRow *row, gpointer u) {
    (void)lb; (void)row;
    open_region_dialog(u);
}

