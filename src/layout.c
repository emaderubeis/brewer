/* layout.c — Main window layout and toolbar. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * GTK4 layout
 * ------------------------------------------------------------------------- */
static const char *APP_CSS =
    ".app-window { font-family: sans-serif; font-size: 1.04em; }\n"
    ".toolbar-row { padding: 6px 10px 5px; }\n"
    ".toolbar-tools { padding-top: 2px; }\n"
    ".framebar { padding: 0px 10px 6px; }\n"
    ".statusbar { padding: 4px 10px 6px; }\n"
    ".statusbar label { font-family: monospace; font-size: 1em; }\n"
    ".statusbar label.hint { font-family: sans-serif; opacity: 0.72; }\n"
    ".cubebar { padding: 3px 10px; }\n"
    ".mono { font-family: monospace; font-size: 0.96em; }\n"
    ".mono-small { font-family: monospace; font-size: 0.9em; }\n"
    ".section-title { font-size: 1.05em; font-weight: bold; margin-top: 12px; margin-bottom: 2px; }\n"
    ".key { opacity: 0.72; }\n"
    ".hint { opacity: 0.72; font-size: 0.92em; }\n"
    ".reg-bkg { color: #e05252; }\n"
    "row:selected .reg-bkg { color: inherit; }\n"
    ".reg-header { font-weight: bold; opacity: 0.76; }\n"
    ".frames-grid { background: #0d0d10; }\n";

static GtkWidget *section_title(const char *text) {
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0.0);
    gtk_widget_add_css_class(l, "section-title");
    return l;
}

static GtkWidget *kv_row(GtkWidget *grid, int row, const char *key) {
    GtkWidget *k = gtk_label_new(key);
    gtk_label_set_xalign(GTK_LABEL(k), 0.0);
    gtk_widget_add_css_class(k, "key");
    GtkWidget *v = gtk_label_new("—");
    gtk_label_set_xalign(GTK_LABEL(v), 0.0);
    gtk_label_set_selectable(GTK_LABEL(v), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(v), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_hexpand(v, TRUE);
    gtk_grid_attach(GTK_GRID(grid), k, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), v, 1, row, 1, 1);
    return v;
}

GtkWidget *grid_new(void) {
    GtkWidget *g = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(g), 5);
    gtk_grid_set_column_spacing(GTK_GRID(g), 12);
    return g;
}

GtkWidget *labeled(GtkWidget *grid, int row, const char *key, GtkWidget *w) {
    GtkWidget *k = gtk_label_new(key);
    gtk_label_set_xalign(GTK_LABEL(k), 0.0);
    gtk_widget_add_css_class(k, "key");
    gtk_widget_set_hexpand(w, TRUE);
    gtk_grid_attach(GTK_GRID(grid), k, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), w, 1, row, 1, 1);
    return w;
}

static GtkWidget *status_label(int width_chars, bool expand) {
    GtkWidget *l = gtk_label_new("—");
    gtk_label_set_xalign(GTK_LABEL(l), 0.0);
    gtk_label_set_width_chars(GTK_LABEL(l), width_chars);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    if (expand) gtk_widget_set_hexpand(l, TRUE);
    return l;
}

GtkWidget *button(const char *label, const char *tooltip, GCallback cb, AppState *app) {
    GtkWidget *b = gtk_button_new_with_label(label);
    if (tooltip) gtk_widget_set_tooltip_text(b, tooltip);
    g_signal_connect(b, "clicked", cb, app);
    return b;
}

static void entry_with_focus_leave(GtkWidget *e, GCallback activate, GCallback leave, AppState *app) {
    g_signal_connect(e, "activate", activate, app);
    GtkEventController *fc = gtk_event_controller_focus_new();
    g_signal_connect(fc, "leave", leave, app);
    gtk_widget_add_controller(e, fc);
}

static void on_contours_win_clicked(GtkButton *b, gpointer u);
static void on_vectors_win_clicked(GtkButton *b, gpointer u);

static GtkWidget *build_toolbar(AppState *app) {
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_add_css_class(bar, "toolbar-row");

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *file_grp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(file_grp, "linked");
    GtkWidget *b_open = button("Open…", "Open a FITS image or cube in the current frame",
                               G_CALLBACK(on_open_fits_clicked), app);
    gtk_widget_add_css_class(b_open, "suggested-action");
    gtk_box_append(GTK_BOX(file_grp), b_open);
    gtk_box_append(GTK_BOX(file_grp), button("Header", "Show the FITS header", G_CALLBACK(on_show_header_clicked), app));
    gtk_box_append(GTK_BOX(file_grp), button("Export…", "Export a publication figure (PDF / PNG) of the current frame",
                                             G_CALLBACK(on_export_fig_clicked), app));
    gtk_box_append(GTK_BOX(file_grp), button("HiPS…", "Load a HiPS survey (NVSS, LoTSS, DSS, WISE, …) for the sky area "
                                             "of the current frame, on the same WCS grid, in a new tiled frame",
                                             G_CALLBACK(on_hips_clicked), app));
    gtk_box_append(GTK_BOX(file_grp), button("RGB…", "Combine frames into an RGB colour image (e.g. X-ray, optical, "
                                             "radio), or open an RGB cube", G_CALLBACK(on_rgb_clicked), app));
    gtk_box_append(GTK_BOX(file_grp), button("Catalogs…", "Show sources from a catalog file (CSV, VOTable, FITS) or "
                                             "from VizieR (NVSS, FIRST, LoTSS, RACS, …); click a marker to inspect it",
                                             G_CALLBACK(on_catalogs_clicked), app));
    /* Session ▾ : open / save */
    GtkWidget *sess = gtk_menu_button_new();
    gtk_menu_button_set_label(GTK_MENU_BUTTON(sess), "Session");
    gtk_widget_set_tooltip_text(sess, "Save the frames, regions, contours, catalogs and display settings to one "
                                "file, and reopen exactly the same view later");
    GtkWidget *pop = gtk_popover_new();
    GtkWidget *pbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *so = gtk_button_new_with_label("Open session…");
    GtkWidget *ss = gtk_button_new_with_label("Save session…");
    gtk_widget_add_css_class(so, "flat");
    gtk_widget_add_css_class(ss, "flat");
    g_signal_connect(so, "clicked", G_CALLBACK(on_session_open_clicked), app);
    g_signal_connect(ss, "clicked", G_CALLBACK(on_session_save_clicked), app);
    g_signal_connect_swapped(so, "clicked", G_CALLBACK(gtk_popover_popdown), pop);
    g_signal_connect_swapped(ss, "clicked", G_CALLBACK(gtk_popover_popdown), pop);
    gtk_box_append(GTK_BOX(pbox), so);
    gtk_box_append(GTK_BOX(pbox), ss);
    gtk_popover_set_child(GTK_POPOVER(pop), pbox);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(sess), pop);
    gtk_box_append(GTK_BOX(file_grp), sess);
    gtk_box_append(GTK_BOX(actions), file_grp);
    GtkWidget *ov_grp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);    /* overlays on the current frame */
    gtk_widget_add_css_class(ov_grp, "linked");
    gtk_box_append(GTK_BOX(ov_grp), button("Contours…", "Contours of this frame or of another one  (c: on/off)",
                                           G_CALLBACK(on_contours_win_clicked), app));
    gtk_box_append(GTK_BOX(ov_grp), button("Vectors…", "Lines at the angles of a map, e.g. polarization angle  "
                                           "(v: on/off)", G_CALLBACK(on_vectors_win_clicked), app));
    gtk_box_append(GTK_BOX(actions), ov_grp);

    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(actions), spacer);

    GtkWidget *zoom_grp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(zoom_grp, "linked");
    gtk_box_append(GTK_BOX(zoom_grp), button("−", "Zoom out  (-)", G_CALLBACK(on_zoom_out), app));
    gtk_box_append(GTK_BOX(zoom_grp), button("Fit", "Fit image to window  (f)", G_CALLBACK(on_zoom_fit), app));
    gtk_box_append(GTK_BOX(zoom_grp), button("1:1", "One image pixel per screen pixel  (1)", G_CALLBACK(on_zoom_1to1), app));
    gtk_box_append(GTK_BOX(zoom_grp), button("+", "Zoom in  (+)", G_CALLBACK(on_zoom_in), app));
    gtk_box_append(GTK_BOX(actions), zoom_grp);

    app->zoom_label = gtk_label_new("—");
    gtk_label_set_width_chars(GTK_LABEL(app->zoom_label), 8);
    gtk_label_set_xalign(GTK_LABEL(app->zoom_label), 0.0);
    gtk_widget_add_css_class(app->zoom_label, "mono");
    gtk_widget_set_tooltip_text(app->zoom_label, "Screen pixels per image pixel (current frame)");
    gtk_box_append(GTK_BOX(actions), app->zoom_label);
    gtk_box_append(GTK_BOX(bar), actions);
    gtk_box_append(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

    GtkWidget *tools = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_add_css_class(tools, "toolbar-tools");
    GtkWidget *tool_label = gtk_label_new("Tools");
    gtk_widget_add_css_class(tool_label, "key");
    gtk_box_append(GTK_BOX(tools), tool_label);
    GtkWidget *mode_grp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(mode_grp, "linked");
    static const char *labels[N_MODES] = {"Pan", "○ Circle", "⬭ Ellipse", "▭ Box", "⬠ Polygon", "◎ Annulus", "╱ Line"};
    for (int i = 0; i < N_MODES; i++) {
        app->mode_btns[i] = gtk_toggle_button_new_with_label(labels[i]);
        gtk_widget_set_tooltip_text(app->mode_btns[i], mode_hint((DrawMode)i));
        if (i > 0) gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(app->mode_btns[i]), GTK_TOGGLE_BUTTON(app->mode_btns[0]));
        g_signal_connect(app->mode_btns[i], "toggled", G_CALLBACK(on_mode_toggled), app);
        gtk_box_append(GTK_BOX(mode_grp), app->mode_btns[i]);
    }
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->mode_btns[0]), TRUE);
    gtk_box_append(GTK_BOX(tools), mode_grp);
    gtk_box_append(GTK_BOX(bar), tools);
    return bar;
}

