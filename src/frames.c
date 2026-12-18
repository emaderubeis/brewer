/* frames.c — Frames (tiles): open, close, match, blink. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * Frame management
 * ------------------------------------------------------------------------- */

void rebuild_frame_buttons(AppState *app) {
    app->ui_syncing = true;
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(app->frame_btn_box)))
        gtk_box_remove(GTK_BOX(app->frame_btn_box), child);
    GtkWidget *first = NULL;
    for (int i = 0; i < app->nframes; i++) {
        Frame *f = &app->frames[app->order[i]];
        char lbl[16];
        snprintf(lbl, sizeof(lbl), "%d", i + 1);
        GtkWidget *b = gtk_toggle_button_new_with_label(lbl);
        if (first) gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(b), GTK_TOGGLE_BUTTON(first));
        else first = b;
        char *bname = f->img.width > 0 ? image_display_name(&f->img) : g_strdup("(empty)");
        char tip[400];
        snprintf(tip, sizeof(tip), "Frame %d: %s", i + 1, bname);
        g_free(bname);
        gtk_widget_set_tooltip_text(b, tip);
        g_object_set_data(G_OBJECT(b), "frame", f);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(b), f == app->cur);
        g_signal_connect(b, "toggled", G_CALLBACK(on_frame_btn_toggled), app);
        gtk_box_append(GTK_BOX(app->frame_btn_box), b);
    }
    app->ui_syncing = false;
}

void rebuild_contour_src_model(AppState *app) {
    app->ui_syncing = true;
    guint n = g_list_model_get_n_items(G_LIST_MODEL(app->cont_src_model));
    char **items = g_new0(char *, (size_t)app->nframes + 2);
    items[0] = g_strdup("This frame");
    for (int i = 0; i < app->nframes; i++) {
        Frame *f = &app->frames[app->order[i]];
        char *bname = f->img.width > 0 ? image_display_name(&f->img) : g_strdup("empty");
        items[i + 1] = g_strdup_printf("Frame %d · %s", i + 1, bname);
        g_free(bname);
    }
    gtk_string_list_splice(app->cont_src_model, 0, n, (const char *const *)items);
    g_strfreev(items);
    app->ui_syncing = false;
}

void relayout_frames(AppState *app) {
    bool t = tiled(app);
    int cols = 1;
    if (t) while (cols * cols < app->nframes) cols++;
    GtkLayoutManager *lm = gtk_widget_get_layout_manager(app->frames_grid);
    for (int i = 0; i < app->nframes; i++) {
        Frame *f = &app->frames[app->order[i]];
        GtkGridLayoutChild *lc = GTK_GRID_LAYOUT_CHILD(gtk_layout_manager_get_layout_child(lm, f->area));
        gtk_grid_layout_child_set_column(lc, t ? i % cols : 0);
        gtk_grid_layout_child_set_row(lc, t ? i / cols : 0);
        gtk_widget_set_visible(f->area, t || f == app->cur);
    }
    redraw_all(app);
}

void frame_free_data(Frame *f) {
    f->file_gen = ++f->app->gen_counter;
    g_atomic_int_set(&f->atomic_gen, f->file_gen);
    cache_clear(f);
    g_free(f->pending);
    f->pending = NULL;
    image_free(&f->img);
    memset(&f->img, 0, sizeof(f->img));
    f->man_bmaj = f->man_bmin = f->man_bpa = 0;
    f->stokes = 0;
    g_atomic_int_set(&f->atomic_stokes, 0);
    f->data = NULL;
    f->stats = NULL;
    f->shown_slice = f->want_slice = -1;
    clear_regions(f);
    regions_history_clear(f);
    vectors_free(f);
    catalogs_clear(f);
    contour_cache_free(&f->cc);
    catwin_refresh(f->app);
}

