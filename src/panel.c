/* panel.c — Side panel: status bar, region list, region details. */
#include "brewer.h"

static void refresh_stats_window(AppState *app);
static void annulus_ui_sync(AppState *app);

/* -------------------------------------------------------------------------
 * Status bar & labels
 * ------------------------------------------------------------------------- */
void update_zoom_label(AppState *app) {
    char buf[32];
    Frame *f = app->cur;
    if (!frame_loaded(f)) {
        snprintf(buf, sizeof(buf), "—");
    } else {
        double s = view_scale(f);
        if (s >= 1.0) snprintf(buf, sizeof(buf), "%.3g×", s);
        else snprintf(buf, sizeof(buf), "1/%.3g×", 1.0 / s);
    }
    gtk_label_set_text(GTK_LABEL(app->zoom_label), buf);
}

void update_status(AppState *app) {
    Frame *f = app->hover;
    if (!f || !f->data) {
        gtk_label_set_text(GTK_LABEL(app->st_pixel), "x —  y —");
        gtk_label_set_text(GTK_LABEL(app->st_value), "—");
        gtk_label_set_text(GTK_LABEL(app->st_sky), "—");
        return;
    }
    double fx = 0, fy = 0;
    screen_to_image(f, app->mouse_x, app->mouse_y, &fx, &fy);
    char buf[160];
    if (app->nframes > 1)
        snprintf(buf, sizeof(buf), "F%d  x %8.1f  y %8.1f", frame_number(app, f), fx + 1.0, fy + 1.0);
    else
        snprintf(buf, sizeof(buf), "x %8.1f  y %8.1f", fx + 1.0, fy + 1.0); /* 1-based, like ds9 */
    gtk_label_set_text(GTK_LABEL(app->st_pixel), buf);

    long ix = (long)llround(fx), iy = (long)llround(fy);
    if (ix >= 0 && ix < f->img.width && iy >= 0 && iy < f->img.height) {
        float v = f->data[(size_t)iy * f->img.width + ix];
        if (isnan(v)) snprintf(buf, sizeof(buf), "NaN");
        else if (f->stats && f->stats->clip_rms > 0)
            snprintf(buf, sizeof(buf), "%.5g %s  (%.1fσ)", v, f->img.bunit, v / f->stats->clip_rms);
        else snprintf(buf, sizeof(buf), "%.5g %s", v, f->img.bunit);
    } else {
        snprintf(buf, sizeof(buf), "—");
    }
    gtk_label_set_text(GTK_LABEL(app->st_value), buf);

    double ra = 0, dec = 0;
    if (pix_to_world(&f->img, fx, fy, &ra, &dec)) {
        if (f->img.is_galactic) {
            snprintf(buf, sizeof(buf), "l %9.5f°  b %+9.5f°", ra, dec);
        } else {
            char rs[32], ds[32];
            format_sexagesimal(ra, dec, rs, sizeof(rs), ds, sizeof(ds));
            snprintf(buf, sizeof(buf), "α %s  δ %s", rs, ds);
        }
        gtk_label_set_text(GTK_LABEL(app->st_sky), buf);
    } else {
        gtk_label_set_text(GTK_LABEL(app->st_sky), f->img.has_wcs ? "—" : "no celestial WCS");
    }
}

const char *mode_hint(DrawMode m) {
    switch (m) {
    case MODE_CIRCLE: return "Drag from centre to set radius · Middle-drag pan · Right-drag contrast";
    case MODE_ELLIPSE: return "Drag from centre to set semi-axes · Middle-drag pan · Right-drag contrast";
    case MODE_RECT: return "Drag corner to corner · Middle-drag pan · Right-drag contrast";
    case MODE_POLYGON: return "Click vertices · double/right-click closes · Esc cancels";
    case MODE_ANNULUS: return "Drag from centre to the outer radius (rings: Image & statistics tab) · Middle-drag pan";
    case MODE_LINE: return "Drag from start to end · double-click a line for its profile · drag its ends to adjust";
    default: return "Drag pan · Click region select/move · Scroll zoom · Right-drag contrast · Tab next frame";
    }
}