static GtkWidget *build_frame_bar(AppState *app) {
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(bar, "framebar");

    GtkWidget *lbl = gtk_label_new("Frames");
    gtk_widget_add_css_class(lbl, "key");
    gtk_box_append(GTK_BOX(bar), lbl);

    app->frame_btn_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(app->frame_btn_box, "linked");
    gtk_box_append(GTK_BOX(bar), app->frame_btn_box);

    GtkWidget *mg = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(mg, "linked");
    gtk_box_append(GTK_BOX(mg), button("+", "Open a FITS file in a new frame", G_CALLBACK(on_new_frame_clicked), app));
    gtk_box_append(GTK_BOX(mg), button("×", "Close the current frame", G_CALLBACK(on_close_frame_clicked), app));
    gtk_box_append(GTK_BOX(bar), mg);

    gtk_box_append(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL));

    GtkWidget *vg = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(vg, "linked");
    app->tile_btn = gtk_toggle_button_new_with_label("Tile");
    gtk_widget_set_tooltip_text(app->tile_btn, "Show all frames side by side");
    g_signal_connect(app->tile_btn, "toggled", G_CALLBACK(on_tile_toggled), app);
    app->blink_btn = gtk_toggle_button_new_with_label("Blink");
    gtk_widget_set_tooltip_text(app->blink_btn, "Cycle through frames every 0.5 s");
    g_signal_connect(app->blink_btn, "toggled", G_CALLBACK(on_blink_toggled), app);
    gtk_box_append(GTK_BOX(vg), app->tile_btn);
    gtk_box_append(GTK_BOX(vg), app->blink_btn);
    gtk_box_append(GTK_BOX(bar), vg);

    app->lock_check = gtk_check_button_new_with_label("Match WCS");
    gtk_widget_set_tooltip_text(app->lock_check,
        "Keep all frames centred on the same sky position at the same angular scale "
        "(ICRS/galactic handled; image rotation is not)");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->lock_check), TRUE);
    app->lock_wcs = true;
    g_signal_connect(app->lock_check, "toggled", G_CALLBACK(on_lock_toggled), app);
    gtk_box_append(GTK_BOX(bar), app->lock_check);

    app->match_scale_check = gtk_check_button_new_with_label("Match scale");
    gtk_widget_set_tooltip_text(app->match_scale_check,
        "Same stretch and display limits (min/max values) in all frames, taken from the current frame. "
        "Off: every frame keeps its own.");
    g_signal_connect(app->match_scale_check, "toggled", G_CALLBACK(on_match_scale_toggled), app);
    gtk_box_append(GTK_BOX(bar), app->match_scale_check);

    app->match_cmap_check = gtk_check_button_new_with_label("Match colormap");
    gtk_widget_set_tooltip_text(app->match_cmap_check,
        "Same colormap (and Invert) in all frames. Off: every frame keeps its own.");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->match_cmap_check), TRUE);
    app->match_cmap = true;
    g_signal_connect(app->match_cmap_check, "toggled", G_CALLBACK(on_match_cmap_toggled), app);
    gtk_box_append(GTK_BOX(bar), app->match_cmap_check);
    return bar;
}

