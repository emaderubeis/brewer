/* win_hips.c — HiPS survey browser window. */
#include "brewer.h"

/* ------------------------------------------------------------------ dialog */

static const char *const kRegimes[] = {"All", "Radio", "Millimeter", "Infrared", "Optical", "UV", "EUV", "X-ray", "Gamma-ray", NULL};

static char *hips_list_cache_path(void) {
    char *d = hips_cache_dir(NULL);
    char *p = g_build_filename(d, "hipslist.txt", NULL);
    g_free(d);
    return p;
}

static bool hips_match(const HipsEntry *e, char **tokens, const char *regime) {
    if (regime && e->regime && !strstr(e->regime, regime)) {
        /* obs_regime spelling varies (Millimeter/Millimetre, X-ray/Xray) */
        char *lr = g_ascii_strdown(e->regime, -1), *lq = g_ascii_strdown(regime, -1);
        bool ok = strncmp(lr, lq, 4) == 0 || strstr(lr, lq);
        g_free(lr); g_free(lq);
        if (!ok) return false;
    } else if (regime && !e->regime) return false;
    if (!tokens) return true;
    char *hay = g_ascii_strdown(e->title, -1);
    char *hid = g_ascii_strdown(e->id, -1);
    bool ok = true;
    for (char **t = tokens; *t && ok; t++)
        if (**t && !strstr(hay, *t) && !strstr(hid, *t)) ok = false;
    g_free(hay); g_free(hid);
    return ok;
}

static void hips_refilter(struct HipsWin *h) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(h->listbox))) gtk_list_box_remove(GTK_LIST_BOX(h->listbox), child);
    if (!h->entries) return;
    char *q = g_ascii_strdown(gtk_editable_get_text(GTK_EDITABLE(h->search)), -1);
    char **tokens = *q ? g_strsplit_set(q, " \t", -1) : NULL;
    guint ri = gtk_drop_down_get_selected(GTK_DROP_DOWN(h->regime));
    const char *regime = (ri > 0 && ri < G_N_ELEMENTS(kRegimes) - 1) ? kRegimes[ri] : NULL;
    int shown = 0, matched = 0;
    for (guint i = 0; i < h->entries->len; i++) {
        HipsEntry *e = g_ptr_array_index(h->entries, i);
        if (!hips_match(e, tokens, regime)) continue;
        matched++;
        if (shown >= HIPS_SHOW_MAX) continue;
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
        gtk_widget_set_margin_top(row, 3); gtk_widget_set_margin_bottom(row, 3);
        gtk_widget_set_margin_start(row, 6); gtk_widget_set_margin_end(row, 6);
        GtkWidget *t = gtk_label_new(e->title);
        gtk_label_set_xalign(GTK_LABEL(t), 0);
        gtk_label_set_ellipsize(GTK_LABEL(t), PANGO_ELLIPSIZE_END);
        char meta[512];
        char ord[24] = "";
        if (e->order >= 0) snprintf(ord, sizeof(ord), " · order %d", e->order);
        snprintf(meta, sizeof(meta), "%s · %s%s%s%s%s", e->id, e->regime && *e->regime ? e->regime : "—",
                 e->formats && *e->formats ? " · " : "", e->formats ? e->formats : "", ord,
                 e->builtin ? " · built-in" : "");
        GtkWidget *m = gtk_label_new(meta);
        gtk_label_set_xalign(GTK_LABEL(m), 0);
        gtk_label_set_ellipsize(GTK_LABEL(m), PANGO_ELLIPSIZE_END);
        gtk_widget_add_css_class(m, "dim-label");
        gtk_widget_add_css_class(m, "mono-small");
        gtk_box_append(GTK_BOX(row), t);
        gtk_box_append(GTK_BOX(row), m);
        gtk_list_box_append(GTK_LIST_BOX(h->listbox), row);
        GtkWidget *lbr = gtk_widget_get_parent(row);
        g_object_set_data(G_OBJECT(lbr), "entry", e);
        if (e == h->sel) gtk_list_box_select_row(GTK_LIST_BOX(h->listbox), GTK_LIST_BOX_ROW(lbr));
        shown++;
    }
    g_strfreev(tokens);
    g_free(q);
    if (matched > shown) {
        char more[96];
        snprintf(more, sizeof(more), "… %d more — refine the filter", matched - shown);
        GtkWidget *l = gtk_label_new(more);
        gtk_widget_add_css_class(l, "dim-label");
        gtk_list_box_append(GTK_LIST_BOX(h->listbox), l);
        gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(gtk_widget_get_parent(l)), FALSE);
    } else if (matched == 0) {
        GtkWidget *l = gtk_label_new("No survey matches the filter.");
        gtk_widget_add_css_class(l, "dim-label");
        gtk_list_box_append(GTK_LIST_BOX(h->listbox), l);
        gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(gtk_widget_get_parent(l)), FALSE);
    }
}

