/* dlg_beam.c — Setting the restoring beam by hand (images without BMAJ/BMIN, or to replace them). */
#include "brewer.h"

typedef struct {
    AppState *app;
    int slot, gen;
    GtkWidget *win, *maj, *min, *pa, *status, *clear_btn;
} BeamDlg;

void frame_set_manual_beam(Frame *f, double bmaj, double bmin, double bpa) {
    f->man_bmaj = bmaj > 0 ? bmaj : 0;
    f->man_bmin = bmin > 0 ? bmin : 0;
    f->man_bpa = bpa;
    if (!f->data) return;
    beam_select(f, f->shown_slice);
    recalc_fluxes(f);
    if (f == f->app->cur) update_beam_info(f->app);
    gtk_widget_queue_draw(f->area);
}

static Frame *beamdlg_frame(BeamDlg *d) {
    if (d->slot < 0 || d->slot >= MAX_FRAMES) return NULL;
    Frame *f = &d->app->frames[d->slot];
    return f->in_use && f->file_gen == d->gen && frame_loaded(f) ? f : NULL;
}

static bool read_num(GtkWidget *e, double *v) {
    const char *t = gtk_editable_get_text(GTK_EDITABLE(e));
    char *end = NULL;
    *v = g_ascii_strtod(t, &end);
    while (end && *end == ' ') end++;
    if (end && (*end == '"' || !strncmp(end, "″", strlen("″")) || *end == 'd' || !strncmp(end, "°", strlen("°")))) end = (char *)"";
    return end && end != t && *end == 0 && isfinite(*v);
}

static void on_beamdlg_apply(GtkButton *b, gpointer u) {
    (void)b;
    BeamDlg *d = u;
    Frame *f = beamdlg_frame(d);
    if (!f) { gtk_label_set_text(GTK_LABEL(d->status), "The frame has changed: close and reopen this window."); return; }
    double a, m, p = 0;
    if (!read_num(d->maj, &a) || !read_num(d->min, &m) || a <= 0 || m <= 0) {
        gtk_label_set_text(GTK_LABEL(d->status), "Give the major and minor axes (FWHM) in arcsec, both > 0.");
        return;
    }
    if (gtk_editable_get_text(GTK_EDITABLE(d->pa))[0] && !read_num(d->pa, &p)) {
        gtk_label_set_text(GTK_LABEL(d->status), "The position angle must be a number (degrees).");
        return;
    }
    if (m > a) { double t = a; a = m; m = t; }
    frame_set_manual_beam(f, a, m, p);
    gtk_widget_set_sensitive(d->clear_btn, TRUE);
    gtk_label_set_text(GTK_LABEL(d->status), "Applied. Flux densities use this beam; sessions keep it.");
}

static void on_beamdlg_clear(GtkButton *b, gpointer u) {
    (void)b;
    BeamDlg *d = u;
    Frame *f = beamdlg_frame(d);
    if (!f) return;
    frame_set_manual_beam(f, 0, 0, 0);
    gtk_widget_set_sensitive(d->clear_btn, FALSE);
    gtk_label_set_text(GTK_LABEL(d->status), f->img.bmaj_arcsec > 0 ? "Using the file's beam again." : "No beam: the image has none.");
}

static void on_beamdlg_destroy(GtkWidget *w, gpointer u) { (void)w; g_free(u); }

static GtkWidget *beam_entry(GtkWidget *g, int row, const char *key, const char *unit, double v) {
    GtkWidget *k = gtk_label_new(key), *e = gtk_entry_new(), *un = gtk_label_new(unit);
    gtk_label_set_xalign(GTK_LABEL(k), 0);
    gtk_label_set_xalign(GTK_LABEL(un), 0);
    gtk_widget_add_css_class(k, "key");
    gtk_widget_add_css_class(un, "dim-label");
    gtk_editable_set_width_chars(GTK_EDITABLE(e), 10);
    if (v != 0) {
        char buf[32];
        snprintf(buf, sizeof buf, "%.6g", v);
        gtk_editable_set_text(GTK_EDITABLE(e), buf);
    }
    gtk_grid_attach(GTK_GRID(g), k, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(g), e, 1, row, 1, 1);
    gtk_grid_attach(GTK_GRID(g), un, 2, row, 1, 1);
    return e;
}

