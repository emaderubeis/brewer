/* callbacks.c — Toolbar and panel callbacks. */
#include "brewer.h"

static void apply_range_entries(AppState *app);

/* -------------------------------------------------------------------------
 * UI callbacks
 * ------------------------------------------------------------------------- */

static void set_contrast_range(Frame *f, double lo, double hi) {
    AppState *app = f->app;
    if (!(hi > lo)) return;
    f->visual_range_override = false;
    f->vmin = lo;
    f->vmax = hi;
    f->range_initialized = true;
    f->interval = IV_CUSTOM;
    if (f == app->cur && gtk_drop_down_get_selected(GTK_DROP_DOWN(app->interval_dd)) != IV_CUSTOM)
        gtk_drop_down_set_selected(GTK_DROP_DOWN(app->interval_dd), IV_CUSTOM); /* handler ignores Custom */
    sync_range_entries(f);
    match_range_from(f);
    gtk_widget_queue_draw(f->area);
    if (f == app->cur) gtk_widget_queue_draw(app->colorbar);
}

void set_visual_contrast_range(Frame *f, double lo, double hi) {
    if (!(hi > lo)) return;
    f->vmin = lo;
    f->vmax = hi;
    f->range_initialized = true;
    f->visual_range_override = true;
    match_range_from(f);
    gtk_widget_queue_draw(f->area);
    if (f == f->app->cur) gtk_widget_queue_draw(f->app->colorbar);
}

void open_fits_into_hdu(Frame *f, const char *path, int hdu) {
    AppState *app = f->app;
    FITSImage img;
    char err[256] = {0};
    if (!read_fits_header_hdu(path, hdu, &img, err, sizeof(err))) {
        image_free(&img);
        show_alert(GTK_WINDOW(app->window), "Failed to open FITS file", err);
        return;
    }

    if (f == app->cur) set_playing(app, false);

    /* New generation: anything in flight for the old file is discarded */
    frame_free_data(f);
    if (app->force_rgb) {
        if (img.nslices == 3) img.is_rgb = true;
        else show_alert(GTK_WINDOW(app->window), "Not an RGB cube",
                        "An RGB cube needs exactly three planes (red, green, blue); opening it as a normal image.");
    }
    f->img = img;
    if (img.is_rgb) {
        bool adu = !strcmp(img.rgb_unit[0], "ADU") && !strcmp(img.rgb_unit[1], "ADU") && !strcmp(img.rgb_unit[2], "ADU");
        for (int c = 0; c < 3; c++) {
            memset(&f->rgb[c], 0, sizeof(f->rgb[c]));
            f->rgb[c].interval = adu ? IV_MINMAX : 1;    /* survey colour tiles: full range; science data: 99.5 % */
            f->rgb[c].stretch = STRETCH_LINEAR;
            f->rgb[c].on = true;
        }
    }
    f->range_initialized = false;
    f->visual_range_override = false;
    f->cont_sigma_user = -1.0;

    /* Cache sizing from memory budget */
    size_t plane_bytes = (size_t)img.width * (size_t)img.height * sizeof(float);
    long budget_mb = DEFAULT_CACHE_MB;
    const char *env = g_getenv("BREWER_CACHE_MB");
    if (!env) env = g_getenv("EMAVIEWER_CACHE_MB");             /* old name */
    if (env && atol(env) > 0) budget_mb = atol(env);
    long cap = (long)((size_t)budget_mb * 1024 * 1024 / (plane_bytes ? plane_bytes : 1));
    if (cap < 2) cap = 2;
    if (cap > 64) cap = 64;
    if (cap > img.nslices + 1) cap = img.nslices + 1;
    if (img.is_rgb && cap < 4) cap = 4;          /* all three planes stay in memory */
    f->cache_cap = (int)cap;
    f->cache = calloc((size_t)cap, sizeof(CacheEntry));
    f->prefetch_radius = img.nslices > 1 ? (int)fmin(MAX_PREFETCH_RADIUS, (cap - 2) / 2) : 0;
    if (f->prefetch_radius < 0) f->prefetch_radius = 0;
    f->pending = g_malloc0((size_t)img.nslices);

    f->view_zoom = 1.0;
    f->view_pan_x = f->view_pan_y = 0.0;
    if (f == app->cur) cancel_drawing(app);

    rebuild_frame_buttons(app);
    rebuild_contour_src_model(app);
    if (f == app->cur) frame_ui_sync(app);

    request_slice(f, 0);
    if (img.is_rgb) { push_request(f, 1, false); push_request(f, 2, false); }
    redraw_all(app);
}

