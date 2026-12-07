/* win_spectrum.h — Region spectrum window (cubes). */
#pragma once

void spec_frame_changed(Frame *f);

GtkWidget *button_p(const char *label, const char *tooltip, GCallback cb, gpointer data);

void on_spectrum_clicked(GtkButton *btn, gpointer u);