static void hips_set_entries(struct HipsWin *h, GPtrArray *list, bool fallback) {
    h->sel = NULL;
    if (h->entries) g_ptr_array_unref(h->entries);
    h->entries = list;
    h->list_is_fallback = fallback;
    hips_refilter(h);
}

static void hips_start_list(struct HipsWin *h) {
    if (h->lj) return;
    HipsListJob *lj = g_new0(HipsListJob, 1);
    const char *cu = gtk_editable_get_text(GTK_EDITABLE(h->list_url));
    if (cu && *cu) lj->custom_url = g_strdup(cu);
    h->lj = lj;
    gtk_widget_set_sensitive(h->refresh_btn, FALSE);
    gtk_label_set_text(GTK_LABEL(h->list_status), "Fetching the survey list…");
    lj->thread = g_thread_new("hips-list", hips_list_thread, lj);
}

static void hips_load_cached_list(struct HipsWin *h) {
    char *p = hips_list_cache_path();
    gchar *data = NULL; gsize len = 0;
    if (g_file_get_contents(p, &data, &len, NULL) && len > 0) {
        GPtrArray *l = hips_parse_list(data, len);
        char hdr[256] = "";
        const char *a = g_str_has_prefix(data, "# Brewer HiPS list | ") ? data + strlen("# Brewer HiPS list | ")
                      : g_str_has_prefix(data, "# EMAviewer HiPS list | ") ? data + strlen("# EMAviewer HiPS list | ") : NULL;
        if (a) {
            const char *nl = strchr(a, '\n');
            snprintf(hdr, sizeof(hdr), "%.*s", (int)(nl ? nl - a : 0), a);
        }
        if (l->len) {
            char msg[400];
            snprintf(msg, sizeof(msg), "%u image HiPS · cached list (%s)", l->len, hdr);
            gtk_label_set_text(GTK_LABEL(h->list_status), msg);
            hips_set_entries(h, l, false);
        } else g_ptr_array_unref(l);
    }
    g_free(data);
    if (!h->entries) {
        hips_set_entries(h, hips_builtin_list(), true);
        gtk_label_set_text(GTK_LABEL(h->list_status), "Built-in list of common surveys (no list fetched yet)");
    }
    g_free(p);
}

static void hips_finish_list(struct HipsWin *h) {
    HipsListJob *lj = h->lj;
    g_thread_join(lj->thread);
    h->lj = NULL;
    gtk_widget_set_sensitive(h->refresh_btn, TRUE);
    if (lj->list) {
        char *p = hips_list_cache_path();
        g_file_set_contents(p, lj->raw, -1, NULL);
        g_free(p);
        gtk_label_set_text(GTK_LABEL(h->list_status), lj->msg);
        hips_set_entries(h, lj->list, false);
        lj->list = NULL;
    } else {
        char msg[700];
        const char *have = h->list_is_fallback ? "showing the built-in list" : "keeping the cached list";
        snprintf(msg, sizeof(msg), "List not updated: %s — %s", lj->msg, have);
        gtk_label_set_text(GTK_LABEL(h->list_status), msg);
    }
    g_free(lj->raw);
    g_free(lj->custom_url);
    g_free(lj);
}

static Frame *hips_src_frame(struct HipsWin *h) {
    Frame *f = &h->app->frames[h->src_slot];
    return (f->in_use && f->file_gen == h->src_gen) ? f : NULL;
}

