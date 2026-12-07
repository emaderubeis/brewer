/* settings.h — Persistent preferences (settings.ini). */
#pragma once

void settings_load(AppState *app);

GtkWidget *sens_scale_new(AppState *app, double value);