void update_info_panel(AppState *app) {
    Frame *f = app->cur;
    GtkWidget *labels[] = {app->inf_file, app->inf_size, app->inf_unit, app->inf_beam,
                           app->inf_pix, app->inf_ppb, app->inf_rms};
    if (!frame_loaded(f)) {
        for (size_t i = 0; i < G_N_ELEMENTS(labels); i++) gtk_label_set_text(GTK_LABEL(labels[i]), "—");
        return;
    }
    const FITSImage *im = &f->img;
    char buf[256];
    char *bname = image_display_name(im);
    gtk_label_set_text(GTK_LABEL(app->inf_file), bname);
    gtk_widget_set_tooltip_text(app->inf_file, im->filepath);
    g_free(bname);

    if (im->nslices > 1)
        snprintf(buf, sizeof(buf), "%ld × %ld × %ld   (BITPIX %d)", im->width, im->height, im->nslices, im->bitpix);
    else
        snprintf(buf, sizeof(buf), "%ld × %ld   (BITPIX %d)", im->width, im->height, im->bitpix);
    gtk_label_set_text(GTK_LABEL(app->inf_size), buf);
    gtk_label_set_text(GTK_LABEL(app->inf_unit), im->bunit[0] ? im->bunit : "— (no BUNIT)");
    update_beam_info(app);

    if (im->has_wcs) {
        char a[32];
        fmt_angle_arcsec(pixel_scale_arcsec(im), a, sizeof(a));
        char fr[40];
        snprintf(buf, sizeof(buf), "%s  (%s, %s%s)", a, im->proj[0] ? im->proj : (im->is_sin_proj ? "SIN" : "TAN"),
                 sky_frame_name(im, fr, sizeof fr), im->wl ? ", WCSLIB" : "");
    } else {
        snprintf(buf, sizeof(buf), "no celestial WCS");
    }
    gtk_label_set_text(GTK_LABEL(app->inf_pix), buf);
    gtk_widget_set_tooltip_text(app->inf_pix, im->wcs_note[0] ? im->wcs_note : NULL);
    gtk_label_set_text(GTK_LABEL(app->inf_ppb), "—");
    gtk_label_set_text(GTK_LABEL(app->inf_rms), "—");
}

void sync_range_entries(Frame *f) {
    AppState *app = f->app;
    if (f != app->cur) return;
    char buf[64];
    snprintf(buf, sizeof(buf), "%.6g", f->vmin);
    gtk_editable_set_text(GTK_EDITABLE(app->min_entry), buf);
    snprintf(buf, sizeof(buf), "%.6g", f->vmax);
    gtk_editable_set_text(GTK_EDITABLE(app->max_entry), buf);
}

void update_contour_label(AppState *app) {
    Frame *t = app->cur;
    char buf[200];
    Frame *s = frame_loaded(t) ? contour_source(t) : NULL;
    if (!s || !s->stats) {
        snprintf(buf, sizeof(buf), "σ (auto): —");
    } else {
        char nb[64];
        fmt_noise(s->stats->clip_rms, &s->img, nb, sizeof(nb));
        snprintf(buf, sizeof(buf), "σ (auto, clipped rms%s): %s",
                 s == t ? "" : " of source frame", nb);
        if (s != t && (!s->img.has_wcs || !t->img.has_wcs))
            snprintf(buf, sizeof(buf), "Contours from another frame need celestial WCS in both");
    }
    gtk_label_set_text(GTK_LABEL(app->cont_sigma_label), buf);
}