static void on_open_fits_finish(GObject *src, GAsyncResult *res, gpointer user_data) {
    AppState *app = user_data;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path) return;
    open_fits_into(app->cur, path);
    g_free(path);
}

static void on_open_new_frame_finish(GObject *src, GAsyncResult *res, gpointer user_data) {
    AppState *app = user_data;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path) return;
    Frame *f = frame_new(app);
    if (f) {
        set_current_frame(app, f);
        open_fits_into(f, path);
    }
    g_free(path);
}

GListModel *make_filters(const char *name, const char *const *patterns) {
    GListStore *store = g_list_store_new(GTK_TYPE_FILE_FILTER);
    GtkFileFilter *f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, name);
    for (int i = 0; patterns[i]; i++) gtk_file_filter_add_pattern(f, patterns[i]);
    g_list_store_append(store, f);
    g_object_unref(f);
    GtkFileFilter *all = gtk_file_filter_new();
    gtk_file_filter_set_name(all, "All files");
    gtk_file_filter_add_pattern(all, "*");
    g_list_store_append(store, all);
    g_object_unref(all);
    return G_LIST_MODEL(store);
}

static void open_dialog(AppState *app, const char *title, GAsyncReadyCallback cb) {
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, title);
    static const char *const pats[] = {"*.fits", "*.fit", "*.fts", "*.FITS", "*.fits.gz", "*.fits.fz", NULL};
    GListModel *filters = make_filters("FITS images", pats);
    gtk_file_dialog_set_filters(dlg, filters);
    g_object_unref(filters);
    gtk_file_dialog_open(dlg, GTK_WINDOW(app->window), NULL, cb, app);
    g_object_unref(dlg);
}

void on_open_fits_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    open_dialog(user_data, "Open FITS Image (current frame)", on_open_fits_finish);
}

void on_new_frame_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    open_dialog(user_data, "Open FITS Image in a New Frame", on_open_new_frame_finish);
}

void on_close_frame_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    AppState *app = user_data;
    frame_close(app, app->cur);
}

void on_frame_btn_toggled(GtkToggleButton *b, gpointer user_data) {
    AppState *app = user_data;
    if (app->ui_syncing || !gtk_toggle_button_get_active(b)) return;
    set_current_frame(app, g_object_get_data(G_OBJECT(b), "frame"));
}

void on_tile_toggled(GtkToggleButton *b, gpointer user_data) {
    AppState *app = user_data;
    app->tile = gtk_toggle_button_get_active(b);
    relayout_frames(app);
}

static gboolean on_blink_tick(gpointer user_data) {
    AppState *app = user_data;
    if (app->nframes < 2) { app->blink_source = 0; return G_SOURCE_REMOVE; }
    int pos = frame_number(app, app->cur) - 1;
    for (int k = 1; k <= app->nframes; k++) {
        Frame *g = &app->frames[app->order[(pos + k) % app->nframes]];
        if (g->data) { set_current_frame(app, g); break; }
    }
    return G_SOURCE_CONTINUE;
}

void on_blink_toggled(GtkToggleButton *b, gpointer user_data) {
    AppState *app = user_data;
    bool on = gtk_toggle_button_get_active(b);
    if (on && !app->blink_source) app->blink_source = g_timeout_add(BLINK_INTERVAL_MS, on_blink_tick, app);
    else if (!on && app->blink_source) { g_source_remove(app->blink_source); app->blink_source = 0; }
    relayout_frames(app);
}

void on_match_scale_toggled(GtkCheckButton *b, gpointer user_data) {
    AppState *app = user_data;
    app->match_scale = gtk_check_button_get_active(b);
    if (!app->match_scale || !app->cur) return;
    match_range_from(app->cur);
    on_lut_param_changed(NULL, NULL, app);          /* shares the stretch too */
}

void on_match_cmap_toggled(GtkCheckButton *b, gpointer user_data) {
    AppState *app = user_data;
    app->match_cmap = gtk_check_button_get_active(b);
    if (app->match_cmap && app->cur) on_lut_param_changed(NULL, NULL, app);
}

