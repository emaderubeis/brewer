/* callbacks.h — Toolbar and panel callbacks. */
#pragma once

void set_visual_contrast_range(Frame *f, double lo, double hi);

/* Open a FITS file in frame f; with more than one image HDU, ask which (dlg_hdu.c) */
void open_fits_into(Frame *f, const char *path);
/* Open image HDU hdu (1-based; 0 = the first image) */
void open_fits_into_hdu(Frame *f, const char *path, int hdu);

GListModel *make_filters(const char *name, const char *const *patterns);

void on_open_fits_clicked(GtkButton *btn, gpointer user_data);

void on_new_frame_clicked(GtkButton *btn, gpointer user_data);

void on_close_frame_clicked(GtkButton *btn, gpointer user_data);

void on_frame_btn_toggled(GtkToggleButton *b, gpointer user_data);

void on_tile_toggled(GtkToggleButton *b, gpointer user_data);

void on_blink_toggled(GtkToggleButton *b, gpointer user_data);

void on_match_scale_toggled(GtkCheckButton *b, gpointer user_data);

void on_match_cmap_toggled(GtkCheckButton *b, gpointer user_data);

void on_lock_toggled(GtkCheckButton *b, gpointer user_data);

void on_show_header_clicked(GtkButton *btn, gpointer user_data);

void on_mode_toggled(GtkToggleButton *btn, gpointer user_data);

void on_load_reg_clicked(GtkButton *btn, gpointer user_data);

void on_save_reg_clicked(GtkButton *btn, gpointer user_data);

void on_export_csv_clicked(GtkButton *btn, gpointer user_data);

void on_toggle_role_clicked(GtkButton *btn, gpointer user_data);

void on_delete_region_clicked(GtkButton *btn, gpointer user_data);

void on_zoom_in(GtkButton *b, gpointer u);

void on_zoom_out(GtkButton *b, gpointer u);

void on_zoom_fit(GtkButton *b, gpointer u);

void on_zoom_1to1(GtkButton *b, gpointer u);

void on_row_selected(GtkListBox *box, GtkListBoxRow *row, gpointer user_data);

void on_lut_param_changed(GObject *obj, GParamSpec *pspec, gpointer user_data);

void on_invert_toggled(GtkCheckButton *b, gpointer user_data);

void on_interval_changed(GObject *obj, GParamSpec *pspec, gpointer user_data);

void on_range_entry_activate(GtkEntry *e, gpointer user_data);

void on_range_entry_leave(GtkEventControllerFocus *c, gpointer user_data);

void invalidate_contours(AppState *app);

void on_cont_toggled(GtkCheckButton *b, gpointer user_data);

void on_cont_src_changed(GObject *obj, GParamSpec *pspec, gpointer user_data);

void on_cont_levels_activate(GtkEntry *e, gpointer u);

void on_cont_sigma_activate(GtkEntry *e, gpointer u);

void on_cont_levels_leave(GtkEventControllerFocus *c, gpointer u);

void on_cont_sigma_leave(GtkEventControllerFocus *c, gpointer u);

void on_slice_adj_changed(GtkAdjustment *adj, gpointer user_data);
void on_stokes_changed(GObject *dd, GParamSpec *ps, gpointer user_data);

void set_playing(AppState *app, bool on);

void on_play_toggled(GtkToggleButton *btn, gpointer user_data);

void on_prev_clicked(GtkButton *b, gpointer u);

void on_next_clicked(GtkButton *b, gpointer u);

void on_bg_check_toggled(GtkCheckButton *btn, gpointer user_data);

void on_cal_changed(GtkSpinButton *spin, gpointer user_data);

void on_grid_toggled(GtkCheckButton *c, gpointer user_data);
