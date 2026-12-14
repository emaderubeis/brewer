/* main.c — Program entry point. */
#include "brewer.h"

static void on_app_open(GApplication *gapp, GFile **files, int n_files, const char *hint, gpointer user_data) {
    (void)hint;
    AppState *app = user_data;
    activate(GTK_APPLICATION(gapp), app);
    for (int i = 0; i < n_files; i++) {
        char *path = g_file_get_path(files[i]);
        if (!path) continue;
        if (g_str_has_suffix(path, ".brewer")) { session_open(app, path); g_free(path); return; }
        Frame *f = (i == 0 && !frame_loaded(app->cur)) ? app->cur : frame_new(app);
        if (f) {
            set_current_frame(app, f);
            open_fits_into(f, path);
        }
        g_free(path);
    }
    if (n_files > 0 && app->nframes > 1)
        set_current_frame(app, &app->frames[app->order[0]]);
}

/* Settings and caches used to live in .../emaviewer: move them once to .../brewer */
static void migrate_old_dirs(void) {
    const char *base[2] = {g_get_user_config_dir(), g_get_user_cache_dir()};
    for (int i = 0; i < 2; i++) {
        char *old = g_build_filename(base[i], "emaviewer", NULL), *neu = g_build_filename(base[i], "brewer", NULL);
        if (g_file_test(old, G_FILE_TEST_IS_DIR) && !g_file_test(neu, G_FILE_TEST_EXISTS)) g_rename(old, neu);
        g_free(old);
        g_free(neu);
    }
}

int main(int argc, char **argv) {
    static AppState app; /* static: large struct (LUT, frames) */
    memset(&app, 0, sizeof(app));
    app.ann_new_n = 10;
    curl_global_init(CURL_GLOBAL_DEFAULT);
    migrate_old_dirs();
    settings_load(&app);

    app.req_queue = g_async_queue_new();
    app.worker = g_thread_new("fits-loader", slice_worker_main, &app);

    GtkApplication *gtk_app = gtk_application_new("org.radioastro.brewer",
                                                  G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE);
    g_signal_connect(gtk_app, "activate", G_CALLBACK(activate), &app);
    g_signal_connect(gtk_app, "open", G_CALLBACK(on_app_open), &app);
    g_object_set_data(G_OBJECT(gtk_app), "app-state", &app);   /* used by the regression tests */

    int status = g_application_run(G_APPLICATION(gtk_app), argc, argv);

    /* Stop the loader */
    for (int i = 0; i < MAX_FRAMES; i++) g_atomic_int_set(&app.frames[i].atomic_gen, -1);
    SliceRequest *quit = g_new0(SliceRequest, 1);
    quit->quit = true;
    g_async_queue_push_sorted(app.req_queue, quit, cmp_requests, NULL);
    g_thread_join(app.worker);
    SliceRequest *r;
    while ((r = g_async_queue_try_pop(app.req_queue))) g_free(r);
    g_async_queue_unref(app.req_queue);

    for (int i = 0; i < MAX_FRAMES; i++) {
        Frame *f = &app.frames[i];
        if (!f->in_use) continue;
        cache_clear(f);
        g_free(f->pending);
        image_free(&f->img);
        if (f->view_surface) cairo_surface_destroy(f->view_surface);
        free(f->col_idx);
        clear_regions(f);
        regions_history_clear(f);
        vectors_free(f);
        catalogs_clear(f);
        free(f->regions);
        contour_cache_free(&f->cc);
    }
    free(app.temp_poly_x);
    free(app.temp_poly_y);
    g_object_unref(gtk_app);
    curl_global_cleanup();
    return status;
}