/* Beam row of the Image panel: the beam of the shown plane and where it comes from */
void update_beam_info(AppState *app) {
    Frame *f = app->cur;
    char buf[200];
    if (!frame_loaded(f)) return;
    const FITSImage *im = &f->img;
    if (im->bmaj_arcsec > 0 && im->bmin_arcsec > 0) {
        char a[32], b[32];
        fmt_angle_arcsec(im->bmaj_arcsec, a, sizeof(a));
        fmt_angle_arcsec(im->bmin_arcsec, b, sizeof(b));
        snprintf(buf, sizeof(buf), "%s × %s, PA %.4g°%s%s%s", a, b, im->bpa_deg,
                 im->beam_src == BEAM_HEADER || im->beam_src == BEAM_RGB ? "" : "  (",
                 im->beam_src == BEAM_HEADER || im->beam_src == BEAM_RGB ? "" : beam_source_name(im->beam_src),
                 im->beam_src == BEAM_HEADER || im->beam_src == BEAM_RGB ? "" : ")");
    } else {
        snprintf(buf, sizeof(buf), "none in the header");
    }
    gtk_label_set_text(GTK_LABEL(app->inf_beam), buf);
    if (im->beam_tab)
        snprintf(buf, sizeof(buf), "%ld channel%s × %d polarization%s in the BEAMS table", im->beam_nchan,
                 im->beam_nchan == 1 ? "" : "s", im->beam_npol, im->beam_npol == 1 ? "" : "s");
    gtk_widget_set_tooltip_text(app->inf_beam, im->beam_tab ? buf : NULL);
}

void update_reg_footnote(AppState *app) {
    char buf[240];
    Frame *f = app->cur;
    FluxUnits fu = {0};
    if (frame_loaded(f)) flux_units(f, &fu);
    double sc;
    char unit[64] = "mJy/beam";
    if (frame_loaded(f)) stat_unit(&f->img, &sc, unit, sizeof unit);
    if (frame_loaded(f) && !fu.ok)
        snprintf(buf, sizeof(buf), "%s", fu.why);
    else if (fu.ok && fu.per != PER_BEAM)
        snprintf(buf, sizeof(buf), "S in %s, peak in %s · ± from σ and %s%s", fu.flux_unit, unit,
                 isfinite(fu.npb) ? "the beam area" : "independent pixels (no beam)",
                 app->cal_frac > 0 ? " and the calibration term" : "");
    else if (app->cal_frac > 0)
        snprintf(buf, sizeof(buf), "Peak in %s · ± = √[(σ√N_beams)² + (%.3g%% × S)²]", unit, app->cal_frac * 100.0);
    else
        snprintf(buf, sizeof(buf), "Peak in %s · ± = σ × √N_beams  (no calibration term)", unit);
    gtk_label_set_text(GTK_LABEL(app->reg_foot), buf);
}

/* -------------------------------------------------------------------------
 * Region list (aligned columns, current frame)
 * ------------------------------------------------------------------------- */
const RegCol kRegCols[N_REG_COLS] = {
    {"Name", 10, 0.0f}, {"Role", 4, 0.0f}, {"S [mJy]", 9, 1.0f},
    {"± [mJy]", 8, 1.0f}, {"Peak", 8, 1.0f}, {"Beams", 6, 1.0f},
};

GtkWidget *make_reg_row(const char *cells[N_REG_COLS], const char *css_class) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(box, 6);
    gtk_widget_set_margin_end(box, 6);
    gtk_widget_set_margin_top(box, 3);
    gtk_widget_set_margin_bottom(box, 3);
    for (int c = 0; c < N_REG_COLS; c++) {
        GtkWidget *l = gtk_label_new(cells[c]);
        gtk_label_set_width_chars(GTK_LABEL(l), kRegCols[c].width);
        gtk_label_set_max_width_chars(GTK_LABEL(l), kRegCols[c].width);
        gtk_label_set_xalign(GTK_LABEL(l), kRegCols[c].xalign);
        gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
        gtk_widget_add_css_class(l, "mono");
        if (css_class) gtk_widget_add_css_class(l, css_class);
        gtk_box_append(GTK_BOX(box), l);
    }
    return box;
}

