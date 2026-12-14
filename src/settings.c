/* settings.c — Persistent preferences (settings.ini). */
#include "brewer.h"

/* ---- persistent preferences (mouse sensitivity) ---- */
static char *settings_path(void) {
    char *d = g_build_filename(g_get_user_config_dir(), "brewer", NULL);
    g_mkdir_with_parents(d, 0755);
    char *p = g_build_filename(d, "settings.ini", NULL);
    g_free(d);
    return p;
}

void settings_load(AppState *app) {
    app->zoom_sens = app->contrast_sens = 1.0;
    app->auto_name = true;
    GKeyFile *kf = g_key_file_new();
    char *p = settings_path();
    if (g_key_file_load_from_file(kf, p, G_KEY_FILE_NONE, NULL)) {
        GError *e = NULL;
        double v = g_key_file_get_double(kf, "mouse", "zoom_sensitivity", &e);
        if (!e && v >= 0.1 && v <= 5) app->zoom_sens = v;
        g_clear_error(&e);
        v = g_key_file_get_double(kf, "mouse", "contrast_sensitivity", &e);
        if (!e && v >= 0.1 && v <= 5) app->contrast_sens = v;
        g_clear_error(&e);
        bool an = g_key_file_get_boolean(kf, "regions", "auto_name", &e);
        if (!e) app->auto_name = an;
        g_clear_error(&e);
        int vs = g_key_file_get_integer(kf, "catalogs", "vizier_server", &e);
        if (!e && vs >= 0 && vs < 3) app->viz_server = vs;
        g_clear_error(&e);
    }
    g_free(p);
    g_key_file_unref(kf);
}

void settings_save(AppState *app) {
    GKeyFile *kf = g_key_file_new();
    char *p = settings_path();
    g_key_file_load_from_file(kf, p, G_KEY_FILE_KEEP_COMMENTS, NULL);   /* keep other keys */
    g_key_file_set_double(kf, "mouse", "zoom_sensitivity", app->zoom_sens);
    g_key_file_set_double(kf, "mouse", "contrast_sensitivity", app->contrast_sens);
    g_key_file_set_boolean(kf, "regions", "auto_name", app->auto_name);
    g_key_file_set_integer(kf, "catalogs", "vizier_server", app->viz_server);
    g_key_file_save_to_file(kf, p, NULL);
    g_free(p);
    g_key_file_unref(kf);
}

static void on_sens_changed(GtkRange *r, gpointer user_data) {
    AppState *app = user_data;
    double v = pow(2.0, gtk_range_get_value(r));      /* slider is log2 of the multiplier */
    if (GTK_WIDGET(r) == app->zoom_sens_scale) app->zoom_sens = v;
    else app->contrast_sens = v;
    settings_save(app);
}

void on_auto_name_toggled(GtkCheckButton *c, gpointer user_data) {
    AppState *app = user_data;
    app->auto_name = gtk_check_button_get_active(c);
    settings_save(app);
}

static char *fmt_sens(GtkScale *s, double v, gpointer u) { (void)s; (void)u; return g_strdup_printf("%.2g×", pow(2.0, v)); }

GtkWidget *sens_scale_new(AppState *app, double value) {
    GtkWidget *sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, -3.0, 2.0, 0.05);   /* 1/8× … 4× */
    gtk_range_set_value(GTK_RANGE(sc), log2(value));
    gtk_scale_set_draw_value(GTK_SCALE(sc), TRUE);
    gtk_scale_set_value_pos(GTK_SCALE(sc), GTK_POS_RIGHT);
    gtk_scale_set_format_value_func(GTK_SCALE(sc), fmt_sens, NULL, NULL);
    gtk_scale_add_mark(GTK_SCALE(sc), 0.0, GTK_POS_BOTTOM, NULL);
    gtk_widget_set_hexpand(sc, TRUE);
    g_signal_connect(sc, "value-changed", G_CALLBACK(on_sens_changed), app);
    return sc;
}