Frame *frame_new(AppState *app) {
    Frame *f = NULL;
    for (int i = 0; i < MAX_FRAMES && !f; i++)
        if (!app->frames[i].in_use) f = &app->frames[i];
    if (!f) {
        show_alert(GTK_WINDOW(app->window), "Too many frames", "Close a frame before opening another.");
        return NULL;
    }
    int slot = (int)(f - app->frames);
    memset(f, 0, sizeof(*f));
    f->app = app;
    f->slot = slot;
    f->in_use = true;
    f->view_zoom = 1.0;
    f->want_slice = f->shown_slice = -1;
    f->selected_region = -1;
    f->interval = IV_DEFAULT;
    if (app->cur && app->cur != f) { f->cmap = app->cur->cmap; f->stretch = app->cur->stretch; f->inv = app->cur->inv; }
    else if (app->cmap_dd) {
        f->cmap = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(app->cmap_dd));
        f->stretch = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(app->stretch_dd));
        f->inv = gtk_check_button_get_active(GTK_CHECK_BUTTON(app->invert_check));
    }
    frame_rebuild_lut(f);
    f->cont_src = -1;
    f->cont_style = (LineStyle){true, 1.0, 1.0, 1.0, CONT_DEFAULT_WIDTH, LS_SOLID};
    f->cont_neg_dash = true;
    snprintf(f->cont_levels_str, sizeof(f->cont_levels_str), "%s", DEFAULT_CONTOUR_LEVELS);
    f->cont_nlev = parse_levels(f->cont_levels_str, f->cont_levels, MAX_CONTOUR_LEVELS);
    f->file_gen = ++app->gen_counter;
    g_atomic_int_set(&f->atomic_gen, f->file_gen);

    f->area = gtk_drawing_area_new();
    gtk_widget_set_hexpand(f->area, TRUE);
    gtk_widget_set_vexpand(f->area, TRUE);
    gtk_widget_set_focusable(f->area, TRUE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(f->area), on_draw_canvas, f, NULL);
    g_signal_connect(f->area, "resize", G_CALLBACK(on_canvas_resize), f);

    GtkEventController *motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(on_canvas_motion), f);
    g_signal_connect(motion, "leave", G_CALLBACK(on_canvas_leave), f);
    gtk_widget_add_controller(f->area, motion);

    GtkGesture *click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), 0);
    g_signal_connect(click, "pressed", G_CALLBACK(on_canvas_pressed), f);
    g_signal_connect(click, "released", G_CALLBACK(on_canvas_released), f);
    gtk_widget_add_controller(f->area, GTK_EVENT_CONTROLLER(click));

    GtkEventController *scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    g_signal_connect(scroll, "scroll", G_CALLBACK(on_canvas_scroll), f);
    gtk_widget_add_controller(f->area, scroll);

    GtkGesture *pinch = gtk_gesture_zoom_new();      /* trackpad pinch */
    g_signal_connect(pinch, "begin", G_CALLBACK(on_pinch_begin), f);
    g_signal_connect(pinch, "scale-changed", G_CALLBACK(on_pinch_scale), f);
    gtk_widget_add_controller(f->area, GTK_EVENT_CONTROLLER(pinch));

    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_canvas_key), f);
    gtk_widget_add_controller(f->area, keys);

    GtkDropTarget *drop = gtk_drop_target_new(G_TYPE_FILE, GDK_ACTION_COPY);
    g_signal_connect(drop, "drop", G_CALLBACK(on_canvas_drop), f);
    gtk_widget_add_controller(f->area, GTK_EVENT_CONTROLLER(drop));

    gtk_grid_attach(GTK_GRID(app->frames_grid), f->area, 0, 0, 1, 1);
    app->order[app->nframes++] = slot;
    if (!app->cur) app->cur = f;
    rebuild_frame_buttons(app);
    rebuild_contour_src_model(app);
    relayout_frames(app);
    return f;
}

void frame_close(AppState *app, Frame *f) {
    if (app->nframes <= 1) {           /* last frame: just empty it */
        frame_free_data(f);
        f->view_zoom = 1.0;
        f->view_pan_x = f->view_pan_y = 0.0;
        frame_ui_sync(app);
        rebuild_frame_buttons(app);
        rebuild_contour_src_model(app);
        redraw_all(app);
        return;
    }
    if (app->cur == f) set_playing(app, false);
    int pos = frame_number(app, f) - 1;
    frame_free_data(f);
    if (f->view_surface) cairo_surface_destroy(f->view_surface);
    f->view_surface = NULL;
    free(f->col_idx);
    f->col_idx = NULL;
    free(f->regions);
    f->regions = NULL;
    if (app->hover == f) app->hover = NULL;
    gtk_grid_remove(GTK_GRID(app->frames_grid), f->area);
    f->area = NULL;
    f->in_use = false;
    memmove(&app->order[pos], &app->order[pos + 1], (size_t)(app->nframes - pos - 1) * sizeof(int));
    app->nframes--;
    for (int i = 0; i < app->nframes; i++) {     /* contours sourced from the closed frame */
        Frame *g = &app->frames[app->order[i]];
        if (g->cont_src == f->slot) { g->cont_src = -1; g->cc.valid = false; }
    }
    if (app->cur == f) app->cur = &app->frames[app->order[pos < app->nframes ? pos : app->nframes - 1]];
    rebuild_frame_buttons(app);
    rebuild_contour_src_model(app);
    relayout_frames(app);
    frame_ui_sync(app);
}