static void hips_update_grid_info(struct HipsWin *h) {
    AppState *app = h->app;
    if (!h->job) {           /* follow the current frame while idle */
        h->src_slot = app->cur ? app->cur->slot : 0;
        h->src_gen = app->cur ? app->cur->file_gen : 0;
    }
    Frame *f = hips_src_frame(h);
    FITSImage o;
    int d;
    bool whole = gtk_drop_down_get_selected(GTK_DROP_DOWN(h->area)) == 1;
    char buf[400];
    if (!f || !frame_loaded(f)) snprintf(buf, sizeof(buf), "Load an image with a celestial WCS first.");
    else if (!f->img.has_wcs) snprintf(buf, sizeof(buf), "Frame %d has no celestial WCS%s%s", frame_number(app, f),
                                       f->img.wcs_note[0] ? ": " : ".", f->img.wcs_note);
    else if (!hips_grid(f, whole, &o, &d)) snprintf(buf, sizeof(buf), "The view is too small.");
    else {
        double ra, dec;
        char a[32], b[32];
        pix_to_world(&o, (o.width - 1) * 0.5, (o.height - 1) * 0.5, &ra, &dec);
        if (o.is_galactic) { snprintf(a, sizeof(a), "l %.4f°", ra); snprintf(b, sizeof(b), "b %+.4f°", dec); }
        else format_sexagesimal(ra, dec, a, sizeof(a), b, sizeof(b));
        double ps = pixel_scale_arcsec(&o);
        snprintf(buf, sizeof(buf), "→ %ld × %ld px at %.3g″ (%.3g′ × %.3g′), centre %s %s, %s grid of frame %d%s",
                 o.width, o.height, ps, o.width * ps / 60.0, o.height * ps / 60.0, a, b,
                 o.proj, frame_number(app, f), d > 1 ? " (binned)" : "");
        wcs_unref(&o);
    }
    gtk_label_set_text(GTK_LABEL(h->grid_info), buf);
    gtk_widget_set_sensitive(h->go_btn, h->job || (f && f->img.has_wcs));
}

static void hips_finish_job(struct HipsWin *h) {
    HipsJob *j = h->job;
    g_thread_join(j->thread);
    h->job = NULL;
    gtk_button_set_label(GTK_BUTTON(h->go_btn), "Load in new frame");
    gtk_widget_add_css_class(h->go_btn, "suggested-action");
    gtk_widget_remove_css_class(h->go_btn, "destructive-action");
    AppState *app = h->app;
    if (g_atomic_int_get(&j->ok)) {
        char msg[600];
        snprintf(msg, sizeof(msg), "Done: %s", j->info);
        gtk_label_set_text(GTK_LABEL(h->status), msg);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(h->progress), 1.0);
        Frame *src = hips_src_frame(h);
        Frame *f = frame_new(app);
        if (f) {
            if (gtk_check_button_get_active(GTK_CHECK_BUTTON(h->tile_check))) {
                gtk_check_button_set_active(GTK_CHECK_BUTTON(app->lock_check), TRUE);
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->tile_btn), TRUE);
            }
            set_current_frame(app, f);
            open_fits_into(f, j->out_path);
            if (src && frame_loaded(f)) sync_frame_from(f, src);
        }
    } else if (j->err[0]) {
        gtk_label_set_text(GTK_LABEL(h->status), j->err);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(h->progress), 0.0);
    } else {
        gtk_label_set_text(GTK_LABEL(h->status), "Cancelled.");
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(h->progress), 0.0);
    }
    hips_job_free(j);
    hips_update_grid_info(h);
}

static gboolean hips_tick(gpointer u) {
    struct HipsWin *h = u;
    if (h->lj && g_atomic_int_get(&h->lj->done)) hips_finish_list(h);
    if (h->job) {
        HipsJob *j = h->job;
        if (g_atomic_int_get(&j->done)) { hips_finish_job(h); return G_SOURCE_CONTINUE; }
        int ph = g_atomic_int_get(&j->phase), tot = g_atomic_int_get(&j->tiles_total), dn = g_atomic_int_get(&j->tiles_done);
        char msg[300];
        if (ph == 0) { snprintf(msg, sizeof(msg), "Reading the HiPS properties…"); gtk_progress_bar_pulse(GTK_PROGRESS_BAR(h->progress)); }
        else if (ph == 1) { snprintf(msg, sizeof(msg), "Computing the HEALPix tiles…"); gtk_progress_bar_pulse(GTK_PROGRESS_BAR(h->progress)); }
        else if (ph == 2) {
            snprintf(msg, sizeof(msg), "Tiles %d / %d  (order %d, %s)%s", dn, tot, j->order, j->ext,
                     g_atomic_int_get(&j->tiles_missing) ? " · some outside the survey" : "");
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(h->progress), tot ? (double)dn / tot : 0);
        } else snprintf(msg, sizeof(msg), "Writing the cutout…");
        gtk_label_set_text(GTK_LABEL(h->status), msg);
    } else {
        hips_update_grid_info(h);
    }
    return G_SOURCE_CONTINUE;
}