static GtkWidget *build_cube_bar(AppState *app) {
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(bar, "cubebar");

    GtkWidget *lbl = gtk_label_new("Channel");
    gtk_widget_add_css_class(lbl, "key");
    gtk_box_append(GTK_BOX(bar), lbl);

    GtkWidget *nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(nav, "linked");
    gtk_box_append(GTK_BOX(nav), button("‹", "Previous channel  (← / ,)", G_CALLBACK(on_prev_clicked), app));
    app->play_btn = gtk_toggle_button_new_with_label("▶");
    gtk_widget_set_tooltip_text(app->play_btn, "Play through channels  (space)");
    g_signal_connect(app->play_btn, "toggled", G_CALLBACK(on_play_toggled), app);
    gtk_box_append(GTK_BOX(nav), app->play_btn);
    gtk_box_append(GTK_BOX(nav), button("›", "Next channel  (→ / .)", G_CALLBACK(on_next_clicked), app));
    gtk_box_append(GTK_BOX(bar), nav);

    app->slice_adj = gtk_adjustment_new(1, 1, 1, 1, 10, 0);
    g_signal_connect(app->slice_adj, "value-changed", G_CALLBACK(on_slice_adj_changed), app);

    GtkWidget *scale = gtk_scale_new(GTK_ORIENTATION_HORIZONTAL, app->slice_adj);
    gtk_scale_set_draw_value(GTK_SCALE(scale), FALSE);
    gtk_range_set_round_digits(GTK_RANGE(scale), 0);
    gtk_widget_set_hexpand(scale, TRUE);
    gtk_box_append(GTK_BOX(bar), scale);

    GtkWidget *spin = gtk_spin_button_new(app->slice_adj, 1.0, 0);
    gtk_editable_set_width_chars(GTK_EDITABLE(spin), 5);
    gtk_box_append(GTK_BOX(bar), spin);

    app->slice_total_label = gtk_label_new("/ 1");
    gtk_label_set_width_chars(GTK_LABEL(app->slice_total_label), 7);
    gtk_label_set_xalign(GTK_LABEL(app->slice_total_label), 0.0);
    gtk_widget_add_css_class(app->slice_total_label, "mono");
    gtk_box_append(GTK_BOX(bar), app->slice_total_label);

    app->stokes_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *sl = gtk_label_new("Stokes");
    gtk_widget_add_css_class(sl, "key");
    gtk_box_append(GTK_BOX(app->stokes_box), sl);
    app->stokes_dd = gtk_drop_down_new_from_strings((const char *const[]){"I", NULL});
    gtk_widget_set_tooltip_text(app->stokes_dd, "Stokes parameter shown (the cube also has a spectral axis)");
    g_signal_connect(app->stokes_dd, "notify::selected", G_CALLBACK(on_stokes_changed), app);
    gtk_box_append(GTK_BOX(app->stokes_box), app->stokes_dd);
    gtk_widget_set_visible(app->stokes_box, FALSE);
    gtk_box_append(GTK_BOX(bar), app->stokes_box);

    app->spec_label = gtk_label_new("");
    gtk_label_set_width_chars(GTK_LABEL(app->spec_label), 36);
    gtk_label_set_xalign(GTK_LABEL(app->spec_label), 0.0);
    gtk_label_set_selectable(GTK_LABEL(app->spec_label), TRUE);
    gtk_widget_add_css_class(app->spec_label, "mono");
    gtk_box_append(GTK_BOX(bar), app->spec_label);

    gtk_widget_set_visible(bar, FALSE);
    return bar;
}

