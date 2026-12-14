/* win_catalog.c — Catalog window: files, VizieR queries, marker styles, source inspector. */
#include "brewer.h"
#include <curl/curl.h>

typedef struct { const char *label, *id; } VizPreset;

/* Radio surveys first, then a few optical/IR references. "id" is the VizieR table. */
static const VizPreset kVizPresets[] = {
    {"NVSS — VLA 1.4 GHz", "VIII/65/nvss"},
    {"FIRST — VLA 1.4 GHz", "VIII/92/first14"},
    {"VLASS QL epoch 1 — VLA 3 GHz", "J/ApJS/255/30/comp"},
    {"LoTSS DR2 — LOFAR 144 MHz", "J/A+A/659/A1/catalog"},
    {"TGSS ADR1 — GMRT 150 MHz", "J/A+A/598/A78/table3"},
    {"RACS-low DR1 — ASKAP 888 MHz", "J/other/PASA/38.58/galcut"},
    {"RACS-mid — ASKAP 1.37 GHz", "J/other/PASA/41.3/sourcesm"},
    {"SUMSS — Molonglo 843 MHz", "VIII/81B/sumss212"},
    {"GLEAM EGC — MWA 72–231 MHz", "VIII/100/gleamegc"},
    {"AllWISE", "II/328/allwise"},
    {"Gaia DR3", "I/355/gaiadr3"},
    {"2MASS point sources", "II/246/out"},
};
#define N_VIZ_PRESETS (int)G_N_ELEMENTS(kVizPresets)

/* VizieR servers: the chosen one is tried first, then the others */
static const struct { const char *label, *base; } kVizServers[] = {
    {"IDIA (South Africa)", "https://vizier.idia.ac.za"},
    {"CDS (Strasbourg)", "https://vizier.cds.unistra.fr"},
    {"CfA (Harvard)", "https://vizier.cfa.harvard.edu"},
};
#define N_VIZ_SERVERS (int)G_N_ELEMENTS(kVizServers)

typedef struct CatWin {
    AppState *app;
    GtkWidget *win, *list, *status, *survey_dd, *custom_e, *radius_spin, *max_spin, *query_btn, *server_dd;
    GtkWidget *info_title, *info_view, *centre_btn, *region_btn;
    int slot;                      /* frame whose catalogs are shown */
    int sel_cat;
    long sel_row;
    int busy;
} CatWin;

static Frame *cw_frame(CatWin *w) {
    AppState *app = w->app;
    return app->cur;
}

/* ---- source inspector ---- */
static void cw_show_row(CatWin *w) {
    Frame *f = cw_frame(w);
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w->info_view));
    bool ok = f && w->sel_cat >= 0 && w->sel_cat < f->ncats && w->sel_row >= 0 && w->sel_row < f->cats[w->sel_cat]->nrow;
    gtk_widget_set_sensitive(w->centre_btn, ok);
    gtk_widget_set_sensitive(w->region_btn, ok);
    if (!ok) {
        gtk_label_set_text(GTK_LABEL(w->info_title), "Click a marker on the image to see its catalog entry.");
        gtk_text_buffer_set_text(tb, "", -1);
        return;
    }
    Catalog *c = f->cats[w->sel_cat];
    char lbl[128], t[480], a[48], b[48];
    catalog_row_label(c, w->sel_row, lbl, sizeof lbl);
    fmt_hms(c->ra[w->sel_row], true, a, sizeof a);
    fmt_hms(c->dec[w->sel_row], false, b, sizeof b);
    snprintf(t, sizeof t, "%s · %s   (%s %s)", c->name, lbl, a, b);
    gtk_label_set_text(GTK_LABEL(w->info_title), t);
    int wn = 4;
    for (int i = 0; i < c->ncol; i++) wn = MAX(wn, (int)g_utf8_strlen(c->col_name[i], -1));
    GString *s = g_string_new(NULL);
    for (int i = 0; i < c->ncol; i++) {
        const char *v = catalog_cell(c, w->sel_row, i);
        int pad = wn - (int)g_utf8_strlen(c->col_name[i], -1);
        g_string_append_printf(s, "%s%*s  %s%s%s\n", c->col_name[i], pad, "", v ? v : "—",
                               c->col_unit[i][0] && v ? "  " : "", c->col_unit[i][0] && v ? c->col_unit[i] : "");
    }
    gtk_text_buffer_set_text(tb, s->str, -1);
    g_string_free(s, TRUE);
}