void refresh_region_list(AppState *app) {
    Frame *f = app->cur;
    g_signal_handler_block(app->reg_listbox, app->reg_sel_handler);
    GtkWidget *child = gtk_widget_get_first_child(app->reg_listbox);
    while (child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_list_box_remove(GTK_LIST_BOX(app->reg_listbox), child);
        child = next;
    }

    for (int i = 0; f && i < f->num_regions; i++) {
        const DS9Region *reg = &f->regions[i];
        char s[32] = "—", e[32] = "", p[32] = "", nb[32] = "";
        if (reg->valid) {
            fmt_mjy(reg->flux_mjy, s, sizeof(s));
            fmt_mjy(reg->flux_err_mjy, e, sizeof(e));
            fmt_mjy(reg->peak_mjy_bm, p, sizeof(p));
            if (isfinite(reg->n_beams)) snprintf(nb, sizeof(nb), "%.1f", reg->n_beams);
            else snprintf(nb, sizeof(nb), "—");
        } else {
            snprintf(s, sizeof(s), "%s", reg->type == REG_LINE ? "line" : "outside");
        }
        char lbl[80];
        const char *cells[N_REG_COLS] = {region_label(f, reg, lbl, sizeof(lbl)), reg->role == ROLE_BACKGROUND ? "bkg" : "src", s, e, p, nb};
        GtkWidget *row = make_reg_row(cells, reg->role == ROLE_BACKGROUND ? "reg-bkg" : NULL);
        if (reg->valid && isfinite(reg->flux_mjy)) {
            char tip[200], a[32], b[32];
            fmt_mjy(reg->flux_err_stat_mjy, a, sizeof(a));
            fmt_mjy(reg->flux_err_cal_mjy, b, sizeof(b));
            snprintf(tip, sizeof(tip), "statistical ± %s mJy\ncalibration ± %s mJy", a, b);
            gtk_widget_set_tooltip_text(row, tip);
        }
        gtk_list_box_append(GTK_LIST_BOX(app->reg_listbox), row);
    }

    if (f && f->selected_region >= 0 && f->selected_region < f->num_regions) {
        GtkListBoxRow *row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(app->reg_listbox), f->selected_region);
        if (row) gtk_list_box_select_row(GTK_LIST_BOX(app->reg_listbox), row);
    }
    g_signal_handler_unblock(app->reg_listbox, app->reg_sel_handler);
    update_region_details(app);
    refresh_stats_window(app);
}

void select_region(Frame *f, int idx) {
    AppState *app = f->app;
    f->selected_region = idx;
    if (f == app->cur) {
        g_signal_handler_block(app->reg_listbox, app->reg_sel_handler);
        GtkListBoxRow *row = idx >= 0 ? gtk_list_box_get_row_at_index(GTK_LIST_BOX(app->reg_listbox), idx) : NULL;
        if (row) gtk_list_box_select_row(GTK_LIST_BOX(app->reg_listbox), row);
        else gtk_list_box_unselect_all(GTK_LIST_BOX(app->reg_listbox));
        g_signal_handler_unblock(app->reg_listbox, app->reg_sel_handler);
        update_region_details(app);
    }
    gtk_widget_queue_draw(f->area);
}

void delete_selected_region(Frame *f) {
    int idx = f->selected_region;
    if (idx < 0 || idx >= f->num_regions) return;
    regions_checkpoint(f);
    free(f->regions[idx].poly_x);
    free(f->regions[idx].poly_y);
    memmove(&f->regions[idx], &f->regions[idx + 1],
            (size_t)(f->num_regions - idx - 1) * sizeof(DS9Region));
    f->num_regions--;
    if (f->selected_region >= f->num_regions) f->selected_region = f->num_regions - 1;
    recalc_fluxes(f);
    if (!f->data) refresh_region_list(f->app);
    gtk_widget_queue_draw(f->area);
}

/* -------------------------------------------------------------------------
 * Region details panel & all-regions statistics table
 * ------------------------------------------------------------------------- */