void on_lock_toggled(GtkCheckButton *b, gpointer user_data) {
    AppState *app = user_data;
    app->lock_wcs = gtk_check_button_get_active(b);
    if (app->lock_wcs) sync_views_from(app, app->cur);
}

void on_show_header_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    AppState *app = user_data;
    Frame *f = app->cur;
    if (!f->img.header_text) {
        show_alert(GTK_WINDOW(app->window), "No FITS loaded", "Open a FITS image first.");
        return;
    }
    GtkWidget *win = gtk_window_new();
    add_close_keys(win);
    char *bname = g_path_get_basename(f->img.filepath);
    char title[512];
    snprintf(title, sizeof(title), "FITS Header — %s", bname);
    g_free(bname);
    gtk_window_set_title(GTK_WINDOW(win), title);
    gtk_window_set_default_size(GTK_WINDOW(win), 700, 560);
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));

    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *tv = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(tv), TRUE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 8);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)), f->img.header_text, -1);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), tv);
    gtk_window_set_child(GTK_WINDOW(win), scroll);
    gtk_window_present(GTK_WINDOW(win));
}

void on_mode_toggled(GtkToggleButton *btn, gpointer user_data) {
    AppState *app = user_data;
    if (!gtk_toggle_button_get_active(btn)) return;
    for (int i = 0; i < N_MODES; i++)
        if (GTK_TOGGLE_BUTTON(app->mode_btns[i]) == btn) app->draw_mode = (DrawMode)i;
    cancel_drawing(app);
    if (app->st_hint) gtk_label_set_text(GTK_LABEL(app->st_hint), mode_hint(app->draw_mode));
}

static void on_load_reg_finish(GObject *src, GAsyncResult *res, gpointer user_data) {
    AppState *app = user_data;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (path) {
        load_ds9_file(app->cur, path);
        g_free(path);
    }
}

void on_load_reg_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    AppState *app = user_data;
    if (!app->cur->data) {
        show_alert(GTK_WINDOW(app->window), "No FITS loaded", "Load a FITS image first.");
        return;
    }
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Import DS9 Region File (.reg)");
    static const char *const pats[] = {"*.reg", NULL};
    GListModel *filters = make_filters("DS9 regions", pats);
    gtk_file_dialog_set_filters(dlg, filters);
    g_object_unref(filters);
    gtk_file_dialog_open(dlg, GTK_WINDOW(app->window), NULL, on_load_reg_finish, app);
    g_object_unref(dlg);
}

static void on_save_reg_finish(GObject *src, GAsyncResult *res, gpointer user_data) {
    AppState *app = user_data;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (path) {
        save_ds9_file(app->cur, path);
        g_free(path);
    }
}

void on_save_reg_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    AppState *app = user_data;
    if (app->cur->num_regions == 0) return;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Export DS9 Region File");
    gtk_file_dialog_set_initial_name(dlg, "regions.reg");
    gtk_file_dialog_save(dlg, GTK_WINDOW(app->window), NULL, on_save_reg_finish, app);
    g_object_unref(dlg);
}

/* a CSV number, empty when not finite */
static void csv_num(FILE *fp, const char *fmt, double v) {
    if (isfinite(v)) fprintf(fp, fmt, v);
    fputc(',', fp);
}