static void on_cw_centre(GtkButton *b, gpointer u) {
    (void)b;
    CatWin *w = u;
    Frame *f = cw_frame(w);
    if (!f || w->sel_cat < 0 || w->sel_cat >= f->ncats) return;
    Catalog *c = f->cats[w->sel_cat];
    if (!isfinite(c->px[w->sel_row])) return;
    double sx, sy;
    int W = gtk_widget_get_width(f->area), H = gtk_widget_get_height(f->area);
    image_to_screen(f, c->px[w->sel_row], c->py[w->sel_row], &sx, &sy);
    f->view_pan_x += 0.5 * W - sx;                    /* move the source to the middle of the view */
    f->view_pan_y += 0.5 * H - sy;
    redraw_frames(w->app);
}

static void on_cw_region(GtkButton *b, gpointer u) {
    (void)b;
    CatWin *w = u;
    Frame *f = cw_frame(w);
    if (!f || w->sel_cat < 0 || w->sel_cat >= f->ncats) return;
    Catalog *c = f->cats[w->sel_cat];
    if (!isfinite(c->px[w->sel_row])) return;
    DS9Region r;
    memset(&r, 0, sizeof r);
    r.type = REG_CIRCLE;
    r.cx = c->px[w->sel_row];
    r.cy = c->py[w->sel_row];
    double ps = pixel_scale_arcsec(&f->img);
    double beam = f->img.bmaj_arcsec > 0 ? f->img.bmaj_arcsec : 0;
    r.r1 = beam > 0 && ps > 0 ? beam / ps : 5.0;      /* one beam FWHM, else 5 pixels */
    r.role = ROLE_SOURCE;
    r.style = w->app->reg_new_style;
    char lbl[64];
    catalog_row_label(c, w->sel_row, lbl, sizeof lbl);
    if (c->col_label >= 0) snprintf(r.name, sizeof r.name, "%s", lbl);
    add_region(f, r);
}

/* Select a source (from a click on the image) and show it */
void catwin_select(AppState *app, Frame *f, int cat, long row) {
    for (int k = 0; k < f->ncats; k++) f->cats[k]->sel = k == cat ? row : -1;
    gtk_widget_queue_draw(f->area);
    open_catalog_window(app);
    CatWin *w = app->catwin;
    w->sel_cat = cat;
    w->sel_row = row;
    cw_show_row(w);
}

/* ---- list of catalogs ---- */
static void cw_rebuild(CatWin *w);

static int row_index(GtkWidget *wd) { return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(wd), "cat-index")); }

static void on_cw_visible(GtkCheckButton *b, gpointer u) {
    CatWin *w = u;
    Frame *f = cw_frame(w);
    int i = row_index(GTK_WIDGET(b));
    if (!f || i >= f->ncats) return;
    f->cats[i]->visible = gtk_check_button_get_active(b);
    gtk_widget_queue_draw(f->area);
}

static void on_cw_color(GObject *o, GParamSpec *ps, gpointer u) {
    (void)ps;
    CatWin *w = u;
    Frame *f = cw_frame(w);
    int i = row_index(GTK_WIDGET(o));
    if (!f || i >= f->ncats) return;
    const GdkRGBA *c = gtk_color_dialog_button_get_rgba(GTK_COLOR_DIALOG_BUTTON(o));
    f->cats[i]->r = c->red; f->cats[i]->g = c->green; f->cats[i]->b = c->blue;
    gtk_widget_queue_draw(f->area);
}

static void on_cw_shape(GObject *o, GParamSpec *ps, gpointer u) {
    (void)ps;
    CatWin *w = u;
    Frame *f = cw_frame(w);
    int i = row_index(GTK_WIDGET(o));
    if (!f || i >= f->ncats) return;
    f->cats[i]->shape = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(o));
    gtk_widget_queue_draw(f->area);
}

