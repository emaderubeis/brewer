/* panel.h — Side panel: status bar, region list, region details. */
#pragma once

void update_zoom_label(AppState *app);

void update_status(AppState *app);

const char *mode_hint(DrawMode m);

void update_info_panel(AppState *app);

void sync_range_entries(Frame *f);

void update_contour_label(AppState *app);

void update_reg_footnote(AppState *app);
void update_beam_info(AppState *app);   /* beam row of the Image panel */

extern const RegCol kRegCols[N_REG_COLS];

GtkWidget *make_reg_row(const char *cells[N_REG_COLS], const char *css_class);

void refresh_region_list(AppState *app);

void select_region(Frame *f, int idx);

void delete_selected_region(Frame *f);

void update_region_details(AppState *app);

void on_stats_table_clicked(GtkButton *b, gpointer u);

void on_ann_changed(GtkSpinButton *s, gpointer u);