static void on_hips_row_selected(GtkListBox *lb, GtkListBoxRow *row, gpointer u) {
    (void)lb;
    struct HipsWin *h = u;
    if (!row) return;
    HipsEntry *e = g_object_get_data(G_OBJECT(row), "entry");
    if (!e) return;
    h->sel = e;
    char *first = g_strdup(e->urls);
    char *nl = strchr(first, '\n');
    if (nl) *nl = 0;
    gtk_editable_set_text(GTK_EDITABLE(h->url), first);
    g_free(first);
    double a, b, p;
    char bb[64] = "";
    if (hips_beam_for(e->id, &a, &b, &p)) snprintf(bb, sizeof(bb), "%g %g %g", a, b, p);
    gtk_editable_set_text(GTK_EDITABLE(h->beam), bb);
}

static void on_hips_filter_changed(GtkWidget *w, gpointer u) { (void)w; hips_refilter(u); }
static void on_hips_regime_changed(GObject *o, GParamSpec *ps, gpointer u) { (void)o; (void)ps; hips_refilter(u); }
static void on_hips_area_changed(GObject *o, GParamSpec *ps, gpointer u) { (void)o; (void)ps; hips_update_grid_info(u); }
static void on_hips_refresh(GtkButton *b, gpointer u) { (void)b; hips_start_list(u); }

static void on_hips_go(GtkButton *btn, gpointer u) {
    (void)btn;
    struct HipsWin *h = u;
    if (h->job) { g_atomic_int_set(&h->job->cancel, 1); return; }
    Frame *f = hips_src_frame(h);
    const char *url = gtk_editable_get_text(GTK_EDITABLE(h->url));
    if (!f || !url || !*url) {
        gtk_label_set_text(GTK_LABEL(h->status), !f ? "No frame with a WCS." : "Choose a survey or type a HiPS URL / folder.");
        return;
    }
    HipsJob *j = g_new0(HipsJob, 1);
    int d;
    if (!hips_grid(f, gtk_drop_down_get_selected(GTK_DROP_DOWN(h->area)) == 1, &j->out, &d)) {
        g_free(j);
        gtk_label_set_text(GTK_LABEL(h->status), "This frame has no usable celestial WCS.");
        return;
    }
    /* URL list: the typed one first, then the selected entry's mirrors */
    GString *u2 = g_string_new(url);
    char *first_sel = NULL;
    if (h->sel) {
        first_sel = g_strdup(h->sel->urls);
        char *nl = strchr(first_sel, '\n');
        if (nl) *nl = 0;
    }
    bool same = h->sel && first_sel && !strcmp(first_sel, url);
    if (same) {
        char **parts = g_strsplit(h->sel->urls, "\n", -1);
        for (char **q = parts; *q; q++) if (strcmp(*q, url)) g_string_append_printf(u2, "\n%s", *q);
        g_strfreev(parts);
        j->id = g_strdup(h->sel->id);
        j->title = g_strdup(h->sel->title);
    }
    g_free(first_sel);
    j->urls = g_strsplit(u2->str, "\n", -1);
    g_string_free(u2, TRUE);
    j->fmt_pref = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(h->fmt));
    const char *bt = gtk_editable_get_text(GTK_EDITABLE(h->beam));
    j->bmaj = j->bmin = j->bpa = 0;
    if (bt && *bt) {
        char *tmp = g_strdup(bt);
        g_strdelimit(tmp, ",×x\"″", ' ');
        int n = sscanf(tmp, "%lf %lf %lf", &j->bmaj, &j->bmin, &j->bpa);
        if (n == 1) j->bmin = j->bmaj;
        g_free(tmp);
    }
    snprintf(j->unit, sizeof(j->unit), "%s", gtk_editable_get_text(GTK_EDITABLE(h->unit)));
    /* output file in the cache folder */
    char *odir = hips_cache_dir("cutouts");
    char *san = hips_sanitize(j->id ? j->id : "hips");
    double ra, dec;
    pix_to_world(&j->out, (j->out.width - 1) * 0.5, (j->out.height - 1) * 0.5, &ra, &dec);
    GDateTime *now = g_date_time_new_now_local();
    char *ts = g_date_time_format(now, "%Y%m%d-%H%M%S");
    g_date_time_unref(now);
    char *fname = g_strdup_printf("%s_%08.4f%+08.4f_%s.fits", san, ra, dec, ts);
    char *full = g_build_filename(odir, fname, NULL);
    snprintf(j->out_path, sizeof(j->out_path), "%s", full);
    g_free(full); g_free(fname); g_free(ts); g_free(san); g_free(odir);

    h->job = j;
    gtk_button_set_label(GTK_BUTTON(h->go_btn), "Cancel");
    gtk_widget_remove_css_class(h->go_btn, "suggested-action");
    gtk_widget_add_css_class(h->go_btn, "destructive-action");
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(h->progress), 0.0);
    j->thread = g_thread_new("hips-cutout", hips_thread, j);
}