void update_region_details(AppState *app) {
    Frame *f = app->cur;
    DS9Region *r = (f && f->data && f->selected_region >= 0 && f->selected_region < f->num_regions)
                   ? &f->regions[f->selected_region] : NULL;
    GtkWidget *vals[] = {app->rd_centre, app->rd_centre_deg, app->rd_size, app->rd_area, app->rd_npix,
                         app->rd_flux, app->rd_range, app->rd_mean, app->rd_median, app->rd_std, app->rd_var};
    gtk_widget_set_sensitive(app->spec_btn, r && r->type != REG_LINE && f->img.nslices > 1 && !f->img.is_rgb);
    region_style_ui_sync(app);
    annulus_ui_sync(app);
    prof_refresh(app);
    lprof_refresh(app);
    regdlg_sync(app);
    if (!r) {
        gtk_label_set_text(GTK_LABEL(app->rd_title), "Selected region");
        for (size_t i = 0; i < G_N_ELEMENTS(vals); i++) gtk_label_set_text(GTK_LABEL(vals[i]), "—");
        return;
    }
    const FITSImage *im = &f->img;
    char buf[400], a[64], b[64], c[64], d[64];
    char lbl[80];
    snprintf(buf, sizeof(buf), "Selected region · %s (%s)", region_label(f, r, lbl, sizeof(lbl)), r->role == ROLE_BACKGROUND ? "background" : "source");
    gtk_label_set_text(GTK_LABEL(app->rd_title), buf);

    double lon, lat;
    if (region_world(im, r, a, sizeof(a), b, sizeof(b), &lon, &lat)) {
        snprintf(buf, sizeof(buf), "%s  %s", a, b);
        gtk_label_set_text(GTK_LABEL(app->rd_centre), buf);
        double cx, cy;
        region_centre(r, &cx, &cy);
        snprintf(buf, sizeof(buf), "%.6f°, %+.6f°   (pixel %.1f, %.1f)", lon, lat, cx + 1.0, cy + 1.0);
    } else {
        snprintf(buf, sizeof(buf), "x %s  y %s (pixel)", a, b);
        gtk_label_set_text(GTK_LABEL(app->rd_centre), buf);
        snprintf(buf, sizeof(buf), "no celestial WCS");
    }
    gtk_label_set_text(GTK_LABEL(app->rd_centre_deg), buf);

    fmt_region_size(im, r, buf, sizeof(buf));
    gtk_label_set_text(GTK_LABEL(app->rd_size), buf);

    double apix = region_area_pix(r);
    if (im->has_wcs) {
        double ps = pixel_scale_arcsec(im);
        double ppb = get_pixels_per_beam(f);
        if (isfinite(ppb)) snprintf(buf, sizeof(buf), "%.4g arcsec²  =  %.3g beams  (%.1f px)", apix * ps * ps, apix / ppb, apix);
        else snprintf(buf, sizeof(buf), "%.4g arcsec²  (%.1f px)", apix * ps * ps, apix);
    } else {
        snprintf(buf, sizeof(buf), "%.1f px²", apix);
    }
    gtk_label_set_text(GTK_LABEL(app->rd_area), buf);

    snprintf(buf, sizeof(buf), "%ld  (pixel centres inside, NaN excluded)", r->npix);
    gtk_label_set_text(GTK_LABEL(app->rd_npix), buf);

    FluxUnits fu;
    flux_units(f, &fu);
    if (r->valid && !fu.ok) {
        snprintf(buf, sizeof(buf), "—  (%s)", fu.why[0] ? fu.why + strlen("No flux densities: ") : "no flux");
    } else if (r->valid) {
        fmt_mjy(r->flux_mjy, a, sizeof(a));
        fmt_mjy(r->flux_err_mjy, b, sizeof(b));
        fmt_mjy(r->flux_err_stat_mjy, c, sizeof(c));
        fmt_mjy(r->flux_err_cal_mjy, d, sizeof(d));
        snprintf(buf, sizeof(buf), "%s ± %s %s   (stat %s, cal %s)", a, b, fu.flux_unit, c, d);
    } else if (r->type == REG_LINE) {
        snprintf(buf, sizeof(buf), "— (a line has no area; double-click it, or Profile…, for the values along it)");
    } else {
        snprintf(buf, sizeof(buf), "outside the image");
    }
    gtk_label_set_text(GTK_LABEL(app->rd_flux), buf);

    double sc;
    char unit[64];
    stat_unit(im, &sc, unit, sizeof(unit));
    GtkWidget *sv[] = {app->rd_range, app->rd_mean, app->rd_median, app->rd_std, app->rd_var};
    if (r->npix <= 0) {
        for (size_t i = 0; i < G_N_ELEMENTS(sv); i++) gtk_label_set_text(GTK_LABEL(sv[i]), "—");
        return;
    }
    snprintf(buf, sizeof(buf), "%.5g  …  %.5g %s", r->st_min * sc, r->st_max * sc, unit);
    gtk_label_set_text(GTK_LABEL(app->rd_range), buf);
    snprintf(buf, sizeof(buf), "%.5g %s", r->st_mean * sc, unit);
    gtk_label_set_text(GTK_LABEL(app->rd_mean), buf);
    snprintf(buf, sizeof(buf), "%.5g %s", r->st_median * sc, unit);
    gtk_label_set_text(GTK_LABEL(app->rd_median), buf);
    snprintf(buf, sizeof(buf), "%.5g %s", r->st_std * sc, unit);
    gtk_label_set_text(GTK_LABEL(app->rd_std), buf);
    snprintf(buf, sizeof(buf), "%.5g (%s)²", r->st_var * sc * sc, unit);
    gtk_label_set_text(GTK_LABEL(app->rd_var), buf);
}