static void on_cw_size(GtkSpinButton *s, gpointer u) {
    CatWin *w = u;
    Frame *f = cw_frame(w);
    int i = row_index(GTK_WIDGET(s));
    if (!f || i >= f->ncats) return;
    f->cats[i]->size = gtk_spin_button_get_value(s);
    gtk_widget_queue_draw(f->area);
}

static void on_cw_remove(GtkButton *b, gpointer u) {
    CatWin *w = u;
    Frame *f = cw_frame(w);
    int i = row_index(GTK_WIDGET(b));
    if (!f || i >= f->ncats) return;
    catalog_remove(f, i);
    if (w->sel_cat == i) w->sel_cat = -1;
    else if (w->sel_cat > i) w->sel_cat--;
    cw_rebuild(w);
    cw_show_row(w);
}

static void on_cw_save_finish(GObject *src, GAsyncResult *res, gpointer u) {
    AppState *app = u;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    CatWin *w = app->catwin;                          /* NULL if the window was closed meanwhile */
    Frame *f = w ? cw_frame(w) : NULL;
    int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(src), "cat-index"));
    if (path && f && i < f->ncats) {
        char msg[400];
        if (catalog_write_csv(f->cats[i], path)) snprintf(msg, sizeof msg, "Saved %s", path);
        else snprintf(msg, sizeof msg, "Cannot write %s", path);
        gtk_label_set_text(GTK_LABEL(w->status), msg);
    }
    g_free(path);
}

static void on_cw_save(GtkButton *b, gpointer u) {
    CatWin *w = u;
    Frame *f = cw_frame(w);
    int i = row_index(GTK_WIDGET(b));
    if (!f || i >= f->ncats) return;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Save catalog (CSV)");
    char name[200];
    char *stem = hips_sanitize(f->cats[i]->name);
    snprintf(name, sizeof name, "%s.csv", stem);
    g_free(stem);
    gtk_file_dialog_set_initial_name(dlg, name);
    g_object_set_data(G_OBJECT(dlg), "cat-index", GINT_TO_POINTER(i));
    gtk_file_dialog_save(dlg, GTK_WINDOW(w->win), NULL, on_cw_save_finish, w->app);
    g_object_unref(dlg);
}

static GtkWidget *tag(GtkWidget *wd, int i) {
    g_object_set_data(G_OBJECT(wd), "cat-index", GINT_TO_POINTER(i));
    return wd;
}

static void cw_rebuild(CatWin *w) {
    GtkWidget *ch;
    while ((ch = gtk_widget_get_first_child(w->list))) gtk_list_box_remove(GTK_LIST_BOX(w->list), ch);
    Frame *f = cw_frame(w);
    w->slot = f ? f->slot : -1;
    if (!f || f->ncats == 0) {
        GtkWidget *l = gtk_label_new("No catalogs on this frame. Open a file or query VizieR below.");
        gtk_widget_add_css_class(l, "dim-label");
        gtk_widget_set_margin_top(l, 8);
        gtk_widget_set_margin_bottom(l, 8);
        gtk_list_box_append(GTK_LIST_BOX(w->list), l);
        return;
    }
    for (int i = 0; i < f->ncats; i++) {
        Catalog *c = f->cats[i];
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_margin_top(row, 3);
        gtk_widget_set_margin_bottom(row, 3);
        GtkWidget *vis = tag(gtk_check_button_new(), i);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(vis), c->visible);
        gtk_widget_set_tooltip_text(vis, "Show the markers");
        g_signal_connect(vis, "toggled", G_CALLBACK(on_cw_visible), w);
        GtkWidget *col = tag(color_button_new(), i);
        color_button_set(col, c->r, c->g, c->b);
        g_signal_connect(col, "notify::rgba", G_CALLBACK(on_cw_color), w);
        char txt[300];
        snprintf(txt, sizeof txt, "%s\n%ld rows · %ld on the image", c->name, c->nrow, catalog_count_on_image(f, c));
        GtkWidget *lab = gtk_label_new(txt);
        gtk_label_set_xalign(GTK_LABEL(lab), 0);
        gtk_label_set_ellipsize(GTK_LABEL(lab), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(lab, TRUE);
        gtk_widget_set_tooltip_text(lab, c->origin);
        GtkWidget *shp = tag(gtk_drop_down_new_from_strings(kCatShapeNames), i);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(shp), (guint)c->shape);
        g_signal_connect(shp, "notify::selected", G_CALLBACK(on_cw_shape), w);
        GtkWidget *sz = tag(gtk_spin_button_new_with_range(3, 80, 1), i);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(sz), c->size);
        gtk_widget_set_tooltip_text(sz, "Marker size (screen pixels)");
        g_signal_connect(sz, "value-changed", G_CALLBACK(on_cw_size), w);
        GtkWidget *sv = tag(gtk_button_new_with_label("CSV…"), i);
        gtk_widget_set_tooltip_text(sv, "Save this catalog as CSV");
        g_signal_connect(sv, "clicked", G_CALLBACK(on_cw_save), w);
        GtkWidget *rm = tag(gtk_button_new_with_label("×"), i);
        gtk_widget_set_tooltip_text(rm, "Remove this catalog");
        g_signal_connect(rm, "clicked", G_CALLBACK(on_cw_remove), w);
        gtk_box_append(GTK_BOX(row), vis);
        gtk_box_append(GTK_BOX(row), col);
        gtk_box_append(GTK_BOX(row), lab);
        gtk_box_append(GTK_BOX(row), shp);
        gtk_box_append(GTK_BOX(row), sz);
        gtk_box_append(GTK_BOX(row), sv);
        gtk_box_append(GTK_BOX(row), rm);
        gtk_list_box_append(GTK_LIST_BOX(w->list), row);
    }
}

