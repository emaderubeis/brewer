/* dlg_region.h — Region dialog: exact centre and size. */
#pragma once

/* Follow the selection; refill only if the region or its geometry changed */
void regdlg_sync(AppState *app);

void open_region_dialog(AppState *app);

void on_region_edit_clicked(GtkButton *b, gpointer u);

void on_region_row_activated(GtkListBox *lb, GtkListBoxRow *row, gpointer u);
