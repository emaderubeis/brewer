/* win_profile.h — Radial profile window (annulus regions). */
#pragma once

/* Recompute from the current frame's selected annulus */
void prof_refresh(AppState *app);

void on_profile_clicked(GtkButton *btn, gpointer u);
