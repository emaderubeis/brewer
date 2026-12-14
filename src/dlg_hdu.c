/* dlg_hdu.c — Choosing the image HDU of a multi-extension FITS file. */
#include "brewer.h"

#define MAX_LISTED_HDUS 256

typedef struct {
    AppState *app;
    int slot, gen;
    char *path;
    FitsHduInfo *h;
    int n;
    GtkWidget *win, *list;
} HduDlg;

static void hdu_label(const FitsHduInfo *h, char *buf, size_t n) {
    char dims[96] = "";
    for (int a = 0; a < h->naxis && a < 4; a++) {
        size_t l = strlen(dims);
        snprintf(dims + l, sizeof dims - l, "%s%ld", a ? " × " : "", h->naxes[a]);
    }
    if (h->naxis > 4) g_strlcat(dims, " × …", sizeof dims);
    char name[96];
    if (h->extname[0] && h->extver > 0) snprintf(name, sizeof name, "%s, %d", h->extname, h->extver);
    else snprintf(name, sizeof name, "%s", h->extname[0] ? h->extname : h->hdu == 1 ? "primary" : "—");
    snprintf(buf, n, "HDU %-3d  %-20s  %-24s  BITPIX %d%s", h->hdu, name, dims, h->bitpix, h->compressed ? "  (compressed)" : "");
}

static Frame *hdudlg_frame(HduDlg *d) {
    Frame *f = &d->app->frames[d->slot];
    return f->in_use && f->file_gen == d->gen ? f : NULL;
}

static void hdudlg_open(HduDlg *d, int idx) {
    Frame *f = hdudlg_frame(d);
    if (!f) f = frame_new(d->app);          /* the frame was closed or reused meanwhile */
    if (f) {
        set_current_frame(d->app, f);
        open_fits_into_hdu(f, d->path, d->h[idx].hdu);
    }
    gtk_window_destroy(GTK_WINDOW(d->win));
}

static void on_hdu_row_activated(GtkListBox *lb, GtkListBoxRow *row, gpointer u) {
    (void)lb;
    hdudlg_open(u, gtk_list_box_row_get_index(row));
}

static void on_hdu_open(GtkButton *b, gpointer u) {
    (void)b;
    HduDlg *d = u;
    GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(d->list));
    hdudlg_open(d, row ? gtk_list_box_row_get_index(row) : 0);
}

static void on_hdu_open_all(GtkButton *b, gpointer u) {
    (void)b;
    HduDlg *d = u;
    Frame *f = hdudlg_frame(d);
    for (int i = 0; i < d->n; i++) {
        Frame *g = (i == 0 && f) ? f : frame_new(d->app);
        if (!g) break;                      /* no more frames: frame_new has said so */
        set_current_frame(d->app, g);
        open_fits_into_hdu(g, d->path, d->h[i].hdu);
    }
    gtk_window_destroy(GTK_WINDOW(d->win));
}

static void on_hdudlg_destroy(GtkWidget *w, gpointer u) {
    (void)w;
    HduDlg *d = u;
    g_free(d->path);
    g_free(d->h);
    g_free(d);
}

void open_fits_into(Frame *f, const char *path) {
    FitsHduInfo *h = g_new(FitsHduInfo, MAX_LISTED_HDUS);
    int n = fits_image_hdus(path, h, MAX_LISTED_HDUS);
    if (n <= 1 || strchr(path, '[')) {       /* one image, or "file.fits[ext]" names it */
        g_free(h);
        open_fits_into_hdu(f, path, 0);
        return;
    }
    AppState *app = f->app;
    HduDlg *d = g_new0(HduDlg, 1);
    d->app = app;
    d->slot = f->slot;
    d->gen = f->file_gen;
    d->path = g_strdup(path);
    d->h = h;
    d->n = n;
    GtkWidget *win = gtk_window_new();
    d->win = win;
    add_close_keys(win);
    char *bn = g_path_get_basename(path), title[300];
    snprintf(title, sizeof title, "Open which image? — %s", bn);
    g_free(bn);
    gtk_window_set_title(GTK_WINDOW(win), title);
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(win), 620, -1);
    g_signal_connect(win, "destroy", G_CALLBACK(on_hdudlg_destroy), d);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(box, 14); gtk_widget_set_margin_bottom(box, 14);
    gtk_widget_set_margin_start(box, 14); gtk_widget_set_margin_end(box, 14);
    gtk_window_set_child(GTK_WINDOW(win), box);
    char note[120];
    snprintf(note, sizeof note, "This file has %d images. Double-click one, or open them all in new frames.", n);
    GtkWidget *nl = gtk_label_new(note);
    gtk_label_set_xalign(GTK_LABEL(nl), 0);
    gtk_box_append(GTK_BOX(box), nl);

    d->list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(d->list), GTK_SELECTION_BROWSE);
    for (int i = 0; i < n; i++) {
        char buf[256];
        hdu_label(&h[i], buf, sizeof buf);
        GtkWidget *l = gtk_label_new(buf);
        gtk_label_set_xalign(GTK_LABEL(l), 0);
        gtk_widget_add_css_class(l, "mono");
        gtk_widget_set_margin_top(l, 3); gtk_widget_set_margin_bottom(l, 3);
        gtk_widget_set_margin_start(l, 6);
        gtk_list_box_append(GTK_LIST_BOX(d->list), l);
    }
    gtk_list_box_select_row(GTK_LIST_BOX(d->list), gtk_list_box_get_row_at_index(GTK_LIST_BOX(d->list), 0));
    g_signal_connect(d->list, "row-activated", G_CALLBACK(on_hdu_row_activated), d);
    GtkWidget *sc = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sc), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sc), 360);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), d->list);
    gtk_widget_add_css_class(sc, "frame");
    gtk_box_append(GTK_BOX(box), sc);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(row, GTK_ALIGN_END);
    GtkWidget *all = gtk_button_new_with_label("Open all in new frames");
    g_signal_connect(all, "clicked", G_CALLBACK(on_hdu_open_all), d);
    GtkWidget *open = gtk_button_new_with_label("Open");
    gtk_widget_add_css_class(open, "suggested-action");
    g_signal_connect(open, "clicked", G_CALLBACK(on_hdu_open), d);
    gtk_box_append(GTK_BOX(row), all);
    gtk_box_append(GTK_BOX(row), open);
    gtk_box_append(GTK_BOX(box), row);
    gtk_window_present(GTK_WINDOW(win));
    gtk_widget_grab_focus(d->list);
}
