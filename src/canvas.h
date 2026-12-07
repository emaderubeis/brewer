/* canvas.h — Image canvas: drawing, mouse, scroll and keyboard. */
#pragma once

bool tiled(const AppState *app);

void on_draw_canvas(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer user_data);

/* Horizontal colour bar with "nice" linear ticks in data units (current frame) */
void on_draw_colorbar(GtkDrawingArea *area, cairo_t *cr, int W, int H, gpointer user_data);

void cancel_drawing(AppState *app);

void translate_region(DS9Region *reg, double dx, double dy);

void on_canvas_motion(GtkEventControllerMotion *ctrl, double x, double y, gpointer user_data);

void on_canvas_leave(GtkEventControllerMotion *ctrl, gpointer user_data);

void on_canvas_pressed(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data);

void on_canvas_released(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data);

void on_pinch_begin(GtkGesture *g, GdkEventSequence *seq, gpointer user_data);

void on_pinch_scale(GtkGestureZoom *g, double scale, gpointer user_data);

gboolean on_canvas_scroll(GtkEventControllerScroll *ctrl, double dx, double dy, gpointer user_data);

void zoom_center(Frame *f, double new_zoom);

void zoom_fit(Frame *f);

void zoom_one_to_one(Frame *f);

void step_slice(AppState *app, long delta);

gboolean on_canvas_key(GtkEventControllerKey *ctrl, guint keyval, guint keycode,
        GdkModifierType state, gpointer user_data);

void on_canvas_resize(GtkDrawingArea *area, int w, int h, gpointer user_data);

gboolean on_canvas_drop(GtkDropTarget *t, const GValue *value, double x, double y, gpointer user_data);