/* Default query radius: the half-diagonal of the frame image (arcmin) */
static double frame_radius_arcmin(Frame *f) {
    double ps = f && f->img.has_wcs ? pixel_scale_arcsec(&f->img) : 0;
    if (ps <= 0) return 10.0;
    return fmin(600.0, fmax(0.1, 0.5 * hypot(f->img.width, f->img.height) * ps / 60.0));
}

/* Called when the current frame or its catalogs change */
void catwin_refresh(AppState *app) {
    CatWin *w = app->catwin;
    if (!w) return;
    Frame *f = cw_frame(w);
    if (!f || f->slot != w->slot) {
        w->sel_cat = -1;
        if (f) gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->radius_spin), frame_radius_arcmin(f));
    }
    if (w->sel_cat >= 0 && (!f || w->sel_cat >= f->ncats)) w->sel_cat = -1;
    cw_rebuild(w);
    cw_show_row(w);
    bool sky = f && f->img.has_wcs;
    gtk_widget_set_sensitive(w->query_btn, sky && !w->busy);
}

/* ---- adding catalogs ---- */
static bool cw_check_frame(CatWin *w, Frame *f) {
    if (!f || !f->data) { gtk_label_set_text(GTK_LABEL(w->status), "Open an image first."); return false; }
    if (!f->img.has_wcs) { gtk_label_set_text(GTK_LABEL(w->status), "This image has no celestial WCS."); return false; }
    return true;
}

static void cw_added(CatWin *w, Frame *f, Catalog *c) {
    catalog_attach(f, c);
    char msg[400];
    long on = catalog_count_on_image(f, c);
    snprintf(msg, sizeof msg, "%s: %ld sources, %ld on the image.", c->name, c->nrow, on);
    gtk_label_set_text(GTK_LABEL(w->status), msg);
    cw_rebuild(w);
}

static void on_cw_open_finish(GObject *src, GAsyncResult *res, gpointer u) {
    AppState *app = u;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    CatWin *w = app->catwin;
    Frame *f = app->cur;
    if (path && w && cw_check_frame(w, f)) {
        char err[400] = "";
        Catalog *c = catalog_read(path, err, sizeof err);
        if (c) cw_added(w, f, c);
        else {
            char *bn = g_path_get_basename(path), msg[600];
            snprintf(msg, sizeof msg, "%s: %s", bn, err);
            gtk_label_set_text(GTK_LABEL(w->status), msg);
            g_free(bn);
        }
    }
    g_free(path);
}