static const char *kStatCols[] = {"Name", "Role", "RA / l", "Dec / b", "Size", "Area [beams]", "N pix",
                                  "S [mJy]", "± [mJy]", "Mean", "Median", "Std", "Variance", "Min", "Max"};
#define N_STAT_COLS (int)G_N_ELEMENTS(kStatCols)

static void stats_row_strings(const Frame *f, const DS9Region *r, double sc, char cell[][96]) {
    const FITSImage *im = &f->img;
    region_label(f, r, cell[0], 96);
    snprintf(cell[1], 96, "%s", r->role == ROLE_BACKGROUND ? "bkg" : "src");
    region_world(im, r, cell[2], 96, cell[3], 96, NULL, NULL);
    fmt_region_size(im, r, cell[4], 96);
    double ppb = get_pixels_per_beam(f);
    if (isfinite(ppb)) snprintf(cell[5], 96, "%.3g", region_area_pix(r) / ppb);
    else snprintf(cell[5], 96, "—");
    snprintf(cell[6], 96, "%ld", r->npix);
    if (r->valid) { fmt_mjy(r->flux_mjy, cell[7], 96); fmt_mjy(r->flux_err_mjy, cell[8], 96); }
    else { snprintf(cell[7], 96, "—"); cell[8][0] = '\0'; }
    if (r->npix > 0) {
        snprintf(cell[9], 96, "%.4g", r->st_mean * sc);
        snprintf(cell[10], 96, "%.4g", r->st_median * sc);
        snprintf(cell[11], 96, "%.4g", r->st_std * sc);
        snprintf(cell[12], 96, "%.4g", r->st_var * sc * sc);
        snprintf(cell[13], 96, "%.4g", r->st_min * sc);
        snprintf(cell[14], 96, "%.4g", r->st_max * sc);
    } else {
        for (int k = 9; k < N_STAT_COLS; k++) snprintf(cell[k], 96, "—");
    }
}