void on_beam_set_clicked(GtkButton *b, gpointer u) {
    (void)b;
    AppState *app = u;
    Frame *f = app->cur;
    if (!frame_loaded(f)) return;
    BeamDlg *d = g_new0(BeamDlg, 1);
    d->app = app;
    d->slot = f->slot;
    d->gen = f->file_gen;
    GtkWidget *win = gtk_window_new();
    d->win = win;
    add_close_keys(win);
    char title[80];
    snprintf(title, sizeof title, "Beam — frame %d", frame_number(app, f));
    gtk_window_set_title(GTK_WINDOW(win), title);
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_resizable(GTK_WINDOW(win), FALSE);
    g_signal_connect(win, "destroy", G_CALLBACK(on_beamdlg_destroy), d);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(box, 14); gtk_widget_set_margin_bottom(box, 14);
    gtk_widget_set_margin_start(box, 14); gtk_widget_set_margin_end(box, 14);
    gtk_window_set_child(GTK_WINDOW(win), box);

    char note[300];
    if (f->img.hdr_bmaj > 0 || f->img.beam_tab)
        snprintf(note, sizeof note, "The file has a beam (%s). A beam set here replaces it for flux densities "
                 "and the beam drawn on the image.", beam_source_name(f->img.beam_tab ? BEAM_TABLE : f->img.hdr_beam_src));
    else
        snprintf(note, sizeof note, "The file has no beam (no BMAJ/BMIN). Without one, flux densities of a "
                 "%s image cannot be computed.", f->img.bunit[0] ? f->img.bunit : "per-beam");
    GtkWidget *nl = gtk_label_new(note);
    gtk_label_set_wrap(GTK_LABEL(nl), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(nl), 48);
    gtk_label_set_xalign(GTK_LABEL(nl), 0);
    gtk_box_append(GTK_BOX(box), nl);

    GtkWidget *g = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(g), 6);
    gtk_grid_set_column_spacing(GTK_GRID(g), 10);
    const FITSImage *im = &f->img;
    d->maj = beam_entry(g, 0, "Major axis (FWHM)", "arcsec", im->bmaj_arcsec);
    d->min = beam_entry(g, 1, "Minor axis (FWHM)", "arcsec", im->bmin_arcsec);
    d->pa = beam_entry(g, 2, "Position angle", "deg, east of north", im->bmaj_arcsec > 0 ? im->bpa_deg : 0);
    gtk_box_append(GTK_BOX(box), g);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    d->status = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(d->status), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(d->status), 30);
    gtk_label_set_xalign(GTK_LABEL(d->status), 0);
    gtk_widget_set_hexpand(d->status, TRUE);
    d->clear_btn = gtk_button_new_with_label("Use the file's beam");
    gtk_widget_set_sensitive(d->clear_btn, f->man_bmaj > 0);
    g_signal_connect(d->clear_btn, "clicked", G_CALLBACK(on_beamdlg_clear), d);
    GtkWidget *apply = gtk_button_new_with_label("Apply");
    gtk_widget_add_css_class(apply, "suggested-action");
    g_signal_connect(apply, "clicked", G_CALLBACK(on_beamdlg_apply), d);
    gtk_box_append(GTK_BOX(row), d->status);
    gtk_box_append(GTK_BOX(row), d->clear_btn);
    gtk_box_append(GTK_BOX(row), apply);
    gtk_box_append(GTK_BOX(box), row);
    GtkWidget *ents[] = {d->maj, d->min, d->pa};
    for (size_t i = 0; i < G_N_ELEMENTS(ents); i++)
        g_signal_connect_swapped(ents[i], "activate", G_CALLBACK(gtk_widget_activate), apply);
    gtk_window_present(GTK_WINDOW(win));
}