static void write_csv(Frame *f, const char *path) {
    FILE *fp = fopen(path, "w");
    if (!fp) return;
    double sc;
    char unit[64];
    stat_unit(&f->img, &sc, unit, sizeof(unit));
    double ppb = get_pixels_per_beam(f);
    FluxUnits fu;
    flux_units(f, &fu);
    fprintf(fp, "# file=%s channel=%ld calibration_uncertainty_percent=%.4g stats_unit=%s\n",
            f->img.filepath, f->shown_slice + 1, f->app->cal_frac * 100.0, unit);
    if (fu.ok && strcmp(fu.flux_unit, "mJy")) fprintf(fp, "# flux_unit=%s\n", fu.flux_unit);
    if (!fu.ok) fprintf(fp, "# %s\n", fu.why);
    fprintf(fp, "# pixel statistics: pixel centres inside the region, NaN excluded, std/var with ddof=1\n");
    fprintf(fp, "Region,Role,Channel,Centre_lon_deg,Centre_lat_deg,Centre_1,Centre_2,Size,Area_arcsec2,Area_beams,"
                "Npix,Flux_Density_mJy,Stat_Error_mJy,Cal_Error_mJy,Total_Error_mJy,Peak_mJy_per_beam,Beams,"
                "Mean,Median,Std,Variance,Min,Max\n");
    for (int i = 0; i < f->num_regions; i++) {
        const DS9Region *r = &f->regions[i];
        char a[64], b[64], size[128];
        double lon, lat;
        region_world(&f->img, r, a, sizeof(a), b, sizeof(b), &lon, &lat);
        fmt_region_size(&f->img, r, size, sizeof(size));
        double apix = region_area_pix(r);
        double ps = f->img.has_wcs ? pixel_scale_arcsec(&f->img) : NAN;
        fprintf(fp, "%s,%s,%ld,%.7f,%.7f,%s,%s,\"%s\",", r->name,
                r->role == ROLE_BACKGROUND ? "Background" : "Source", f->shown_slice + 1, lon, lat, a, b, size);
        csv_num(fp, "%.5g", apix * ps * ps);
        csv_num(fp, "%.4g", apix / ppb);
        fprintf(fp, "%ld,", r->npix);
        if (r->valid) {
            csv_num(fp, "%.5f", r->flux_mjy);
            csv_num(fp, "%.5f", r->flux_err_stat_mjy);
            csv_num(fp, "%.5f", r->flux_err_cal_mjy);
            csv_num(fp, "%.5f", r->flux_err_mjy);
            csv_num(fp, "%.5f", r->peak_mjy_bm);
            csv_num(fp, "%.3f", r->n_beams);
        } else
            fprintf(fp, ",,,,,,");
        fprintf(fp, "%.6g,%.6g,%.6g,%.6g,%.6g,%.6g\n", r->st_mean * sc, r->st_median * sc, r->st_std * sc,
                r->st_var * sc * sc, r->st_min * sc, r->st_max * sc);
    }
    fclose(fp);
}

static void on_export_csv_finish(GObject *src, GAsyncResult *res, gpointer user_data) {
    AppState *app = user_data;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path) return;
    write_csv(app->cur, path);
    g_free(path);
}

void on_export_csv_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    AppState *app = user_data;
    if (app->cur->num_regions == 0) return;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Export Photometry CSV");
    gtk_file_dialog_set_initial_name(dlg, "flux_measurements.csv");
    gtk_file_dialog_save(dlg, GTK_WINDOW(app->window), NULL, on_export_csv_finish, app);
    g_object_unref(dlg);
}

void on_toggle_role_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    AppState *app = user_data;
    Frame *f = app->cur;
    int idx = f->selected_region;
    if (idx < 0 || idx >= f->num_regions) return;
    regions_checkpoint(f);
    f->regions[idx].role = (f->regions[idx].role == ROLE_SOURCE) ? ROLE_BACKGROUND : ROLE_SOURCE;
    recalc_fluxes(f);
    gtk_widget_queue_draw(f->area);
}

void on_delete_region_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    delete_selected_region(((AppState *)user_data)->cur);
}

void on_zoom_in(GtkButton *b, gpointer u) { (void)b; Frame *f = ((AppState *)u)->cur; zoom_center(f, f->view_zoom * 1.25); }
void on_zoom_out(GtkButton *b, gpointer u) { (void)b; Frame *f = ((AppState *)u)->cur; zoom_center(f, f->view_zoom / 1.25); }
void on_zoom_fit(GtkButton *b, gpointer u) { (void)b; zoom_fit(((AppState *)u)->cur); }
void on_zoom_1to1(GtkButton *b, gpointer u) { (void)b; zoom_one_to_one(((AppState *)u)->cur); }

void on_row_selected(GtkListBox *box, GtkListBoxRow *row, gpointer user_data) {
    (void)box;
    AppState *app = user_data;
    app->cur->selected_region = row ? gtk_list_box_row_get_index(row) : -1;
    update_region_details(app);
    gtk_widget_queue_draw(app->cur->area);
}

