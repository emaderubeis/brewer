/* colormap.h — Colormaps, stretches and the lookup table. */
#pragma once

extern const Colormap kColormaps[];

extern const int kNumColormaps;

double apply_stretch(int s, double t);

void frame_rebuild_lut(Frame *f);
