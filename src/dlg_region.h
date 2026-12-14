/* dlg_region.h — Region dialog: exact centre and size. */
#pragma once

/* Follow the selection; refill only if the region or its geometry changed */
void regdlg_sync(AppState *app);

void open_region_dialog(AppState *app);

void on_region_edit_clicked(GtkButton *b, gpointer u);

void on_region_row_activated(GtkListBox *lb, GtkListBoxRow *row, gpointer u);

/* Sexagesimal text: hours (RA, hh:mm:ss.ssss) or degrees (±dd:mm:ss.sss) */
void fmt_hms(double deg, bool hours, char *buf, size_t n);

/* "10:00:28.6", "10h00m28.6s", "10 00 28.6", "+02d13m17s" or degrees; sexagesimal RA in hours if ra_hours */
bool parse_sky_value(const char *in, bool ra_hours, double *deg);