static void on_hips_destroy(GtkWidget *w, gpointer u) {
    (void)w;
    struct HipsWin *h = u;
    if (h->timer) g_source_remove(h->timer);
    if (h->job) { g_atomic_int_set(&h->job->cancel, 1); g_thread_join(h->job->thread); hips_job_free(h->job); }
    if (h->lj) {
        g_atomic_int_set(&h->lj->cancel, 1);
        g_thread_join(h->lj->thread);
        if (h->lj->list) g_ptr_array_unref(h->lj->list);
        g_free(h->lj->raw); g_free(h->lj->custom_url); g_free(h->lj);
    }
    if (h->entries) g_ptr_array_unref(h->entries);
    h->app->hips = NULL;
    g_free(h);
}

void on_hips_clicked(GtkButton *btn, gpointer u) {
    (void)btn;
    AppState *app = u;
    if (app->hips) { gtk_window_present(GTK_WINDOW(app->hips->win)); return; }
    struct HipsWin *h = g_new0(struct HipsWin, 1);
    h->app = app;
    app->hips = h;
    GtkWidget *win = gtk_window_new();
    add_close_keys(win);
    h->win = win;
    gtk_window_set_title(GTK_WINDOW(win), "HiPS survey cutout");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_default_size(GTK_WINDOW(win), 640, 680);
    g_signal_connect(win, "destroy", G_CALLBACK(on_hips_destroy), h);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(box, 12); gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_margin_start(box, 12); gtk_widget_set_margin_end(box, 12);
    gtk_window_set_child(GTK_WINDOW(win), box);

    /* survey list */
    GtkWidget *row1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    h->search = gtk_search_entry_new();
    gtk_widget_set_hexpand(h->search, TRUE);
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(h->search), "Filter: name, ID, band (e.g. lotss, nvss 1.4, wise)");
    g_signal_connect(h->search, "search-changed", G_CALLBACK(on_hips_filter_changed), h);
    h->regime = gtk_drop_down_new_from_strings(kRegimes);
    gtk_widget_set_tooltip_text(h->regime, "Wavelength regime (obs_regime)");
    g_signal_connect(h->regime, "notify::selected", G_CALLBACK(on_hips_regime_changed), h);
    h->refresh_btn = gtk_button_new_with_label("Refresh list");
    gtk_widget_set_tooltip_text(h->refresh_btn, "Download the list of HiPS image surveys (CDS MocServer, its mirror, "
                                "or the individual servers' hipslist files); it is cached for offline use");
    g_signal_connect(h->refresh_btn, "clicked", G_CALLBACK(on_hips_refresh), h);
    gtk_box_append(GTK_BOX(row1), h->search);
    gtk_box_append(GTK_BOX(row1), h->regime);
    gtk_box_append(GTK_BOX(row1), h->refresh_btn);
    gtk_box_append(GTK_BOX(box), row1);

    h->list_status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(h->list_status), 0);
    gtk_label_set_wrap(GTK_LABEL(h->list_status), TRUE);
    gtk_widget_add_css_class(h->list_status, "dim-label");
    gtk_box_append(GTK_BOX(box), h->list_status);

    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(sc, TRUE);
    gtk_widget_set_size_request(sc, -1, 220);
    h->listbox = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(h->listbox), GTK_SELECTION_SINGLE);
    g_signal_connect(h->listbox, "row-selected", G_CALLBACK(on_hips_row_selected), h);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), h->listbox);
    gtk_box_append(GTK_BOX(box), sc);

    /* parameters */
    GtkWidget *g = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(g), 6);
    gtk_grid_set_column_spacing(GTK_GRID(g), 8);
    int r = 0;