static GtkWidget *build_status_bar(AppState *app) {
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
    gtk_widget_add_css_class(bar, "statusbar");
    app->st_pixel = status_label(25, false);
    app->st_value = status_label(30, false);
    app->st_sky = status_label(34, false);
    app->st_hint = gtk_label_new(mode_hint(MODE_NAVIGATE));
    gtk_label_set_xalign(GTK_LABEL(app->st_hint), 1.0);
    gtk_label_set_ellipsize(GTK_LABEL(app->st_hint), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(app->st_hint, TRUE);
    gtk_widget_add_css_class(app->st_hint, "hint");
    gtk_box_append(GTK_BOX(bar), app->st_pixel);
    gtk_box_append(GTK_BOX(bar), app->st_value);
    gtk_box_append(GTK_BOX(bar), app->st_sky);
    gtk_box_append(GTK_BOX(bar), app->st_hint);
    return bar;
}

static GtkWidget *page_box(void) {
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(b, 14);
    gtk_widget_set_margin_end(b, 14);
    gtk_widget_set_margin_top(b, 8);
    gtk_widget_set_margin_bottom(b, 12);
    return b;
}

/* Content box of the Contours and Vectors windows (kept alive until the window takes it) */
static GtkWidget *overlay_box(void) {
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(b, 12); gtk_widget_set_margin_bottom(b, 12);
    gtk_widget_set_margin_start(b, 14); gtk_widget_set_margin_end(b, 14);
    gtk_widget_set_size_request(b, 400, -1);
    g_object_ref_sink(b);
    return b;
}

/* Contours… and Vectors…: one window each, hidden when closed, showing the current frame */
static GtkWidget *overlay_window(AppState *app, GtkWidget **win, GtkWidget *box, const char *title) {
    if (!*win) {
        *win = gtk_window_new();
        add_close_keys(*win);
        gtk_window_set_hide_on_close(GTK_WINDOW(*win), TRUE);
        gtk_window_set_resizable(GTK_WINDOW(*win), FALSE);
        gtk_window_set_transient_for(GTK_WINDOW(*win), GTK_WINDOW(app->window));
        gtk_window_set_child(GTK_WINDOW(*win), box);
        g_object_unref(box);
    }
    overlay_titles_sync(app);
    (void)title;
    return *win;
}

void overlay_titles_sync(AppState *app) {
    char *bn = frame_loaded(app->cur) ? image_display_name(&app->cur->img) : NULL, t[300];
    int n = app->cur ? frame_number(app, app->cur) : 0;
    if (app->cont_win) {
        snprintf(t, sizeof t, bn ? "Contours — frame %d · %s" : "Contours", n, bn);
        gtk_window_set_title(GTK_WINDOW(app->cont_win), t);
    }
    if (app->vec_win) {
        snprintf(t, sizeof t, bn ? "Vectors — frame %d · %s" : "Vectors", n, bn);
        gtk_window_set_title(GTK_WINDOW(app->vec_win), t);
    }
    g_free(bn);
}

static void on_contours_win_clicked(GtkButton *b, gpointer u) {
    (void)b;
    AppState *app = u;
    gtk_window_present(GTK_WINDOW(overlay_window(app, &app->cont_win, app->cont_box, "Contours")));
}

static void on_vectors_win_clicked(GtkButton *b, gpointer u) {
    (void)b;
    AppState *app = u;
    gtk_window_present(GTK_WINDOW(overlay_window(app, &app->vec_win, app->vec_box, "Vectors")));
}

static GtkWidget *build_display_page(AppState *app) {
    GtkWidget *side = page_box();

    /* ---- Display ---- */
    gtk_box_append(GTK_BOX(side), section_title("Display"));
    GtkWidget *dg = grid_new();
    const char *cmaps[64];
    int ncm = N_COLORMAPS < 63 ? N_COLORMAPS : 63;
    for (int i = 0; i < ncm; i++) cmaps[i] = kColormaps[i].name;
    cmaps[ncm] = NULL;
    static const char *stretches[] = {"Linear", "Sqrt", "Asinh", "Log", "Squared", NULL};
    static const char *intervals[] = {"99.9 %", "99.5 %", "99 %", "95 %", "Min / Max", "Custom", NULL};

    app->cmap_dd = gtk_drop_down_new_from_strings(cmaps);
    app->stretch_dd = gtk_drop_down_new_from_strings(stretches);
    app->interval_dd = gtk_drop_down_new_from_strings(intervals);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(app->interval_dd), IV_DEFAULT);
    gtk_widget_set_tooltip_text(app->interval_dd,
        "Per frame. Percentile limits are recomputed for every channel; Custom keeps a fixed range.");
    app->invert_check = gtk_check_button_new_with_label("Invert");

    GtkWidget *cmap_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_hexpand(app->cmap_dd, TRUE);
    gtk_box_append(GTK_BOX(cmap_row), app->cmap_dd);
    gtk_box_append(GTK_BOX(cmap_row), app->invert_check);
    labeled(dg, 0, "Colormap", cmap_row);
    labeled(dg, 1, "Stretch", app->stretch_dd);
    labeled(dg, 2, "Limits", app->interval_dd);

    GtkWidget *range_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    app->min_entry = gtk_entry_new();
    app->max_entry = gtk_entry_new();
    GtkWidget *ents[2] = {app->min_entry, app->max_entry};
    for (int i = 0; i < 2; i++) {
        gtk_editable_set_width_chars(GTK_EDITABLE(ents[i]), 10);
        gtk_widget_set_hexpand(ents[i], TRUE);
        gtk_widget_add_css_class(ents[i], "mono");
        gtk_widget_set_tooltip_text(ents[i], "Type a value and press Enter");
        entry_with_focus_leave(ents[i], G_CALLBACK(on_range_entry_activate), G_CALLBACK(on_range_entry_leave), app);
    }
    gtk_box_append(GTK_BOX(range_row), app->min_entry);
    GtkWidget *dash = gtk_label_new("…");
    gtk_widget_add_css_class(dash, "key");
    gtk_box_append(GTK_BOX(range_row), dash);
    gtk_box_append(GTK_BOX(range_row), app->max_entry);
    labeled(dg, 3, "Range", range_row);

    app->beam_check = gtk_check_button_new_with_label("Show restoring beam");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->beam_check), TRUE);
    app->grid_check = gtk_check_button_new_with_label("Coordinate grid");
    gtk_widget_set_tooltip_text(app->grid_check, "RA/Dec (or Galactic, or pixel) grid with labels  (g)");
    g_signal_connect(app->grid_check, "toggled", G_CALLBACK(on_grid_toggled), app);
    GtkWidget *bg_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append(GTK_BOX(bg_row), app->beam_check);
    gtk_box_append(GTK_BOX(bg_row), app->grid_check);
    gtk_grid_attach(GTK_GRID(dg), bg_row, 1, 4, 1, 1);
    gtk_box_append(GTK_BOX(side), dg);

    /* RGB frames: channel whose limits/stretch the controls above edit */
    app->rgb_row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *rr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *rk = gtk_label_new("Channel");
    gtk_widget_add_css_class(rk, "key");
    gtk_box_append(GTK_BOX(rr), rk);
    GtkWidget *rgrp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(rgrp, "linked");
    for (int c = 0; c < 3; c++) {
        app->rgb_btn[c] = gtk_toggle_button_new_with_label(kRgbNames[c]);
        g_object_set_data(G_OBJECT(app->rgb_btn[c]), "chan", GINT_TO_POINTER(c));
        if (c) gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(app->rgb_btn[c]), GTK_TOGGLE_BUTTON(app->rgb_btn[0]));
        g_signal_connect(app->rgb_btn[c], "toggled", G_CALLBACK(on_rgb_chan_toggled), app);
        gtk_box_append(GTK_BOX(rgrp), app->rgb_btn[c]);
    }
    gtk_widget_set_tooltip_text(rgrp, "RGB frame: the channel whose limits, stretch, statistics, contours and "
                                "region measurements are shown (keys ↑/↓ also switch)");
    gtk_box_append(GTK_BOX(rr), rgrp);
    app->rgb_show_check = gtk_check_button_new_with_label("Show");
    gtk_widget_set_tooltip_text(app->rgb_show_check, "Include this channel in the colour image");
    g_signal_connect(app->rgb_show_check, "toggled", G_CALLBACK(on_rgb_show_toggled), app);
    gtk_box_append(GTK_BOX(rr), app->rgb_show_check);
    gtk_box_append(GTK_BOX(app->rgb_row), rr);
    app->rgb_name_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(app->rgb_name_label), 0);
    gtk_label_set_ellipsize(GTK_LABEL(app->rgb_name_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_add_css_class(app->rgb_name_label, "hint");
    gtk_box_append(GTK_BOX(app->rgb_row), app->rgb_name_label);
    gtk_widget_set_visible(app->rgb_row, FALSE);
    gtk_box_append(GTK_BOX(side), app->rgb_row);

    GtkWidget *hint = gtk_label_new("Right-drag on the image: ↔ shifts level, ↕ changes contrast");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0);
    gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
    gtk_widget_add_css_class(hint, "hint");
    gtk_box_append(GTK_BOX(side), hint);

    g_signal_connect(app->cmap_dd, "notify::selected", G_CALLBACK(on_lut_param_changed), app);
    g_signal_connect(app->stretch_dd, "notify::selected", G_CALLBACK(on_lut_param_changed), app);
    g_signal_connect(app->interval_dd, "notify::selected", G_CALLBACK(on_interval_changed), app);
    g_signal_connect(app->invert_check, "toggled", G_CALLBACK(on_invert_toggled), app);
    g_signal_connect_swapped(app->beam_check, "toggled", G_CALLBACK(redraw_frames), app);

    /* ---- Contours (a window of its own: Contours… in the top bar) ---- */
    GtkWidget *page = side;
    side = overlay_box();
    app->cont_box = side;
    GtkWidget *cg = grid_new();
    app->cont_check = gtk_check_button_new_with_label("Show contours  (c)");
    g_signal_connect(app->cont_check, "toggled", G_CALLBACK(on_cont_toggled), app);
    gtk_grid_attach(GTK_GRID(cg), app->cont_check, 0, 0, 2, 1);

    app->cont_src_model = gtk_string_list_new(NULL);
    app->cont_src_dd = gtk_drop_down_new(G_LIST_MODEL(app->cont_src_model), NULL);
    gtk_widget_set_tooltip_text(app->cont_src_dd,
        "Draw contours of another frame on this one (matched by sky position)");
    g_signal_connect(app->cont_src_dd, "notify::selected", G_CALLBACK(on_cont_src_changed), app);
    labeled(cg, 1, "From", app->cont_src_dd);

    app->cont_levels_entry = gtk_entry_new();
    gtk_widget_add_css_class(app->cont_levels_entry, "mono");
    gtk_widget_set_tooltip_text(app->cont_levels_entry,
        "Levels in units of σ, separated by commas or spaces. Negative levels are dashed. Enter to apply.");
    entry_with_focus_leave(app->cont_levels_entry, G_CALLBACK(on_cont_levels_activate),
                           G_CALLBACK(on_cont_levels_leave), app);
    labeled(cg, 2, "Levels × σ", app->cont_levels_entry);

    app->cont_sigma_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(app->cont_sigma_entry), "auto");
    gtk_widget_add_css_class(app->cont_sigma_entry, "mono");
    gtk_widget_set_tooltip_text(app->cont_sigma_entry,
        "σ in image units (BUNIT). Leave empty for the automatic clipped rms. Enter to apply.");
    entry_with_focus_leave(app->cont_sigma_entry, G_CALLBACK(on_cont_sigma_activate),
                           G_CALLBACK(on_cont_sigma_leave), app);
    labeled(cg, 3, "σ", app->cont_sigma_entry);

    app->cont_color_btn = color_button_new();
    gtk_widget_set_tooltip_text(app->cont_color_btn, "Contour colour");
    color_button_set(app->cont_color_btn, 1, 1, 1);
    g_signal_connect(app->cont_color_btn, "notify::rgba", G_CALLBACK(on_cont_style_changed), app);
    app->cont_width_spin = width_spin_new(CONT_DEFAULT_WIDTH);
    g_signal_connect(app->cont_width_spin, "value-changed", G_CALLBACK(on_cont_width_changed), app);
    app->cont_dash_dd = gtk_drop_down_new_from_strings(kDashNames);
    gtk_widget_set_tooltip_text(app->cont_dash_dd, "Line style of the contours");
    g_signal_connect(app->cont_dash_dd, "notify::selected", G_CALLBACK(on_cont_style_changed), app);
    labeled(cg, 4, "Line", style_row(app->cont_color_btn, app->cont_width_spin, app->cont_dash_dd));
    app->cont_negdash_check = gtk_check_button_new_with_label("Negative levels dashed");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->cont_negdash_check), TRUE);
    gtk_widget_set_tooltip_text(app->cont_negdash_check,
        "Draw negative levels with a different line style (dashed; dotted if the contours are dashed)");
    g_signal_connect(app->cont_negdash_check, "toggled", G_CALLBACK(on_cont_negdash_toggled), app);
    gtk_grid_attach(GTK_GRID(cg), app->cont_negdash_check, 1, 5, 1, 1);
    GtkWidget *cio = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(cio, "linked");
    gtk_box_append(GTK_BOX(cio), button("Load levels…", "Load contour levels and line style from a DS9 contour "
                                        "file (.ctr) or a list of levels (.lev)", G_CALLBACK(on_cont_load_clicked), app));
    gtk_box_append(GTK_BOX(cio), button("Save…", "Save the contours as a DS9 contour file (.ctr: levels, style and "
                                        "contour lines, readable by ds9) or only the levels (.lev)",
                                        G_CALLBACK(on_cont_save_clicked), app));
    labeled(cg, 6, "File", cio);
    gtk_widget_set_hexpand(cio, FALSE);
    gtk_widget_set_halign(cio, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(side), cg);
    app->cont_file_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(app->cont_file_label), 0.0);
    gtk_label_set_wrap(GTK_LABEL(app->cont_file_label), TRUE);
    gtk_widget_add_css_class(app->cont_file_label, "hint");

    app->cont_sigma_label = gtk_label_new("σ (auto): —");
    gtk_label_set_xalign(GTK_LABEL(app->cont_sigma_label), 0.0);
    gtk_label_set_wrap(GTK_LABEL(app->cont_sigma_label), TRUE);
    gtk_widget_add_css_class(app->cont_sigma_label, "hint");
    gtk_box_append(GTK_BOX(side), app->cont_sigma_label);
    gtk_box_append(GTK_BOX(side), app->cont_file_label);

    /* ---- Vectors (a window of its own: Vectors… in the top bar) ---- */
    side = overlay_box();
    app->vec_box = side;
    GtkWidget *vg = grid_new();
    app->vec_check = gtk_check_button_new_with_label("Show vectors  (v)");
    gtk_widget_set_tooltip_text(app->vec_check, "Lines at the angles of a map (e.g. polarization angle) over this image");
    g_signal_connect(app->vec_check, "toggled", G_CALLBACK(on_vec_toggled), app);
    gtk_grid_attach(GTK_GRID(vg), app->vec_check, 0, 0, 2, 1);
    {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *lk = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(lk, "linked");
        gtk_box_append(GTK_BOX(lk), button("Open…", "FITS map of position angles, from north through east "
                                           "(degrees, or radians)", G_CALLBACK(on_vec_open_clicked), app));
        app->vec_clear_btn = button("×", "Remove the vectors", G_CALLBACK(on_vec_clear_clicked), app);
        gtk_box_append(GTK_BOX(lk), app->vec_clear_btn);
        gtk_box_append(GTK_BOX(row), lk);
        app->vec_file_label = gtk_label_new("none");
        gtk_label_set_ellipsize(GTK_LABEL(app->vec_file_label), PANGO_ELLIPSIZE_MIDDLE);
        gtk_label_set_xalign(GTK_LABEL(app->vec_file_label), 0);
        gtk_widget_set_hexpand(app->vec_file_label, TRUE);
        gtk_box_append(GTK_BOX(row), app->vec_file_label);
        labeled(vg, 1, "Angles", row);
    }
    {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *lk = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(lk, "linked");
        app->vec_len_open_btn = button("Open…", "Optional: a map on the angle map's grid whose values set the lengths "
                                       "(e.g. polarized intensity or fraction)", G_CALLBACK(on_vec_len_open_clicked), app);
        app->vec_len_clear_btn = button("×", "Constant lengths", G_CALLBACK(on_vec_len_clear_clicked), app);
        gtk_box_append(GTK_BOX(lk), app->vec_len_open_btn);
        gtk_box_append(GTK_BOX(lk), app->vec_len_clear_btn);
        gtk_box_append(GTK_BOX(row), lk);
        app->vec_len_label = gtk_label_new("constant");
        gtk_label_set_ellipsize(GTK_LABEL(app->vec_len_label), PANGO_ELLIPSIZE_MIDDLE);
        gtk_label_set_xalign(GTK_LABEL(app->vec_len_label), 0);
        gtk_widget_set_hexpand(app->vec_len_label, TRUE);
        gtk_box_append(GTK_BOX(row), app->vec_len_label);
        labeled(vg, 2, "Lengths", row);
    }
    gtk_box_append(GTK_BOX(side), vg);

    app->vec_opts = grid_new();
    GtkWidget *og = app->vec_opts;
    {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        app->vec_unit_dd = gtk_drop_down_new_from_strings((const char *const[]){"Unit from BUNIT", "Degrees", "Radians", NULL});
        gtk_widget_set_tooltip_text(app->vec_unit_dd, "Unit of the angles (from BUNIT: radians if it says rad, else degrees)");
        g_signal_connect(app->vec_unit_dd, "notify::selected", G_CALLBACK(on_vec_param_notify), app);
        gtk_box_append(GTK_BOX(row), app->vec_unit_dd);
        labeled(og, 0, "Angle unit", row);
    }
    {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        app->vec_rot_spin = gtk_spin_button_new_with_range(-180, 180, 1);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(app->vec_rot_spin), 1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->vec_rot_spin), 0);
        gtk_editable_set_width_chars(GTK_EDITABLE(app->vec_rot_spin), 6);
        gtk_widget_set_tooltip_text(app->vec_rot_spin, "Added to every angle (degrees, counter-clockwise). 90 shows "
                                    "the magnetic field from E-vector angles (CARTA: rotation offset; casaviewer: "
                                    "Extra rotation).");
        g_signal_connect(app->vec_rot_spin, "value-changed", G_CALLBACK(on_vec_param_changed), app);
        GtkWidget *l = gtk_label_new("°  (90 = B field)");
        gtk_widget_add_css_class(l, "dim-label");
        gtk_box_append(GTK_BOX(row), app->vec_rot_spin);
        gtk_box_append(GTK_BOX(row), l);
        labeled(og, 1, "Rotation", row);
    }
    {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        app->vec_step_spin = gtk_spin_button_new_with_range(1, 500, 1);
        gtk_widget_set_tooltip_text(app->vec_step_spin, "One vector every N pixels of the angle map");
        g_signal_connect(app->vec_step_spin, "value-changed", G_CALLBACK(on_vec_param_changed), app);
        app->vec_size_spin = gtk_spin_button_new_with_range(0.5, 2000, 0.5);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(app->vec_size_spin), 1);
        gtk_widget_set_tooltip_text(app->vec_size_spin, "Length in pixels of the angle map (for the scale value when "
                                    "a length map is used)");
        g_signal_connect(app->vec_size_spin, "value-changed", G_CALLBACK(on_vec_param_changed), app);
        GtkWidget *l1 = gtk_label_new("px,  length"), *l2 = gtk_label_new("px");
        gtk_widget_add_css_class(l1, "dim-label");
        gtk_widget_add_css_class(l2, "dim-label");
        gtk_box_append(GTK_BOX(row), app->vec_step_spin);
        gtk_box_append(GTK_BOX(row), l1);
        gtk_box_append(GTK_BOX(row), app->vec_size_spin);
        gtk_box_append(GTK_BOX(row), l2);
        labeled(og, 2, "Every", row);
    }
    app->vec_ref_entry = gtk_entry_new();
    gtk_widget_add_css_class(app->vec_ref_entry, "mono");
    gtk_widget_set_tooltip_text(app->vec_ref_entry, "Length-map value drawn with the length above (the scale bar). "
                                "Empty: a round value near the 95th percentile.");
    g_signal_connect(app->vec_ref_entry, "changed", G_CALLBACK(on_vec_param_changed), app);
    labeled(og, 3, "Scale value", app->vec_ref_entry);
    {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        app->vec_min_entry = gtk_entry_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(app->vec_min_entry), "length ≥");
        gtk_widget_set_tooltip_text(app->vec_min_entry, "Hide vectors where the length map is below this value");
        app->vec_sigma_entry = gtk_entry_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(app->vec_sigma_entry), "image ≥ … σ");
        gtk_widget_set_tooltip_text(app->vec_sigma_entry, "Hide vectors where this image is below this many σ "
                                    "(its clipped rms)");
        GtkWidget *ents[] = {app->vec_min_entry, app->vec_sigma_entry};
        for (int i = 0; i < 2; i++) {
            gtk_widget_add_css_class(ents[i], "mono");
            gtk_editable_set_width_chars(GTK_EDITABLE(ents[i]), 8);
            gtk_widget_set_hexpand(ents[i], TRUE);
            g_signal_connect(ents[i], "changed", G_CALLBACK(on_vec_param_changed), app);
            gtk_box_append(GTK_BOX(row), ents[i]);
        }
        labeled(og, 4, "Show where", row);
    }
    app->vec_color_btn = color_button_new();
    gtk_widget_set_tooltip_text(app->vec_color_btn, "Vector colour");
    color_button_set(app->vec_color_btn, 1.0, 0.85, 0.2);
    g_signal_connect(app->vec_color_btn, "notify::rgba", G_CALLBACK(on_vec_param_notify), app);
    app->vec_width_spin = width_spin_new(1.5);
    g_signal_connect(app->vec_width_spin, "value-changed", G_CALLBACK(on_vec_param_changed), app);
    {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_append(GTK_BOX(row), app->vec_color_btn);
        gtk_box_append(GTK_BOX(row), app->vec_width_spin);
        labeled(og, 5, "Line", row);
    }
    gtk_box_append(GTK_BOX(side), og);
    app->vec_status_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(app->vec_status_label), 0.0);
    gtk_label_set_wrap(GTK_LABEL(app->vec_status_label), TRUE);
    gtk_widget_add_css_class(app->vec_status_label, "hint");
    gtk_box_append(GTK_BOX(side), app->vec_status_label);
    gtk_widget_set_sensitive(app->vec_opts, FALSE);
    gtk_widget_set_sensitive(app->vec_clear_btn, FALSE);
    gtk_widget_set_sensitive(app->vec_len_open_btn, FALSE);
    gtk_widget_set_sensitive(app->vec_len_clear_btn, FALSE);
    side = page;

    /* ---- Mouse ---- */
    gtk_box_append(GTK_BOX(side), section_title("Mouse"));
    GtkWidget *mg = grid_new();
    app->zoom_sens_scale = sens_scale_new(app, app->zoom_sens);
    gtk_widget_set_tooltip_text(app->zoom_sens_scale, "Zoom speed of the scroll wheel, trackpad and pinch");
    labeled(mg, 0, "Zoom", app->zoom_sens_scale);
    app->contrast_sens_scale = sens_scale_new(app, app->contrast_sens);
    gtk_widget_set_tooltip_text(app->contrast_sens_scale, "Speed of the right-drag level / contrast adjustment");
    labeled(mg, 1, "Contrast drag", app->contrast_sens_scale);
    gtk_box_append(GTK_BOX(side), mg);
    return side;
}