void on_lut_param_changed(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    (void)obj; (void)pspec;
    AppState *app = user_data;
    if (app->ui_syncing || !app->cur) return;
    Frame *c = app->cur;
    c->cmap = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(app->cmap_dd));
    c->stretch = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(app->stretch_dd));
    c->inv = gtk_check_button_get_active(GTK_CHECK_BUTTON(app->invert_check));
    for (int i = 0; i < app->nframes; i++) {
        Frame *g = &app->frames[app->order[i]];
        if (g != c && !c->img.is_rgb && !g->img.is_rgb) {
            if (app->match_cmap) { g->cmap = c->cmap; g->inv = c->inv; }
            if (app->match_scale) g->stretch = c->stretch;
        }
        frame_rebuild_lut(g);
    }
    redraw_all(app);
}

void on_invert_toggled(GtkCheckButton *b, gpointer user_data) {
    (void)b;
    on_lut_param_changed(NULL, NULL, user_data);
}

void on_interval_changed(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    (void)obj; (void)pspec;
    AppState *app = user_data;
    if (app->ui_syncing) return;
    Frame *f = app->cur;
    f->interval = gtk_drop_down_get_selected(GTK_DROP_DOWN(app->interval_dd));
    if (f->interval == IV_CUSTOM) {
        if (f->visual_range_override) {
            f->visual_range_override = false;
            apply_range_entries(app);
        }
        return;
    }
    f->visual_range_override = false;
    apply_interval(f);
    gtk_widget_queue_draw(f->area);
    gtk_widget_queue_draw(app->colorbar);
}

static void apply_range_entries(AppState *app) {
    Frame *f = app->cur;
    const char *smin = gtk_editable_get_text(GTK_EDITABLE(app->min_entry));
    const char *smax = gtk_editable_get_text(GTK_EDITABLE(app->max_entry));
    char *e1 = NULL, *e2 = NULL;
    double lo = g_ascii_strtod(smin, &e1), hi = g_ascii_strtod(smax, &e2);
    bool ok = e1 != smin && e2 != smax && isfinite(lo) && isfinite(hi) && hi > lo;
    if (!ok || (lo == f->vmin && hi == f->vmax)) {
        if (f->range_initialized) sync_range_entries(f);
        return;
    }
    set_contrast_range(f, lo, hi);
}

void on_range_entry_activate(GtkEntry *e, gpointer user_data) {
    (void)e;
    apply_range_entries(user_data);
}

void on_range_entry_leave(GtkEventControllerFocus *c, gpointer user_data) {
    (void)c;
    AppState *app = user_data;
    if (app->cur->data) apply_range_entries(app);
}

/* ---- contour controls ---- */
void invalidate_contours(AppState *app) {
    app->cur->cc.valid = false;
    gtk_widget_queue_draw(app->cur->area);
    update_contour_label(app);
}

void on_cont_toggled(GtkCheckButton *b, gpointer user_data) {
    AppState *app = user_data;
    if (app->ui_syncing) return;
    app->cur->cont_on = gtk_check_button_get_active(b);
    gtk_widget_queue_draw(app->cur->area);
}

void on_cont_src_changed(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    (void)obj; (void)pspec;
    AppState *app = user_data;
    if (app->ui_syncing) return;
    guint idx = gtk_drop_down_get_selected(GTK_DROP_DOWN(app->cont_src_dd));
    int slot = -1;
    if (idx >= 1 && (int)idx <= app->nframes) slot = app->order[idx - 1];
    if (slot == app->cur->slot) slot = -1;
    app->cur->cont_src = slot;
    if (!app->cur->cont_on) gtk_check_button_set_active(GTK_CHECK_BUTTON(app->cont_check), TRUE);
    invalidate_contours(app);
}

static void apply_cont_levels(AppState *app) {
    Frame *f = app->cur;
    const char *s = gtk_editable_get_text(GTK_EDITABLE(app->cont_levels_entry));
    double lv[MAX_CONTOUR_LEVELS];
    int n = parse_levels(s, lv, MAX_CONTOUR_LEVELS);
    if (n == 0) {
        gtk_editable_set_text(GTK_EDITABLE(app->cont_levels_entry), f->cont_levels_str);
        return;
    }
    char norm[256];
    format_levels(lv, n, norm, sizeof(norm));
    if (strcmp(norm, f->cont_levels_str) == 0) return;
    memcpy(f->cont_levels, lv, sizeof(double) * (size_t)n);
    f->cont_nlev = n;
    f->cont_levels_gen++;
    snprintf(f->cont_levels_str, sizeof(f->cont_levels_str), "%s", norm);
    gtk_editable_set_text(GTK_EDITABLE(app->cont_levels_entry), norm);
    invalidate_contours(app);
}