static void on_cw_open(GtkButton *b, gpointer u) {
    (void)b;
    CatWin *w = u;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Open a catalog");
    static const char *const pats[] = {"*.csv", "*.tsv", "*.txt", "*.dat", "*.xml", "*.vot", "*.votable",
                                       "*.fits", "*.fit", "*.fts", "*.fits.gz", "*.CSV", "*.XML", "*.FITS", NULL};
    GListModel *filters = make_filters("Tables (CSV, TSV, VOTable, FITS)", pats);
    gtk_file_dialog_set_filters(dlg, filters);
    g_object_unref(filters);
    gtk_file_dialog_open(dlg, GTK_WINDOW(w->win), NULL, on_cw_open_finish, w->app);
    g_object_unref(dlg);
}

/* ---- VizieR ---- */
typedef struct {
    AppState *app;
    int slot, gen;
    char id[160], label[160], query[900], path[PATH_MAX], server[80];
    int server0;
    double ra, dec, rdeg;
    long max;
    Catalog *cat;
    char err[400];
} VizJob;

static size_t viz_write(void *p, size_t sz, size_t n, void *fp) { return fwrite(p, sz, n, fp); }

/* Download the query result from one server; true with an HTTP 200 VOTable */
static bool viz_fetch(const char *url, const char *path, char *err, size_t n) {
    FILE *fp = g_fopen(path, "wb");
    if (!fp) { snprintf(err, n, "Cannot write to the cache folder."); return false; }
    CURL *c = curl_easy_init();
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, viz_write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Brewer/1.0 (FITS viewer)");
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 180L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    CURLcode rc = curl_easy_perform(c);
    long http = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &http);
    curl_easy_cleanup(c);
    fclose(fp);
    if (rc != CURLE_OK) { snprintf(err, n, "%s", curl_easy_strerror(rc)); return false; }
    if (http != 200) { snprintf(err, n, "HTTP %ld", http); return false; }
    char head[600] = "";                               /* an error page instead of a VOTable? */
    FILE *hp = g_fopen(path, "rb");
    if (hp) { size_t r = fread(head, 1, sizeof head - 1, hp); head[r] = 0; fclose(hp); }
    if (!strstr(head, "<VOTABLE") && !strstr(head, "<?xml")) { snprintf(err, n, "not a VOTable reply"); return false; }
    return true;
}

static void viz_thread(GTask *task, gpointer src, gpointer data, GCancellable *cc) {
    (void)src; (void)cc;
    VizJob *j = data;
    char tmp[PATH_MAX + 8], errs[400] = "", e[160];
    snprintf(tmp, sizeof tmp, "%s.part", j->path);
    bool ok = false;
    for (int k = 0; k < N_VIZ_SERVERS && !ok; k++) {
        int s = (j->server0 + k) % N_VIZ_SERVERS;
        char url[1100];
        snprintf(url, sizeof url, "%s/viz-bin/votable?%s", kVizServers[s].base, j->query);
        ok = viz_fetch(url, tmp, e, sizeof e);
        if (ok) snprintf(j->server, sizeof j->server, "%s", kVizServers[s].label);
        else {
            size_t L = strlen(errs);
            snprintf(errs + L, sizeof errs - L, "%s%s: %s", L ? "; " : "", kVizServers[s].label, e);
        }
    }
    if (!ok) {
        snprintf(j->err, sizeof j->err, "VizieR query failed (%s).", errs);
        g_remove(tmp);
        g_task_return_boolean(task, TRUE);
        return;
    }
    g_rename(tmp, j->path);
    char err[400] = "";
    j->cat = catalog_read(j->path, err, sizeof err);
    if (!j->cat) {
        if (strstr(err, "no rows")) snprintf(j->err, sizeof j->err, "No %s sources within %.3g′.", j->label, j->rdeg * 60);
        else snprintf(j->err, sizeof j->err, "%s", err);
        g_remove(j->path);
    }
    g_task_return_boolean(task, TRUE);
}

