/* frames.h — Frames (tiles): open, close, match, blink. */
#pragma once

void rebuild_frame_buttons(AppState *app);

void rebuild_contour_src_model(AppState *app);

void relayout_frames(AppState *app);

void frame_free_data(Frame *f);

Frame *frame_new(AppState *app);

void frame_close(AppState *app, Frame *f);

/* Push the current frame's per-frame settings into the sidebar / cube bar */
void frame_ui_sync(AppState *app);

void set_current_frame(AppState *app, Frame *f);