static void apply_cont_sigma(AppState *app) {
    Frame *f = app->cur;
    const char *s = gtk_editable_get_text(GTK_EDITABLE(app->cont_sigma_entry));
    char *end = NULL;
    double v = g_ascii_strtod(s, &end);
    double nv = (end != s && isfinite(v) && v > 0.0) ? v : -1.0;
    if (nv == f->cont_sigma_user) return;
    f->cont_sigma_user = nv;
    if (nv <= 0) gtk_editable_set_text(GTK_EDITABLE(app->cont_sigma_entry), "");
    invalidate_contours(app);
}

void on_cont_levels_activate(GtkEntry *e, gpointer u) { (void)e; apply_cont_levels(u); }
void on_cont_sigma_activate(GtkEntry *e, gpointer u) { (void)e; apply_cont_sigma(u); }
void on_cont_levels_leave(GtkEventControllerFocus *c, gpointer u) { (void)c; if (!((AppState *)u)->ui_syncing) apply_cont_levels(u); }
void on_cont_sigma_leave(GtkEventControllerFocus *c, gpointer u) { (void)c; if (!((AppState *)u)->ui_syncing) apply_cont_sigma(u); }

/* ---- cube ---- */
void on_slice_adj_changed(GtkAdjustment *adj, gpointer user_data) {
    AppState *app = user_data;
    if (app->ui_syncing) return;
    Frame *f = app->cur;
    long s = lround(gtk_adjustment_get_value(adj)) - 1;
    if (s == f->want_slice) return;
    request_slice(f, s);
}

void on_stokes_changed(GObject *dd, GParamSpec *ps, gpointer user_data) {
    (void)ps;
    AppState *app = user_data;
    if (app->ui_syncing || !frame_loaded(app->cur)) return;
    frame_set_stokes(app->cur, (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(dd)));
}

static gboolean on_play_tick(gpointer user_data) {
    AppState *app = user_data;
    Frame *f = app->cur;
    if (f->img.nslices <= 1) { app->play_source = 0; return G_SOURCE_REMOVE; }
    if (f->want_slice != f->shown_slice) return G_SOURCE_CONTINUE; /* still loading */
    long next = (f->shown_slice + 1) % f->img.nslices;
    gtk_adjustment_set_value(app->slice_adj, (double)next + 1.0);
    return G_SOURCE_CONTINUE;
}

void set_playing(AppState *app, bool on) {
    if (on && !app->play_source && app->cur && app->cur->img.nslices > 1) {
        app->play_source = g_timeout_add(PLAY_INTERVAL_MS, on_play_tick, app);
    } else if (!on && app->play_source) {
        g_source_remove(app->play_source);
        app->play_source = 0;
    }
    on = app->play_source != 0;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(app->play_btn)) != on)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->play_btn), on);
    gtk_button_set_label(GTK_BUTTON(app->play_btn), on ? "❚❚" : "▶");
}

void on_play_toggled(GtkToggleButton *btn, gpointer user_data) {
    AppState *app = user_data;
    bool on = gtk_toggle_button_get_active(btn);
    if (on != (app->play_source != 0)) set_playing(app, on);
}

void on_prev_clicked(GtkButton *b, gpointer u) { (void)b; step_slice(u, -1); }
void on_next_clicked(GtkButton *b, gpointer u) { (void)b; step_slice(u, +1); }

void on_bg_check_toggled(GtkCheckButton *btn, gpointer user_data) {
    (void)btn;
    recalc_all_frames(user_data);
}

void on_cal_changed(GtkSpinButton *spin, gpointer user_data) {
    AppState *app = user_data;
    app->cal_frac = gtk_spin_button_get_value(spin) / 100.0;
    update_reg_footnote(app);
    recalc_all_frames(app);
}


void on_grid_toggled(GtkCheckButton *c, gpointer user_data) {
    AppState *app = user_data;
    app->show_grid = gtk_check_button_get_active(c);
    redraw_frames(app);
}
