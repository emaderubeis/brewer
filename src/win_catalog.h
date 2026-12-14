/* win_catalog.h — Catalog window: files, VizieR queries, marker styles, source inspector. */
#pragma once

void open_catalog_window(AppState *app);

void on_catalogs_clicked(GtkButton *b, gpointer user_data);

/* Refresh the window after the current frame or its catalogs changed */
void catwin_refresh(AppState *app);

/* Select a source clicked on the image and show its catalog entry */
void catwin_select(AppState *app, Frame *f, int cat, long row);

/* Cone search around the frame centre; the result is added to the frame when it arrives */
void catalog_query_vizier(AppState *app, Frame *f, const char *id, const char *label, double radius_deg, long max_rows);
