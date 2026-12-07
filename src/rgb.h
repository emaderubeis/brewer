/* rgb.h — RGB frames: three planes combined into one colour image. */
#pragma once

/* Make channel `to` the active one: save the frame's display fields of the
 * previous channel, load those of the new one (also unit and beam). */
void rgb_switch(Frame *f, long to);

/* Collect the three planes and their display mapping. Returns false while a
 * visible channel's plane is still loading (it is requested). */
bool rgb_prepare(Frame *f, RgbPrep *p);

extern const char *const kRgbNames[3];