static GtkWidget *build_measure_page(AppState *app) {
    GtkWidget *side = page_box();

    /* ---- Image ---- */
    gtk_box_append(GTK_BOX(side), section_title("Image"));
    GtkWidget *ig = grid_new();
    app->inf_file = kv_row(ig, 0, "File");
    app->inf_size = kv_row(ig, 1, "Size");
    app->inf_unit = kv_row(ig, 2, "Unit");
    app->inf_beam = kv_row(ig, 3, "Beam");
    {                                    /* "Set…" next to the beam value */
        g_object_ref(app->inf_beam);
        gtk_grid_remove(GTK_GRID(ig), app->inf_beam);
        GtkWidget *hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_append(GTK_BOX(hb), app->inf_beam);
        g_object_unref(app->inf_beam);
        GtkWidget *bb = button("Set…", "Set the beam by hand (when the header has none, or to replace it)",
                               G_CALLBACK(on_beam_set_clicked), app);
        gtk_widget_add_css_class(bb, "flat");
        gtk_widget_set_valign(bb, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(hb), bb);
        gtk_grid_attach(GTK_GRID(ig), hb, 1, 3, 1, 1);
    }
    app->inf_pix = kv_row(ig, 4, "Pixel");
    app->inf_ppb = kv_row(ig, 5, "Pixels/beam");
    app->inf_rms = kv_row(ig, 6, "Noise (σ)");
    GtkWidget *val_labels[] = {app->inf_size, app->inf_beam, app->inf_pix, app->inf_ppb, app->inf_rms};
    for (size_t i = 0; i < G_N_ELEMENTS(val_labels); i++) gtk_widget_add_css_class(val_labels[i], "mono");
    gtk_box_append(GTK_BOX(side), ig);

    /* ---- Regions & photometry ---- */
    gtk_box_append(GTK_BOX(side), section_title("Regions & photometry"));
    GtkWidget *row1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *io = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(io, "linked");
    gtk_box_append(GTK_BOX(io), button("Load…", "Import a DS9 .reg file", G_CALLBACK(on_load_reg_clicked), app));
    gtk_box_append(GTK_BOX(io), button("Save…", "Export regions as DS9 .reg", G_CALLBACK(on_save_reg_clicked), app));
    gtk_box_append(GTK_BOX(io), button("CSV…", "Export photometry table", G_CALLBACK(on_export_csv_clicked), app));
    gtk_box_append(GTK_BOX(row1), io);
    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(row1), spacer);
    GtkWidget *sel = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(sel, "linked");
    gtk_box_append(GTK_BOX(sel), button("Src ⇄ Bkg", "Toggle source / background role of the selected region",
                                        G_CALLBACK(on_toggle_role_clicked), app));
    GtkWidget *del = button("Delete", "Delete the selected region  (Del)", G_CALLBACK(on_delete_region_clicked), app);
    gtk_widget_add_css_class(del, "destructive-action");
    gtk_box_append(GTK_BOX(sel), del);
    gtk_box_append(GTK_BOX(row1), sel);
    gtk_box_append(GTK_BOX(side), row1);
    app->auto_name_check = gtk_check_button_new_with_label("Name new regions (Circle_1, …)");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->auto_name_check), app->auto_name);
    gtk_widget_set_tooltip_text(app->auto_name_check, "Names are optional: untick to draw unnamed regions. "
                                "Double-click a region to give it a name or remove it.");
    g_signal_connect(app->auto_name_check, "toggled", G_CALLBACK(on_auto_name_toggled), app);
    {                                    /* name check, then Undo / Redo on the right */
        GtkWidget *nrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_hexpand(app->auto_name_check, TRUE);
        gtk_box_append(GTK_BOX(nrow), app->auto_name_check);
        GtkWidget *ur = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(ur, "linked");
#ifdef __APPLE__
        app->undo_btn = button("↶", "Undo the last region change  (⌘Z)", G_CALLBACK(on_undo_clicked), app);
        app->redo_btn = button("↷", "Redo  (⇧⌘Z)", G_CALLBACK(on_redo_clicked), app);
#else
        app->undo_btn = button("↶", "Undo the last region change  (Ctrl+Z)", G_CALLBACK(on_undo_clicked), app);
        app->redo_btn = button("↷", "Redo  (Shift+Ctrl+Z)", G_CALLBACK(on_redo_clicked), app);
#endif
        gtk_box_append(GTK_BOX(ur), app->undo_btn);
        gtk_box_append(GTK_BOX(ur), app->redo_btn);
        gtk_widget_set_sensitive(app->undo_btn, FALSE);
        gtk_widget_set_sensitive(app->redo_btn, FALSE);
        gtk_box_append(GTK_BOX(nrow), ur);
        gtk_box_append(GTK_BOX(side), nrow);
    }

    GtkWidget *srow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *sk = gtk_label_new("Style");
    gtk_widget_add_css_class(sk, "key");
    gtk_box_append(GTK_BOX(srow), sk);
    app->reg_color_btn = color_button_new();
    gtk_widget_set_tooltip_text(app->reg_color_btn, "Region colour (selected region and new regions)");
    app->reg_width_spin = width_spin_new(REG_DEFAULT_WIDTH);
    app->reg_dash_dd = gtk_drop_down_new_from_strings(kDashNames);
    gtk_box_append(GTK_BOX(srow), style_row(app->reg_color_btn, app->reg_width_spin, app->reg_dash_dd));
    GtkWidget *sbtn = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(sbtn, "linked");
    gtk_box_append(GTK_BOX(sbtn), button("All", "Give every region of this frame the style of the selected region",
                                         G_CALLBACK(on_reg_style_all), app));
    gtk_box_append(GTK_BOX(sbtn), button("Reset", "Default style (green sources, red backgrounds) for the selected "
                                         "region and new regions", G_CALLBACK(on_reg_style_reset), app));
    gtk_box_append(GTK_BOX(srow), sbtn);
    gtk_widget_set_tooltip_text(srow, "Colour, width and line style of the selected region; also used for newly "
                                "drawn regions. Saved in .reg files (color=, width=, dash=).");
    gtk_box_append(GTK_BOX(side), srow);
    region_style_ui_sync(app);
    g_signal_connect(app->reg_color_btn, "notify::rgba", G_CALLBACK(on_reg_color_changed), app);
    g_signal_connect(app->reg_width_spin, "value-changed", G_CALLBACK(on_reg_width_changed), app);
    g_signal_connect(app->reg_dash_dd, "notify::selected", G_CALLBACK(on_reg_dash_changed), app);

    /* annulus geometry (shown when an annulus is selected) */
    app->ann_row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *ar1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *ar2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *ak = gtk_label_new("Radii"), *ak2 = gtk_label_new("Rings");
    gtk_widget_add_css_class(ak, "key");
    gtk_widget_add_css_class(ak2, "key");
    gtk_widget_set_size_request(ak, 44, -1);
    gtk_widget_set_size_request(ak2, 44, -1);
    gtk_label_set_xalign(GTK_LABEL(ak), 0);
    gtk_label_set_xalign(GTK_LABEL(ak2), 0);
    app->ann_in_spin = gtk_spin_button_new_with_range(0.0, 1e6, 0.5);
    app->ann_out_spin = gtk_spin_button_new_with_range(0.1, 1e6, 0.5);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(app->ann_in_spin), 2);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(app->ann_out_spin), 2);
    gtk_widget_set_tooltip_text(app->ann_in_spin, "Inner radius of the annulus");
    gtk_widget_set_tooltip_text(app->ann_out_spin, "Outer radius of the annulus");
    app->ann_n_spin = gtk_spin_button_new_with_range(1, MAX_ANN_RADII - 1, 1);
    gtk_widget_set_tooltip_text(app->ann_n_spin, "Number of rings of equal width (also used for new annuli)");
    gtk_editable_set_width_chars(GTK_EDITABLE(app->ann_in_spin), 6);
    gtk_editable_set_width_chars(GTK_EDITABLE(app->ann_out_spin), 6);
    gtk_editable_set_width_chars(GTK_EDITABLE(app->ann_n_spin), 3);
    app->ann_unit = gtk_label_new("″");
    gtk_box_append(GTK_BOX(ar1), ak);
    gtk_box_append(GTK_BOX(ar1), app->ann_in_spin);
    gtk_box_append(GTK_BOX(ar1), gtk_label_new("–"));
    gtk_box_append(GTK_BOX(ar1), app->ann_out_spin);
    gtk_box_append(GTK_BOX(ar1), app->ann_unit);
    gtk_box_append(GTK_BOX(ar2), ak2);
    gtk_box_append(GTK_BOX(ar2), app->ann_n_spin);
    GtkWidget *hint = gtk_label_new("of equal width");
    gtk_widget_add_css_class(hint, "dim-label");
    gtk_box_append(GTK_BOX(ar2), hint);
    gtk_box_append(GTK_BOX(app->ann_row), ar1);
    gtk_box_append(GTK_BOX(app->ann_row), ar2);
    gtk_widget_set_visible(app->ann_row, FALSE);
    gtk_box_append(GTK_BOX(side), app->ann_row);
    g_signal_connect(app->ann_in_spin, "value-changed", G_CALLBACK(on_ann_changed), app);
    g_signal_connect(app->ann_out_spin, "value-changed", G_CALLBACK(on_ann_changed), app);
    g_signal_connect(app->ann_n_spin, "value-changed", G_CALLBACK(on_ann_changed), app);

    app->bg_sub_check = gtk_check_button_new_with_label("Subtract background-region mean from sources");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->bg_sub_check), TRUE);
    g_signal_connect(app->bg_sub_check, "toggled", G_CALLBACK(on_bg_check_toggled), app);
    gtk_box_append(GTK_BOX(side), app->bg_sub_check);

    GtkWidget *cal_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *cal_lbl = gtk_label_new("Calibration uncertainty");
    gtk_widget_add_css_class(cal_lbl, "key");
    gtk_box_append(GTK_BOX(cal_row), cal_lbl);
    app->cal_spin = gtk_spin_button_new_with_range(0.0, 100.0, 0.5);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(app->cal_spin), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->cal_spin), 0.0);
    gtk_widget_set_tooltip_text(app->cal_spin,
        "Fractional flux-scale uncertainty, added in quadrature: ± = √[(σ√N_beams)² + (f·S)²]");
    g_signal_connect(app->cal_spin, "value-changed", G_CALLBACK(on_cal_changed), app);
    gtk_box_append(GTK_BOX(cal_row), app->cal_spin);
    gtk_box_append(GTK_BOX(cal_row), gtk_label_new("%"));
    gtk_box_append(GTK_BOX(side), cal_row);

    const char *hdr[N_REG_COLS];
    for (int c = 0; c < N_REG_COLS; c++) hdr[c] = kRegCols[c].title;
    GtkWidget *hdr_row = make_reg_row(hdr, "reg-header");
    gtk_widget_set_margin_top(hdr_row, 6);
    gtk_box_append(GTK_BOX(side), hdr_row);

    GtkWidget *list_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(list_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(list_scroll, -1, 120);
    app->reg_listbox = gtk_list_box_new();
    gtk_widget_add_css_class(app->reg_listbox, "boxed-list");
    app->reg_sel_handler = g_signal_connect(app->reg_listbox, "row-selected", G_CALLBACK(on_row_selected), app);
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(app->reg_listbox), FALSE);
    g_signal_connect(app->reg_listbox, "row-activated", G_CALLBACK(on_region_row_activated), app);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(list_scroll), app->reg_listbox);
    gtk_box_append(GTK_BOX(side), list_scroll);

    app->reg_foot = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(app->reg_foot), 0.0);
    gtk_label_set_wrap(GTK_LABEL(app->reg_foot), TRUE);
    gtk_widget_add_css_class(app->reg_foot, "hint");
    gtk_box_append(GTK_BOX(side), app->reg_foot);
    update_reg_footnote(app);

    /* ---- Selected region ---- */
    app->rd_title = section_title("Selected region");
    gtk_label_set_ellipsize(GTK_LABEL(app->rd_title), PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(side), app->rd_title);
    GtkWidget *rg = grid_new();
    app->rd_centre = kv_row(rg, 0, "Centre");
    app->rd_centre_deg = kv_row(rg, 1, "");
    app->rd_size = kv_row(rg, 2, "Size");
    app->rd_area = kv_row(rg, 3, "Area");
    app->rd_npix = kv_row(rg, 4, "Pixels");
    app->rd_flux = kv_row(rg, 5, "Flux density");
    app->rd_range = kv_row(rg, 6, "Min … max");
    app->rd_mean = kv_row(rg, 7, "Mean");
    app->rd_median = kv_row(rg, 8, "Median");
    app->rd_std = kv_row(rg, 9, "Std. dev.");
    app->rd_var = kv_row(rg, 10, "Variance");
    GtkWidget *rdv[] = {app->rd_centre, app->rd_centre_deg, app->rd_size, app->rd_area, app->rd_npix, app->rd_flux,
                        app->rd_range, app->rd_mean, app->rd_median, app->rd_std, app->rd_var};
    for (size_t i = 0; i < G_N_ELEMENTS(rdv); i++) {
        gtk_widget_add_css_class(rdv[i], "mono");
        gtk_label_set_ellipsize(GTK_LABEL(rdv[i]), PANGO_ELLIPSIZE_NONE);
        gtk_label_set_wrap(GTK_LABEL(rdv[i]), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(rdv[i]), PANGO_WRAP_WORD_CHAR);
    }
    gtk_box_append(GTK_BOX(side), rg);

    GtkWidget *rb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(rb, "linked");
    gtk_widget_set_halign(rb, GTK_ALIGN_END);
    gtk_widget_set_margin_top(rb, 4);
    GtkWidget *rw = button("Region…", "Region window: exact centre and size, spectrum, profile and Gaussian fit "
                                      "of the selected region; also opens with a double-click on a region",
                           G_CALLBACK(on_region_edit_clicked), app);
    gtk_widget_add_css_class(rw, "suggested-action");
    gtk_box_append(GTK_BOX(rb), button("All regions…", "Table with the statistics of every region (copyable)",
                                       G_CALLBACK(on_stats_table_clicked), app));
    gtk_box_append(GTK_BOX(rb), rw);
    gtk_box_append(GTK_BOX(side), rb);
    return side;
}