/* Push the current frame's per-frame settings into the sidebar / cube bar */
void frame_ui_sync(AppState *app) {
    Frame *f = app->cur;
    app->ui_syncing = true;

    gtk_drop_down_set_selected(GTK_DROP_DOWN(app->interval_dd), f->interval);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(app->cmap_dd), (guint)f->cmap);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(app->stretch_dd), (guint)f->stretch);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->invert_check), f->inv);
    if (f->range_initialized) sync_range_entries(f);
    else {
        gtk_editable_set_text(GTK_EDITABLE(app->min_entry), "");
        gtk_editable_set_text(GTK_EDITABLE(app->max_entry), "");
    }

    bool cube = frame_loaded(f) && f->img.nslices > 1 && !f->img.is_rgb;
    gtk_widget_set_visible(app->cube_bar, cube);
    bool stk = cube && f->img.stokes_axis >= 0 && f->img.stokes_axis != f->img.cube_axis && f->img.nstokes > 1;
    gtk_widget_set_visible(app->stokes_box, stk);
    if (stk) {
        const char *names[17];
        char buf[16][16];
        for (int i = 0; i < f->img.nstokes; i++) names[i] = stokes_name(f->img.stokes_code[i], buf[i], sizeof buf[i]);
        names[f->img.nstokes] = NULL;
        GtkStringList *sl = gtk_string_list_new(names);
        gtk_drop_down_set_model(GTK_DROP_DOWN(app->stokes_dd), G_LIST_MODEL(sl));
        g_object_unref(sl);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(app->stokes_dd), (guint)f->stokes);
    }
    gtk_adjustment_configure(app->slice_adj, (double)(f->want_slice >= 0 ? f->want_slice + 1 : 1),
                             1.0, (double)(cube ? f->img.nslices : 1), 1.0, 10.0, 0.0);

    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->cont_check), f->cont_on);
    guint src_idx = 0;
    if (f->cont_src >= 0) {
        int n = frame_number(app, &app->frames[f->cont_src]);
        if (n > 0) src_idx = (guint)n;
        else f->cont_src = -1;
    }
    gtk_drop_down_set_selected(GTK_DROP_DOWN(app->cont_src_dd), src_idx);
    gtk_editable_set_text(GTK_EDITABLE(app->cont_levels_entry), f->cont_levels_str);
    if (f->cont_sigma_user > 0) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%.6g", f->cont_sigma_user);
        gtk_editable_set_text(GTK_EDITABLE(app->cont_sigma_entry), buf);
    } else {
        gtk_editable_set_text(GTK_EDITABLE(app->cont_sigma_entry), "");
    }
    contour_ui_sync(app);
    region_style_ui_sync(app);
    undo_ui_sync(app);
    vectors_ui_sync(app);
    overlay_titles_sync(app);
    rgb_ui_sync(app);

    for (GtkWidget *b = gtk_widget_get_first_child(app->frame_btn_box); b; b = gtk_widget_get_next_sibling(b))
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(b), g_object_get_data(G_OBJECT(b), "frame") == f);
    app->ui_syncing = false;

    update_info_panel(app);
    update_cube_labels(f);
    if (f->data) recalc_fluxes(f);
    else refresh_region_list(app);
    update_contour_label(app);
    update_zoom_label(app);

    char title[512];
    char *bname = frame_loaded(f) ? image_display_name(&f->img) : NULL;
    if (app->nframes > 1)
        snprintf(title, sizeof(title), "Brewer — %s  [frame %d/%d]", bname ? bname : "empty",
                 frame_number(app, f), app->nframes);
    else
        snprintf(title, sizeof(title), bname ? "Brewer — %s" : "Brewer%s", bname ? bname : "");
    gtk_window_set_title(GTK_WINDOW(app->window), title);
    g_free(bname);
    gtk_widget_queue_draw(app->colorbar);
}

void set_current_frame(AppState *app, Frame *f) {
    if (!f || !f->in_use) return;
    if (f == app->cur) return;
    if (app->play_source) set_playing(app, false);
    cancel_drawing(app);
    app->is_panning = app->is_scaling = app->is_moving = false;
    app->cur = f;
    frame_ui_sync(app);
    catwin_refresh(app);
    if (!tiled(app)) relayout_frames(app);
    else redraw_all(app);
}