static void viz_done(GObject *src, GAsyncResult *res, gpointer data) {
    (void)src;
    VizJob *j = data;
    g_task_propagate_boolean(G_TASK(res), NULL);
    AppState *app = j->app;
    CatWin *w = app->catwin;
    Frame *f = &app->frames[j->slot];
    if (w) {
        w->busy = 0;
        gtk_widget_set_sensitive(w->query_btn, TRUE);
    }
    if (j->cat && f->in_use && f->file_gen == j->gen) {
        snprintf(j->cat->name, sizeof j->cat->name, "%.100s (VizieR)", j->label);
        snprintf(j->cat->origin, sizeof j->cat->origin, "VizieR %s (%s) · centre %.5f %+.5f · radius %.4g° · max %ld rows",
                 j->id, j->server, j->ra, j->dec, j->rdeg, j->max);
        if (w && app->cur == f) cw_added(w, f, j->cat);
        else catalog_attach(f, j->cat);
        if (w && j->cat->nrow >= j->max) {
            char msg[400];
            snprintf(msg, sizeof msg, "%s: %ld sources (the maximum asked; raise “Max rows” for more).", j->label, j->cat->nrow);
            gtk_label_set_text(GTK_LABEL(w->status), msg);
        }
        j->cat = NULL;
    } else if (w) {
        gtk_label_set_text(GTK_LABEL(w->status), j->err[0] ? j->err : "The frame changed during the query.");
    }
    catalog_free(j->cat);
    g_free(j);
}

/* Start a VizieR cone search around the frame centre */
void catalog_query_vizier(AppState *app, Frame *f, const char *id, const char *label, double radius_deg, long max_rows) {
    VizJob *j = g_new0(VizJob, 1);
    j->app = app;
    j->slot = f->slot;
    j->gen = f->file_gen;
    snprintf(j->id, sizeof j->id, "%s", id);
    snprintf(j->label, sizeof j->label, "%s", label);
    j->rdeg = radius_deg;
    j->max = max_rows;
    pix_to_icrs(&f->img, 0.5 * (f->img.width - 1), 0.5 * (f->img.height - 1), &j->ra, &j->dec);
    char c[64], *ce, *se;
    snprintf(c, sizeof c, "%.6f %+.6f", j->ra, j->dec);
    ce = g_uri_escape_string(c, NULL, FALSE);
    se = g_uri_escape_string(id, NULL, FALSE);
    snprintf(j->query, sizeof j->query,
             "-source=%s&-c=%s&-c.eq=J2000&-c.rd=%.6f&-out.max=%ld&-out.add=_RAJ,_DEJ&-oc.form=dec&-sort=_r",
             se, ce, radius_deg, max_rows);
    j->server0 = app->viz_server >= 0 && app->viz_server < N_VIZ_SERVERS ? app->viz_server : 0;
    g_free(ce);
    g_free(se);
    char *dir = hips_cache_dir("catalogs"), *stem = hips_sanitize(id), name[300];
    snprintf(name, sizeof name, "%s_%.5f_%+.5f_%.4f_%ld.vot", stem, j->ra, j->dec, radius_deg, max_rows);
    char *p = g_build_filename(dir, name, NULL);
    snprintf(j->path, sizeof j->path, "%s", p);
    g_free(p); g_free(dir); g_free(stem);
    if (app->catwin) {
        app->catwin->busy = 1;
        gtk_widget_set_sensitive(app->catwin->query_btn, FALSE);
        char msg[300];
        snprintf(msg, sizeof msg, "Querying VizieR for %s within %.3g′…", label, radius_deg * 60);
        gtk_label_set_text(GTK_LABEL(app->catwin->status), msg);
    }
    GTask *t = g_task_new(NULL, NULL, viz_done, j);
    g_task_set_task_data(t, j, NULL);
    g_task_run_in_thread(t, viz_thread);
    g_object_unref(t);
}

static void on_cw_survey(GObject *o, GParamSpec *ps, gpointer u) {
    (void)ps;
    CatWin *w = u;
    gtk_widget_set_sensitive(w->custom_e, gtk_drop_down_get_selected(GTK_DROP_DOWN(o)) == (guint)N_VIZ_PRESETS);
}

static void on_cw_server(GObject *o, GParamSpec *ps, gpointer u) {
    (void)ps;
    CatWin *w = u;
    w->app->viz_server = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(o));
    settings_save(w->app);
}

