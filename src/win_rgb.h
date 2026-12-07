/* win_rgb.h — RGB composition dialog. */
#pragma once

/* Per-channel keywords of an RGB cube */
void fits_write_rgb_keys(fitsfile *fp, const char *names[3], const char *units[3],
        const double bmaj[3], const double bmin[3], const double bpa[3], int *st);

void on_rgb_clicked(GtkButton *btn, gpointer u);

/* sidebar: channel being edited and its visibility */
void rgb_ui_sync(AppState *app);

void on_rgb_chan_toggled(GtkToggleButton *b, gpointer u);

void on_rgb_show_toggled(GtkCheckButton *b, gpointer u);
