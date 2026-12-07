/* layout.h — Main window layout and toolbar. */
#pragma once

GtkWidget *grid_new(void);

GtkWidget *labeled(GtkWidget *grid, int row, const char *key, GtkWidget *w);

GtkWidget *button(const char *label, const char *tooltip, GCallback cb, AppState *app);

void activate(GtkApplication *gtk_app, gpointer user_data);