static void on_cw_query(GtkButton *b, gpointer u) {
    (void)b;
    CatWin *w = u;
    Frame *f = cw_frame(w);
    if (!cw_check_frame(w, f) || w->busy) return;
    guint k = gtk_drop_down_get_selected(GTK_DROP_DOWN(w->survey_dd));
    char id[160], label[160];
    if (k < (guint)N_VIZ_PRESETS) {
        snprintf(id, sizeof id, "%s", kVizPresets[k].id);
        snprintf(label, sizeof label, "%s", kVizPresets[k].label);
        char *e = strstr(label, " — ");
        if (e) *e = 0;
    } else {
        snprintf(id, sizeof id, "%s", gtk_editable_get_text(GTK_EDITABLE(w->custom_e)));
        g_strstrip(id);
        if (!id[0]) { gtk_label_set_text(GTK_LABEL(w->status), "Type a VizieR table, e.g. VIII/65/nvss."); return; }
        snprintf(label, sizeof label, "%s", id);
    }
    catalog_query_vizier(w->app, f, id, label, gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->radius_spin)) / 60.0,
                         (long)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->max_spin)));
}

static void on_cw_destroy(GtkWidget *wd, gpointer u) {
    (void)wd;
    CatWin *w = u;
    w->app->catwin = NULL;
    g_free(w);
}

