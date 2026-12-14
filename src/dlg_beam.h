/* dlg_beam.h — Setting the restoring beam by hand. */
#pragma once

void on_beam_set_clicked(GtkButton *b, gpointer app);
/* bmaj, bmin in arcsec, bpa in degrees; 0, 0 = use the file's beam again */
void frame_set_manual_beam(Frame *f, double bmaj, double bmin, double bpa);