static void refresh_stats_window(AppState *app) {
    if (!app->stats_win) return;
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(app->stats_grid)))
        gtk_grid_remove(GTK_GRID(app->stats_grid), child);
    Frame *f = app->cur;
    double sc = 1.0;
    char unit[64] = "";
    if (frame_loaded(f)) stat_unit(&f->img, &sc, unit, sizeof(unit));

    char title[300];
    char *bn = frame_loaded(f) ? g_path_get_basename(f->img.filepath) : g_strdup("no image");
    snprintf(title, sizeof(title), "Region statistics — %s%s%s", bn,
             f && f->img.nslices > 1 ? ", channel " : "", "");
    if (f && f->img.nslices > 1) {
        char ch[32];
        snprintf(ch, sizeof(ch), "%ld", f->shown_slice + 1);
        g_strlcat(title, ch, sizeof(title));
    }
    g_free(bn);
    gtk_window_set_title(GTK_WINDOW(app->stats_win), title);
    snprintf(title, sizeof(title), "Mean … Max in %s. Std/variance with ddof = 1. Pixel statistics use pixel "
             "centres inside the region; S uses 4×4 sub-pixel weights.", unit[0] ? unit : "image units");
    gtk_label_set_text(GTK_LABEL(app->stats_note), title);

    for (int c = 0; c < N_STAT_COLS; c++) {
        GtkWidget *l = gtk_label_new(kStatCols[c]);
        gtk_widget_add_css_class(l, "reg-header");
        gtk_label_set_xalign(GTK_LABEL(l), c < 5 ? 0.0f : 1.0f);
        gtk_grid_attach(GTK_GRID(app->stats_grid), l, c, 0, 1, 1);
    }
    for (int i = 0; f && i < f->num_regions; i++) {
        char cell[N_STAT_COLS][96];
        stats_row_strings(f, &f->regions[i], sc, cell);
        for (int c = 0; c < N_STAT_COLS; c++) {
            GtkWidget *l = gtk_label_new(cell[c]);
            gtk_label_set_xalign(GTK_LABEL(l), c < 5 ? 0.0f : 1.0f);
            gtk_label_set_selectable(GTK_LABEL(l), TRUE);
            gtk_widget_add_css_class(l, "mono");
            if (f->regions[i].role == ROLE_BACKGROUND) gtk_widget_add_css_class(l, "reg-bkg");
            gtk_grid_attach(GTK_GRID(app->stats_grid), l, c, i + 1, 1, 1);
        }
    }
}

static void on_stats_copy(GtkButton *b, gpointer u) {
    (void)b;
    AppState *app = u;
    Frame *f = app->cur;
    if (!frame_loaded(f)) return;
    double sc;
    char unit[64];
    stat_unit(&f->img, &sc, unit, sizeof(unit));
    GString *s = g_string_new(NULL);
    g_string_append_printf(s, "Name\tRole\tRA_or_l_deg\tDec_or_b_deg\tCentre_1\tCentre_2\tSize\tArea_beams\tNpix\t"
                              "S_mJy\tErr_mJy\tMean_%s\tMedian\tStd\tVariance\tMin\tMax\n", unit);
    double ppb = get_pixels_per_beam(f);
    for (int i = 0; i < f->num_regions; i++) {
        const DS9Region *r = &f->regions[i];
        char a[64], bb[64], size[128], lbl[80];
        double lon, lat;
        region_label(f, r, lbl, sizeof(lbl));
        region_world(&f->img, r, a, sizeof(a), bb, sizeof(bb), &lon, &lat);
        fmt_region_size(&f->img, r, size, sizeof(size));
        g_string_append_printf(s, "%s\t%s\t%.7f\t%.7f\t%s\t%s\t%s\t%.4g\t%ld\t%.6g\t%.6g\t%.6g\t%.6g\t%.6g\t%.6g\t%.6g\t%.6g\n",
                               lbl, r->role == ROLE_BACKGROUND ? "bkg" : "src", lon, lat, a, bb, size,
                               region_area_pix(r) / ppb, r->npix, r->valid ? r->flux_mjy : NAN,
                               r->valid ? r->flux_err_mjy : NAN, r->st_mean * sc, r->st_median * sc,
                               r->st_std * sc, r->st_var * sc * sc, r->st_min * sc, r->st_max * sc);
    }
    gdk_clipboard_set_text(gtk_widget_get_clipboard(app->stats_win), s->str);
    g_string_free(s, TRUE);
    gtk_label_set_text(GTK_LABEL(app->stats_note), "Copied as tab-separated text — paste into a spreadsheet.");
}