void open_catalog_window(AppState *app) {
    if (app->catwin) { catwin_refresh(app); gtk_window_present(GTK_WINDOW(app->catwin->win)); return; }
    CatWin *w = g_new0(CatWin, 1);
    w->app = app;
    w->sel_cat = -1;
    w->slot = -2;
    GtkWidget *win = gtk_window_new();
    w->win = win;
    add_close_keys(win);
    gtk_window_set_title(GTK_WINDOW(win), "Catalogs");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_default_size(GTK_WINDOW(win), 640, 640);
    g_signal_connect(win, "destroy", G_CALLBACK(on_cw_destroy), w);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(box, 10); gtk_widget_set_margin_bottom(box, 10);
    gtk_widget_set_margin_start(box, 10); gtk_widget_set_margin_end(box, 10);
    gtk_window_set_child(GTK_WINDOW(win), box);

    /* list */
    w->list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(w->list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(w->list, "boxed-list");
    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), w->list);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sc), 120);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sc), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sc), 220);
    gtk_box_append(GTK_BOX(box), sc);

    /* file + VizieR */
    GtkWidget *g = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(g), 6);
    gtk_grid_set_column_spacing(GTK_GRID(g), 8);
    GtkWidget *ob = button_p("Open file…", "CSV, TSV or text table, VOTable (.xml, .vot) or FITS table, with RA/Dec "
                             "columns in degrees or sexagesimal", G_CALLBACK(on_cw_open), w);
    GtkWidget *l0 = gtk_label_new("File");
    gtk_label_set_xalign(GTK_LABEL(l0), 0);
    gtk_grid_attach(GTK_GRID(g), l0, 0, 0, 1, 1);
    gtk_widget_set_halign(ob, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(g), ob, 1, 0, 3, 1);

    const char *names[N_VIZ_PRESETS + 2];
    for (int i = 0; i < N_VIZ_PRESETS; i++) names[i] = kVizPresets[i].label;
    names[N_VIZ_PRESETS] = "Other VizieR table…";
    names[N_VIZ_PRESETS + 1] = NULL;
    w->survey_dd = gtk_drop_down_new_from_strings(names);
    gtk_widget_set_hexpand(w->survey_dd, TRUE);
    g_signal_connect(w->survey_dd, "notify::selected", G_CALLBACK(on_cw_survey), w);
    GtkWidget *l1 = gtk_label_new("VizieR");
    gtk_label_set_xalign(GTK_LABEL(l1), 0);
    gtk_grid_attach(GTK_GRID(g), l1, 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(g), w->survey_dd, 1, 1, 3, 1);
    w->custom_e = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(w->custom_e), "VizieR table, e.g. VIII/65/nvss or J/A+A/659/A1/catalog");
    gtk_widget_set_sensitive(w->custom_e, FALSE);
    gtk_grid_attach(GTK_GRID(g), w->custom_e, 1, 2, 3, 1);
    GtkWidget *l2 = gtk_label_new("Radius");
    gtk_label_set_xalign(GTK_LABEL(l2), 0);
    gtk_grid_attach(GTK_GRID(g), l2, 0, 3, 1, 1);
    GtkWidget *rr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    w->radius_spin = gtk_spin_button_new_with_range(0.1, 600, 0.5);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(w->radius_spin), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->radius_spin), frame_radius_arcmin(app->cur));
    gtk_widget_set_tooltip_text(w->radius_spin, "Around the image centre; the default covers the whole image");
    gtk_box_append(GTK_BOX(rr), w->radius_spin);
    gtk_box_append(GTK_BOX(rr), gtk_label_new("arcmin    Max rows"));
    w->max_spin = gtk_spin_button_new_with_range(100, 500000, 1000);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->max_spin), 20000);
    gtk_box_append(GTK_BOX(rr), w->max_spin);
    w->query_btn = gtk_button_new_with_label("Query");
    gtk_widget_add_css_class(w->query_btn, "suggested-action");
    g_signal_connect(w->query_btn, "clicked", G_CALLBACK(on_cw_query), w);
    GtkWidget *sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(sp, TRUE);
    gtk_box_append(GTK_BOX(rr), sp);
    gtk_box_append(GTK_BOX(rr), w->query_btn);
    gtk_grid_attach(GTK_GRID(g), rr, 1, 3, 3, 1);
    GtkWidget *l3 = gtk_label_new("Server");
    gtk_label_set_xalign(GTK_LABEL(l3), 0);
    gtk_grid_attach(GTK_GRID(g), l3, 0, 4, 1, 1);
    const char *srv[N_VIZ_SERVERS + 1];
    for (int i = 0; i < N_VIZ_SERVERS; i++) srv[i] = kVizServers[i].label;
    srv[N_VIZ_SERVERS] = NULL;
    w->server_dd = gtk_drop_down_new_from_strings(srv);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(w->server_dd), (guint)(app->viz_server >= 0 && app->viz_server < N_VIZ_SERVERS ? app->viz_server : 0));
    gtk_widget_set_tooltip_text(w->server_dd, "VizieR mirror asked first; the others are tried if it fails");
    g_signal_connect(w->server_dd, "notify::selected", G_CALLBACK(on_cw_server), w);
    gtk_widget_set_halign(w->server_dd, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(g), w->server_dd, 1, 4, 3, 1);
    gtk_box_append(GTK_BOX(box), g);
    w->status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(w->status), 0);
    gtk_label_set_wrap(GTK_LABEL(w->status), TRUE);
    gtk_widget_add_css_class(w->status, "dim-label");
    gtk_box_append(GTK_BOX(box), w->status);

    /* inspector */
    gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    GtkWidget *ir = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    w->info_title = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(w->info_title), 0);
    gtk_label_set_ellipsize(GTK_LABEL(w->info_title), PANGO_ELLIPSIZE_END);
    gtk_label_set_selectable(GTK_LABEL(w->info_title), TRUE);
    gtk_widget_set_hexpand(w->info_title, TRUE);
    w->centre_btn = button_p("Centre", "Move the view to this source", G_CALLBACK(on_cw_centre), w);
    w->region_btn = button_p("Region", "Circle region (one beam) at this source", G_CALLBACK(on_cw_region), w);
    gtk_box_append(GTK_BOX(ir), w->info_title);
    gtk_box_append(GTK_BOX(ir), w->centre_btn);
    gtk_box_append(GTK_BOX(ir), w->region_btn);
    gtk_box_append(GTK_BOX(box), ir);
    w->info_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(w->info_view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(w->info_view), TRUE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(w->info_view), 6);
    GtkWidget *isc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(isc), w->info_view);
    gtk_widget_set_vexpand(isc, TRUE);
    gtk_box_append(GTK_BOX(box), isc);

    app->catwin = w;
    catwin_refresh(app);
    gtk_window_present(GTK_WINDOW(win));
}

void on_catalogs_clicked(GtkButton *b, gpointer user_data) { (void)b; open_catalog_window(user_data); }