#define HROW(label, w) do { GtkWidget *l_ = gtk_label_new(label); gtk_label_set_xalign(GTK_LABEL(l_), 0); \
        gtk_widget_add_css_class(l_, "dim-label"); gtk_grid_attach(GTK_GRID(g), l_, 0, r, 1, 1); \
        gtk_widget_set_hexpand(w, TRUE); gtk_grid_attach(GTK_GRID(g), w, 1, r++, 1, 1); } while (0)
    h->url = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(h->url), "https://…/HiPS-base-URL  or a local HiPS folder");
    gtk_widget_set_tooltip_text(h->url, "Base URL of the HiPS (the folder holding 'properties'), or a local HiPS "
                                "folder. Filled in by the list; can be typed directly, which works without any list.");
    HROW("HiPS", h->url);
    static const char *const areas[] = {"Current view", "Whole image of the frame", NULL};
    h->area = gtk_drop_down_new_from_strings(areas);
    g_signal_connect(h->area, "notify::selected", G_CALLBACK(on_hips_area_changed), h);
    HROW("Area", h->area);
    static const char *const fmts[] = {"Auto (FITS values; colour surveys → RGB)", "FITS only (pixel values)",
                                       "PNG / JPEG greyscale (display only)",
                                       "PNG / JPEG colour → RGB frame", NULL};
    h->fmt = gtk_drop_down_new_from_strings(fmts);
    HROW("Tiles", h->fmt);
    h->beam = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(h->beam), "BMAJ BMIN BPA (″ ″ °) — needed for flux densities");
    gtk_widget_set_tooltip_text(h->beam, "Restoring beam written into the cutout header (BMAJ/BMIN/BPA). "
                                "Pre-filled for common radio surveys; leave empty if unknown.");
    HROW("Beam", h->beam);
    h->unit = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(h->unit), "BUNIT, e.g. Jy/beam or mJy/beam (default: from the tiles, else Jy/beam; ADU for PNG/JPEG)");
    HROW("Unit", h->unit);
    h->list_url = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(h->list_url), "Survey-list URL (empty: CDS MocServer, mirrors, server lists)");
    gtk_widget_set_tooltip_text(h->list_url, "A hipslist file or MocServer query returning HiPS properties records, "
                                "e.g. https://alaskybis.cds.unistra.fr/hipslist or https://hips.astron.nl/hipslist");
    HROW("List from", h->list_url);
#undef HROW
    gtk_box_append(GTK_BOX(box), g);

    h->grid_info = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(h->grid_info), 0);
    gtk_label_set_wrap(GTK_LABEL(h->grid_info), TRUE);
    gtk_widget_add_css_class(h->grid_info, "mono-small");
    gtk_box_append(GTK_BOX(box), h->grid_info);

    h->tile_check = gtk_check_button_new_with_label("Show side by side (Tile) and match WCS");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(h->tile_check), TRUE);
    gtk_box_append(GTK_BOX(box), h->tile_check);

    h->progress = gtk_progress_bar_new();
    gtk_box_append(GTK_BOX(box), h->progress);
    GtkWidget *row2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    h->status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(h->status), 0);
    gtk_label_set_wrap(GTK_LABEL(h->status), TRUE);
    gtk_widget_set_hexpand(h->status, TRUE);
    h->go_btn = gtk_button_new_with_label("Load in new frame");
    gtk_widget_add_css_class(h->go_btn, "suggested-action");
    gtk_widget_set_valign(h->go_btn, GTK_ALIGN_START);
    g_signal_connect(h->go_btn, "clicked", G_CALLBACK(on_hips_go), h);
    gtk_box_append(GTK_BOX(row2), h->status);
    gtk_box_append(GTK_BOX(row2), h->go_btn);
    gtk_box_append(GTK_BOX(box), row2);

    hips_load_cached_list(h);
    /* refresh automatically when there is no list or it is older than a week */
    char *cp = hips_list_cache_path();
    GStatBuf sb;
    bool stale = g_stat(cp, &sb) != 0 || (time(NULL) - sb.st_mtime) > 7 * 86400;
    g_free(cp);
    if (stale) hips_start_list(h);
    hips_update_grid_info(h);
    h->timer = g_timeout_add(200, hips_tick, h);
    gtk_window_present(GTK_WINDOW(win));
}

