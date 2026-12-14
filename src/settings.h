/* settings.h — Persistent preferences (settings.ini). */
#pragma once

void settings_load(AppState *app);

GtkWidget *sens_scale_new(AppState *app, double value);

/* Write the preferences to settings.ini */
void settings_save(AppState *app);

void on_auto_name_toggled(GtkCheckButton *c, gpointer user_data);