static void on_stats_destroy(GtkWidget *w, gpointer u) { (void)w; ((AppState *)u)->stats_win = NULL; }

void on_stats_table_clicked(GtkButton *b, gpointer u) {
    (void)b;
    AppState *app = u;
    if (app->stats_win) { refresh_stats_window(app); gtk_window_present(GTK_WINDOW(app->stats_win)); return; }
    GtkWidget *win = gtk_window_new();
    add_close_keys(win);
    app->stats_win = win;
    g_signal_connect(win, "destroy", G_CALLBACK(on_stats_destroy), app);
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_default_size(GTK_WINDOW(win), 1250, 360);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_top(box, 10);
    gtk_widget_set_margin_bottom(box, 10);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    app->stats_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(app->stats_grid), 16);
    gtk_grid_set_row_spacing(GTK_GRID(app->stats_grid), 4);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), app->stats_grid);
    gtk_box_append(GTK_BOX(box), scroll);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    app->stats_note = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(app->stats_note), 0.0);
    gtk_label_set_wrap(GTK_LABEL(app->stats_note), TRUE);
    gtk_widget_set_hexpand(app->stats_note, TRUE);
    gtk_widget_add_css_class(app->stats_note, "hint");
    gtk_box_append(GTK_BOX(row), app->stats_note);
    gtk_box_append(GTK_BOX(row), button("Copy as TSV", "Copy the full-precision table to the clipboard",
                                        G_CALLBACK(on_stats_copy), app));
    gtk_box_append(GTK_BOX(box), row);
    gtk_window_set_child(GTK_WINDOW(win), box);
    refresh_stats_window(app);
    gtk_window_present(GTK_WINDOW(win));
}

/* ---- annulus geometry controls in the region panel ---- */
static void annulus_ui_sync(AppState *app) {
    if (!app->ann_row) return;
    Frame *f = app->cur;
    DS9Region *r = (f && f->selected_region >= 0 && f->selected_region < f->num_regions) ? &f->regions[f->selected_region] : NULL;
    bool ann = r && r->type == REG_ANNULUS;
    gtk_widget_set_visible(app->ann_row, ann);
    gtk_widget_set_sensitive(app->prof_btn, r && (ann || r->type == REG_LINE) && f->data);
    if (!ann) return;
    double sc = f->img.has_wcs ? pixel_scale_arcsec(&f->img) : 1.0;
    bool was = app->ui_syncing;
    app->ui_syncing = true;
    gtk_label_set_text(GTK_LABEL(app->ann_unit), f->img.has_wcs ? "″" : "px");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->ann_in_spin), r->ann_r[0] * sc);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->ann_out_spin), r->ann_r[r->ann_n - 1] * sc);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->ann_n_spin), r->ann_n - 1);
    app->ui_syncing = was;
}

void on_ann_changed(GtkSpinButton *s, gpointer u) {
    (void)s;
    AppState *app = u;
    Frame *f = app->cur;
    if (app->ui_syncing || !f || f->selected_region < 0 || f->selected_region >= f->num_regions) return;
    DS9Region *r = &f->regions[f->selected_region];
    if (r->type != REG_ANNULUS) return;
    double sc = f->img.has_wcs ? pixel_scale_arcsec(&f->img) : 1.0;
    double rin = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->ann_in_spin)) / sc;
    double rout = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->ann_out_spin)) / sc;
    int n = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(app->ann_n_spin));
    if (rin < 0) rin = 0;
    if (rout <= rin + 0.5) rout = rin + 0.5;
    annulus_set_equal(r, rin, rout, n);
    app->ann_new_n = n;
    recalc_fluxes(f);
    gtk_widget_queue_draw(f->area);
}