static GtkWidget *build_sidebar(AppState *app) {
    GtkWidget *side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_size_request(side, 420, -1);
    gtk_widget_set_margin_start(side, 8);
    gtk_widget_set_margin_end(side, 8);
    gtk_widget_set_margin_top(side, 6);

    GtkWidget *stack = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    GtkWidget *dscroll = gtk_scrolled_window_new();          /* the panel scrolls on small screens */
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(dscroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(dscroll), build_display_page(app));
    gtk_stack_add_titled(GTK_STACK(stack), dscroll, "display", "Display");
    GtkWidget *mscroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(mscroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(mscroll), build_measure_page(app));
    gtk_stack_add_titled(GTK_STACK(stack), mscroll, "measure", "Image & statistics");
    gtk_widget_set_vexpand(stack, TRUE);

    GtkWidget *sw = gtk_stack_switcher_new();
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(sw), GTK_STACK(stack));
    gtk_widget_set_halign(sw, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(side), sw);
    gtk_box_append(GTK_BOX(side), stack);
    return side;
}

void activate(GtkApplication *gtk_app, gpointer user_data) {
    AppState *app = user_data;
    if (app->window) {
        gtk_window_present(GTK_WINDOW(app->window));
        return;
    }
    app->gtk_app = gtk_app;
    /* gtk_init() has run setlocale(LC_ALL, "") by now, so force '.' decimals
     * again here for FITS/DS9/CSV output (setting it in main() is too early). */
    setlocale(LC_NUMERIC, "C");

    GtkCssProvider *css = gtk_css_provider_new();
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(css, APP_CSS);
#else
    gtk_css_provider_load_from_data(css, APP_CSS, -1);
#endif
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    app->window = gtk_application_window_new(gtk_app);
    gtk_window_set_title(GTK_WINDOW(app->window), "Brewer");
    undo_install_shortcuts(app);
    gtk_widget_add_css_class(app->window, "app-window");
    gtk_window_set_default_size(GTK_WINDOW(app->window), 1440, 900);

    app->frames_grid = gtk_grid_new();
    gtk_grid_set_row_homogeneous(GTK_GRID(app->frames_grid), TRUE);
    gtk_grid_set_column_homogeneous(GTK_GRID(app->frames_grid), TRUE);
    gtk_grid_set_row_spacing(GTK_GRID(app->frames_grid), 2);
    gtk_grid_set_column_spacing(GTK_GRID(app->frames_grid), 2);
    gtk_widget_set_hexpand(app->frames_grid, TRUE);
    gtk_widget_set_vexpand(app->frames_grid, TRUE);
    gtk_widget_add_css_class(app->frames_grid, "frames-grid");

    app->colorbar = gtk_drawing_area_new();
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(app->colorbar), 34);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(app->colorbar), on_draw_colorbar, app, NULL);

    /* Left column: toolbar / frame bar / frames / colorbar / cube bar / status */
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(left), build_toolbar(app));
    gtk_box_append(GTK_BOX(left), build_frame_bar(app));
    gtk_box_append(GTK_BOX(left), app->frames_grid);
    gtk_box_append(GTK_BOX(left), app->colorbar);
    app->cube_bar = build_cube_bar(app);
    gtk_box_append(GTK_BOX(left), app->cube_bar);
    gtk_box_append(GTK_BOX(left), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    gtk_box_append(GTK_BOX(left), build_status_bar(app));

    GtkWidget *side = build_sidebar(app);

    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(paned), left);
    gtk_paned_set_end_child(GTK_PANED(paned), side);
    gtk_paned_set_resize_end_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_position(GTK_PANED(paned), 1440 - 448);
    gtk_window_set_child(GTK_WINDOW(app->window), paned);

    frame_new(app);
    frame_ui_sync(app);
    update_status(app);
    gtk_window_present(GTK_WINDOW(app->window));
    gtk_widget_grab_focus(app->cur->area);
}

