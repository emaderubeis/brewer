/* canvas.c — Image canvas: drawing, mouse, scroll and keyboard. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * Cairo canvas drawing
 * ------------------------------------------------------------------------- */
static void draw_region_shape(cairo_t *cr, PangoLayout *lay, const Frame *f,
                              const DS9Region *reg, bool is_selected, bool is_preview) {
    double r, g, b;
    if (is_preview) { r = 0.0; g = 0.90; b = 1.0; }
    else region_rgb(reg, false, &r, &g, &b);

    double scale = view_scale(f);
    double sx = 0, sy = 0;
    image_to_screen(f, reg->cx, reg->cy, &sx, &sy);

    if (reg->type == REG_CIRCLE) {
        cairo_new_path(cr);
        cairo_arc(cr, sx, sy, reg->r1 * scale, 0, 2.0 * M_PI);
    } else if (reg->type == REG_ANNULUS) {
        cairo_new_path(cr);
        for (int k = 0; k < reg->ann_n; k++) {
            if (reg->ann_r[k] * scale < 0.3) continue;
            cairo_new_sub_path(cr);
            cairo_arc(cr, sx, sy, reg->ann_r[k] * scale, 0, 2.0 * M_PI);
        }
    } else if (reg->type == REG_ELLIPSE) {
        cairo_new_path(cr);
        cairo_save(cr);
        cairo_translate(cr, sx, sy);
        cairo_rotate(cr, -reg->angle_deg * (M_PI / 180.0));
        cairo_scale(cr, fmax(1e-3, reg->r1 * scale), fmax(1e-3, reg->r2 * scale));
        cairo_arc(cr, 0.0, 0.0, 1.0, 0, 2.0 * M_PI);
        cairo_restore(cr);
    } else if (reg->type == REG_RECT) {
        cairo_new_path(cr);
        cairo_save(cr);
        cairo_translate(cr, sx, sy);
        cairo_rotate(cr, -reg->angle_deg * (M_PI / 180.0));
        double rw = reg->r1 * scale, rh = reg->r2 * scale;
        cairo_rectangle(cr, -rw, -rh, 2.0 * rw, 2.0 * rh);
        cairo_restore(cr);
    } else if (reg->type == REG_POLYGON && reg->poly_n >= 2) {
        cairo_new_path(cr);
        for (int i = 0; i < reg->poly_n; i++) {
            double vx = 0, vy = 0;
            image_to_screen(f, reg->poly_x[i], reg->poly_y[i], &vx, &vy);
            if (i == 0) cairo_move_to(cr, vx, vy);
            else cairo_line_to(cr, vx, vy);
        }
        if (!is_preview && reg->poly_n >= 3) cairo_close_path(cr);
    } else if (reg->type == REG_LINE) {
        double ax, ay, bx, by, s0x, s0y, s1x, s1y;
        line_ends(reg, &ax, &ay, &bx, &by);
        image_to_screen(f, ax, ay, &s0x, &s0y);
        image_to_screen(f, bx, by, &s1x, &s1y);
        cairo_new_path(cr);
        cairo_move_to(cr, s0x, s0y);
        cairo_line_to(cr, s1x, s1y);
        double L = hypot(s1x - s0x, s1y - s0y);
        if (L > 1e-6) {                       /* end bars: start plain, end with an arrow head */
            double ux = (s1x - s0x) / L, uy = (s1y - s0y) / L, h = 5.0;
            cairo_move_to(cr, s0x - uy * h, s0y + ux * h);
            cairo_line_to(cr, s0x + uy * h, s0y - ux * h);
            cairo_move_to(cr, s1x - 2.2 * h * ux - uy * h, s1y - 2.2 * h * uy + ux * h);
            cairo_line_to(cr, s1x, s1y);
            cairo_line_to(cr, s1x - 2.2 * h * ux + uy * h, s1y - 2.2 * h * uy - ux * h);
        }
    } else {
        return;
    }

    /* dark halo under the outline keeps it visible on bright emission */
    double base_w = is_preview ? 1.5 : region_width(reg);
    double lw = base_w + (is_selected ? 1.0 : 0.0);
    int dash = is_preview ? LS_DASHED : reg->style.dash;
    apply_dash(cr, dash, base_w, 1.0);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.55);
    cairo_set_line_width(cr, lw + 2.0);
    cairo_stroke_preserve(cr);
    cairo_set_source_rgb(cr, r, g, b);
    cairo_set_line_width(cr, lw);
    cairo_stroke(cr);
    cairo_set_dash(cr, NULL, 0, 0.0);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    if (reg->type == REG_LINE && is_selected && !is_preview) {      /* drag handles */
        double ax, ay, bx, by, hx, hy;
        line_ends(reg, &ax, &ay, &bx, &by);
        for (int e = 0; e < 2; e++) {
            image_to_screen(f, e ? bx : ax, e ? by : ay, &hx, &hy);
            cairo_rectangle(cr, hx - 3.5, hy - 3.5, 7, 7);
            cairo_set_source_rgba(cr, 0, 0, 0, 0.6);
            cairo_fill_preserve(cr);
            cairo_set_source_rgb(cr, r, g, b);
            cairo_set_line_width(cr, 1.2);
            cairo_stroke(cr);
        }
    }

    if (!is_preview && reg->name[0]) {
        double lx = sx + 6.0, ly = sy - 6.0;
        if (reg->type == REG_ANNULUS && reg->ann_n > 0) {      /* label outside the rings */
            double R = reg->ann_r[reg->ann_n - 1] * scale * 0.72;
            lx = sx + R + 4.0; ly = sy - R - 4.0;
        }
        if (reg->type == REG_POLYGON && reg->poly_n > 0) {
            image_to_screen(f, reg->poly_x[0], reg->poly_y[0], &lx, &ly);
            lx += 6.0; ly -= 6.0;
        }
        if (reg->type == REG_LINE) {
            double ax, ay, bx, by;
            line_ends(reg, &ax, &ay, &bx, &by);
            image_to_screen(f, ax, ay, &lx, &ly);
            lx += 6.0; ly -= 4.0;
        }
        pango_layout_set_text(lay, reg->name, -1);
        cairo_set_source_rgba(cr, 0, 0, 0, 0.7);
        cairo_move_to(cr, lx + 1, ly - 15);
        pango_cairo_show_layout(cr, lay);
        cairo_set_source_rgb(cr, r, g, b);
        cairo_move_to(cr, lx, ly - 16);
        pango_cairo_show_layout(cr, lay);
    }
}

/* Restoring beam in the lower-left corner, exact for any CD matrix */
static void draw_beam(cairo_t *cr, Frame *f, int W, int H) {
    const FITSImage *im = &f->img;
    if (!gtk_check_button_get_active(GTK_CHECK_BUTTON(f->app->beam_check))) return;
    if (im->bmaj_arcsec <= 0.0 || im->bmin_arcsec <= 0.0 || !im->has_wcs) return;
    double det = im->cd11 * im->cd22 - im->cd12 * im->cd21;
    if (fabs(det) < 1e-30) return;

    double scale = view_scale(f);
    double pa = im->bpa_deg * (M_PI / 180.0);
    double a = 0.5 * im->bmaj_arcsec / 3600.0, b = 0.5 * im->bmin_arcsec / 3600.0;
    /* world offsets (east, north) of semi-major / semi-minor axes; PA east of north */
    double wu[2] = {a * sin(pa), a * cos(pa)};
    double wv[2] = {b * cos(pa), -b * sin(pa)};
    double pu[2] = {(im->cd22 * wu[0] - im->cd12 * wu[1]) / det, (-im->cd21 * wu[0] + im->cd11 * wu[1]) / det};
    double pv[2] = {(im->cd22 * wv[0] - im->cd12 * wv[1]) / det, (-im->cd21 * wv[0] + im->cd11 * wv[1]) / det};
    double su[2] = {pu[0] * scale, -pu[1] * scale};
    double sv[2] = {pv[0] * scale, -pv[1] * scale};
    double R = fmax(hypot(su[0], su[1]), hypot(sv[0], sv[1]));
    if (R < 1.0 || R > fmin(W, H) / 4.0) return;

    double pad = 6.0, box = 2.0 * R + 2.0 * pad;
    double bx = 12.0, by = H - 12.0 - box;
    cairo_set_source_rgba(cr, 0, 0, 0, 0.55);
    cairo_rectangle(cr, bx, by, box, box);
    cairo_fill(cr);

    cairo_save(cr);
    cairo_translate(cr, bx + box * 0.5, by + box * 0.5);
    cairo_matrix_t m;
    cairo_matrix_init(&m, su[0], su[1], sv[0], sv[1], 0.0, 0.0);
    cairo_transform(cr, &m);
    cairo_new_path(cr);
    cairo_arc(cr, 0, 0, 1.0, 0, 2 * M_PI);
    cairo_restore(cr);
    cairo_set_source_rgba(cr, 1, 1, 1, 0.30);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 1, 1, 1, 0.9);
    cairo_set_line_width(cr, 1.2);
    cairo_stroke(cr);
}

static void draw_pill(cairo_t *cr, PangoLayout *lay, const char *text, double x, double y, bool right_align,
                      double r, double g, double b) {
    int w, h;
    pango_layout_set_text(lay, text, -1);
    pango_layout_get_pixel_size(lay, &w, &h);
    if (right_align) x -= w + 16;
    cairo_set_source_rgba(cr, 0, 0, 0, 0.65);
    cairo_rectangle(cr, x, y, w + 16, h + 8);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, r, g, b);
    cairo_move_to(cr, x + 8, y + 4);
    pango_cairo_show_layout(cr, lay);
}

bool tiled(const AppState *app) { return app->tile && !app->blink_source && app->nframes > 1; }

static void draw_crosshair(cairo_t *cr, Frame *f) {
    AppState *app = f->app;
    if (!tiled(app) || !app->cross_valid || app->hover == f || !f->img.has_wcs) return;
    double px, py, sx, sy;
    if (!icrs_to_pix(&f->img, app->cross_ra, app->cross_dec, &px, &py)) return;
    image_to_screen(f, px, py, &sx, &sy);
    for (int pass = 0; pass < 2; pass++) {
        cairo_set_line_width(cr, pass ? 1.2 : 3.2);
        if (pass) cairo_set_source_rgb(cr, 1.0, 0.85, 0.2);
        else cairo_set_source_rgba(cr, 0, 0, 0, 0.6);
        cairo_new_path(cr);
        cairo_move_to(cr, sx - 12, sy); cairo_line_to(cr, sx - 3, sy);
        cairo_move_to(cr, sx + 3, sy);  cairo_line_to(cr, sx + 12, sy);
        cairo_move_to(cr, sx, sy - 12); cairo_line_to(cr, sx, sy - 3);
        cairo_move_to(cr, sx, sy + 3);  cairo_line_to(cr, sx, sy + 12);
        cairo_stroke(cr);
    }
}

void on_draw_canvas(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer user_data) {
    (void)area;
    Frame *f = user_data;
    AppState *app = f->app;

    cairo_set_source_rgb(cr, 0.08, 0.08, 0.09);
    cairo_paint(cr);

    PangoLayout *lay = make_layout(cr, "Sans 11");
    char label[320];
    char *bname = f->img.width > 0 ? image_display_name(&f->img) : NULL;
    snprintf(label, sizeof(label), "%d · %s", frame_number(app, f), bname ? bname : "empty");
    g_free(bname);

    if (!f->data || f->img.width <= 0) {
        cairo_set_source_rgb(cr, 0.7, 0.7, 0.75);
        const char *msg = f->img.width > 0 ? "Loading…"
                        : "Open a FITS image  (toolbar “Open…”, drop a file here, or pass files on the command line)";
        text_at(cr, lay, msg, width * 0.5, height * 0.5, 0.5, 0.5, NULL, NULL);
    } else {
        render_view(f, width, height);
        if (f->view_surface) {
            cairo_set_source_surface(cr, f->view_surface, 0, 0);
            cairo_paint(cr);
        }

        if (app->show_grid) draw_screen_grid(cr, f, width, height);
        draw_contours(cr, f, width, height);
        draw_vectors(cr, f, width, height);

        PangoLayout *mono = make_layout(cr, "Monospace Bold 10");
        for (int i = 0; i < f->num_regions; i++)
            draw_region_shape(cr, mono, f, &f->regions[i], i == f->selected_region, false);

        if (app->is_drawing && f == app->cur) {
            DS9Region prev;
            memset(&prev, 0, sizeof(prev));
            if (app->draw_mode == MODE_ANNULUS) {
                prev.type = REG_ANNULUS;
                prev.cx = app->draw_x0; prev.cy = app->draw_y0;
                annulus_set_equal(&prev, 0.0, hypot(app->draw_x1 - app->draw_x0, app->draw_y1 - app->draw_y0),
                                  app->ann_new_n > 0 ? app->ann_new_n : 10);
                draw_region_shape(cr, mono, f, &prev, false, true);
            } else if (app->draw_mode == MODE_LINE) {
                prev.type = REG_LINE;
                line_set_ends(&prev, app->draw_x0, app->draw_y0, app->draw_x1, app->draw_y1);
                draw_region_shape(cr, mono, f, &prev, false, true);
            } else if (app->draw_mode == MODE_CIRCLE) {
                prev.type = REG_CIRCLE;
                prev.cx = app->draw_x0; prev.cy = app->draw_y0;
                prev.r1 = hypot(app->draw_x1 - app->draw_x0, app->draw_y1 - app->draw_y0);
                draw_region_shape(cr, mono, f, &prev, false, true);
            } else if (app->draw_mode == MODE_ELLIPSE) {
                prev.type = REG_ELLIPSE;
                prev.cx = app->draw_x0; prev.cy = app->draw_y0;
                prev.r1 = fabs(app->draw_x1 - app->draw_x0);
                prev.r2 = fabs(app->draw_y1 - app->draw_y0);
                draw_region_shape(cr, mono, f, &prev, false, true);
            } else if (app->draw_mode == MODE_RECT) {
                prev.type = REG_RECT;
                prev.cx = 0.5 * (app->draw_x0 + app->draw_x1);
                prev.cy = 0.5 * (app->draw_y0 + app->draw_y1);
                prev.r1 = 0.5 * fabs(app->draw_x1 - app->draw_x0);
                prev.r2 = 0.5 * fabs(app->draw_y1 - app->draw_y0);
                draw_region_shape(cr, mono, f, &prev, false, true);
            } else if (app->draw_mode == MODE_POLYGON && app->temp_poly_n >= 1) {
                int n = app->temp_poly_n + 1;
                double *px = malloc((size_t)n * sizeof(double));
                double *py = malloc((size_t)n * sizeof(double));
                if (px && py) {
                    memcpy(px, app->temp_poly_x, (size_t)app->temp_poly_n * sizeof(double));
                    memcpy(py, app->temp_poly_y, (size_t)app->temp_poly_n * sizeof(double));
                    px[n - 1] = app->draw_x1;
                    py[n - 1] = app->draw_y1;
                    prev.type = REG_POLYGON;
                    prev.poly_x = px; prev.poly_y = py; prev.poly_n = n;
                    draw_region_shape(cr, mono, f, &prev, false, true);
                }
                free(px);
                free(py);
            }
        }
        g_object_unref(mono);

        catalogs_draw(cr, f, width, height);
        draw_beam(cr, f, width, height);
        draw_crosshair(cr, f);
        if (app->lp_mark && f == app->cur) {          /* position hovered in the line profile */
            double mx, my;
            image_to_screen(f, app->lp_mx, app->lp_my, &mx, &my);
            cairo_new_path(cr);
            cairo_arc(cr, mx, my, 5.0, 0, 2 * M_PI);
            cairo_set_source_rgba(cr, 0, 0, 0, 0.7);
            cairo_set_line_width(cr, 3.5);
            cairo_stroke_preserve(cr);
            cairo_set_source_rgb(cr, 0.95, 0.55, 0.1);
            cairo_set_line_width(cr, 1.8);
            cairo_stroke(cr);
        }

        if (f->img.nslices > 1 && f->want_slice != f->shown_slice) {
            char msg[64];
            snprintf(msg, sizeof(msg), "Loading channel %ld…", f->want_slice + 1);
            draw_pill(cr, lay, msg, width - 10, 10, true, 1, 0.85, 0.4);
        }
    }

    if (app->nframes > 1) {
        bool is_cur = (f == app->cur);
        draw_pill(cr, lay, label, 8, 8, false, is_cur ? 0.55 : 0.8, is_cur ? 0.8 : 0.8, is_cur ? 1.0 : 0.8);
        if (tiled(app) && is_cur) {
            cairo_set_source_rgb(cr, 0.35, 0.6, 1.0);
            cairo_set_line_width(cr, 3.0);
            cairo_rectangle(cr, 1.5, 1.5, width - 3, height - 3);
            cairo_stroke(cr);
        }
    }
    g_object_unref(lay);
}

/* Horizontal colour bar with "nice" linear ticks in data units (current frame) */
void on_draw_colorbar(GtkDrawingArea *area, cairo_t *cr, int W, int H, gpointer user_data) {
    AppState *app = user_data;
    Frame *f = app->cur;
    if (!f || !f->data) return;

    GdkRGBA fg;
    gtk_widget_get_color(GTK_WIDGET(area), &fg);
    PangoLayout *lay = make_layout(cr, "Sans 10");

    int uw = 0, uh = 0;
    pango_layout_set_text(lay, f->img.bunit, -1);
    pango_layout_get_pixel_size(lay, &uw, &uh);

    double x0 = 12, x1 = W - 20 - uw, bar_y = 3, bar_h = 12;
    double bw = x1 - x0;
    if (bw < 40) { g_object_unref(lay); return; }

    int nseg = (int)bw;
    cairo_surface_t *grad = cairo_image_surface_create(CAIRO_FORMAT_RGB24, nseg, 1);
    uint32_t *gp = (uint32_t *)cairo_image_surface_get_data(grad);
    for (int i = 0; i < nseg; i++) gp[i] = f->lut[(int)((double)i / (nseg - 1) * (LUT_SIZE - 1))];
    cairo_surface_mark_dirty(grad);
    cairo_save(cr);
    cairo_translate(cr, x0, bar_y);
    cairo_scale(cr, bw / nseg, bar_h);
    cairo_set_source_surface(cr, grad, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    cairo_rectangle(cr, 0, 0, nseg, 1);
    cairo_fill(cr);
    cairo_restore(cr);
    cairo_surface_destroy(grad);

    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.35);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, x0 + 0.5, bar_y + 0.5, bw - 1, bar_h - 1);
    cairo_stroke(cr);

    /* nice tick spacing */
    double lo = f->vmin, hi = f->vmax, span = hi - lo;
    double raw = span / 6.0;
    double mag = pow(10.0, floor(log10(raw)));
    double nrm = raw / mag;
    double step = (nrm < 1.5 ? 1 : nrm < 3.5 ? 2 : nrm < 7.5 ? 5 : 10) * mag;
    double last_right = -1e9;
    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.9);
    for (double v = ceil(lo / step) * step; v <= hi + 1e-9 * step; v += step) {
        double x = x0 + (v - lo) / span * bw;
        double vv = fabs(v) < step * 1e-6 ? 0.0 : v;
        char lbl[32];
        snprintf(lbl, sizeof(lbl), "%.4g", vv);
        int tw, th;
        pango_layout_set_text(lay, lbl, -1);
        pango_layout_get_pixel_size(lay, &tw, &th);
        double tx = fmax(0, fmin(x - tw * 0.5, W - uw - 14 - tw));
        cairo_move_to(cr, floor(x) + 0.5, bar_y + bar_h);
        cairo_line_to(cr, floor(x) + 0.5, bar_y + bar_h + 3);
        cairo_stroke(cr);
        if (tx > last_right + 8) {
            cairo_move_to(cr, tx, bar_y + bar_h + 3);
            pango_cairo_show_layout(cr, lay);
            last_right = tx + tw;
        }
    }
    pango_layout_set_text(lay, f->img.bunit, -1);
    cairo_move_to(cr, W - uw - 8, bar_y + bar_h * 0.5 - uh * 0.5);
    pango_cairo_show_layout(cr, lay);
    (void)H;
    g_object_unref(lay);
}

/* -------------------------------------------------------------------------
 * Canvas mouse, scroll & keyboard interaction (user_data = Frame*)
 * ------------------------------------------------------------------------- */
void cancel_drawing(AppState *app) {
    app->is_drawing = false;
    app->temp_poly_n = 0;
    if (app->cur) gtk_widget_queue_draw(app->cur->area);
}

static void finalize_temp_polygon(AppState *app) {
    if (app->temp_poly_n >= 3) {
        DS9Region reg;
        memset(&reg, 0, sizeof(reg));
        reg.type = REG_POLYGON;
        reg.role = ROLE_SOURCE;
        reg.style = app->reg_new_style;
        reg.poly_n = app->temp_poly_n;
        reg.poly_x = malloc((size_t)reg.poly_n * sizeof(double));
        reg.poly_y = malloc((size_t)reg.poly_n * sizeof(double));
        if (reg.poly_x && reg.poly_y) {
            memcpy(reg.poly_x, app->temp_poly_x, (size_t)reg.poly_n * sizeof(double));
            memcpy(reg.poly_y, app->temp_poly_y, (size_t)reg.poly_n * sizeof(double));
            add_region(app->cur, reg);
        } else {
            free(reg.poly_x);
            free(reg.poly_y);
        }
    }
    cancel_drawing(app);
}

static int hit_test_region(Frame *f, double fx, double fy) {
    double tol = 6.0 / fmax(1e-9, view_scale(f));        /* lines: 6 screen pixels */
    for (int i = f->num_regions - 1; i >= 0; i--) {     /* lines first: they sit on top of areas */
        DS9Region *r = &f->regions[i];
        if (r->type != REG_LINE) continue;
        double ax, ay, bx, by;
        line_ends(r, &ax, &ay, &bx, &by);
        if (seg_dist(fx, fy, ax, ay, bx, by, NULL) <= tol) return i;
    }
    for (int i = f->num_regions - 1; i >= 0; i--) {
        region_prepare(&f->regions[i]);
        if (point_in_region(&f->regions[i], fx, fy)) return i;
    }
    return -1;
}

/* End of the selected line under (fx, fy): 0 start, 1 end, -1 none */
static int line_end_hit(Frame *f, int idx, double fx, double fy) {
    if (idx < 0 || idx >= f->num_regions || f->regions[idx].type != REG_LINE) return -1;
    double tol = 7.0 / fmax(1e-9, view_scale(f)), ax, ay, bx, by;
    line_ends(&f->regions[idx], &ax, &ay, &bx, &by);
    double d0 = hypot(fx - ax, fy - ay), d1 = hypot(fx - bx, fy - by);
    if (d1 <= tol && d1 <= d0) return 1;
    if (d0 <= tol) return 0;
    return -1;
}

void translate_region(DS9Region *reg, double dx, double dy) {
    reg->cx += dx;
    reg->cy += dy;
    for (int i = 0; i < reg->poly_n; i++) {
        reg->poly_x[i] += dx;
        reg->poly_y[i] += dy;
    }
}

void on_canvas_motion(GtkEventControllerMotion *ctrl, double x, double y, gpointer user_data) {
    (void)ctrl;
    Frame *f = user_data;
    AppState *app = f->app;
    bool gesture = app->is_panning || app->is_scaling || app->is_moving || app->is_drawing;
    if (gesture && f != app->cur) return;   /* drag continues on the frame it started in */
    app->hover = f;
    app->mouse_x = x;
    app->mouse_y = y;
    if (!f->data) { update_status(app); return; }

    if (app->is_panning) {
        f->view_pan_x = app->pan_orig_x + (x - app->pan_start_x);
        f->view_pan_y = app->pan_orig_y + (y - app->pan_start_y);
        gtk_widget_queue_draw(f->area);
        sync_views_from(app, f);
    }

    if (app->is_scaling) {
        double orig_span = app->scale_orig_max - app->scale_orig_min;
        double width = gtk_widget_get_width(f->area);
        if (orig_span > 0.0 && width > 0.0) {
            double center = 0.5 * (app->scale_orig_min + app->scale_orig_max);
            /* full window width shifts the level by half the range (at sensitivity 1) */
            double cs = app->contrast_sens > 0 ? app->contrast_sens : 1.0;
            double shift = 0.25 * cs * (x - app->scale_start_x) * orig_span / width;
            double span = orig_span * exp(cs * (app->scale_start_y - y) / 600.);
            set_visual_contrast_range(f, center + shift - 0.5 * span, center + shift + 0.5 * span);
        }
    }

    double fx = 0, fy = 0;
    screen_to_image(f, x, y, &fx, &fy);

    if (app->is_moving && f->selected_region >= 0) {
        DS9Region *mr = &f->regions[f->selected_region];
        if (mr->type == REG_LINE && app->move_end >= 0) {
            double ax, ay, bx, by;
            line_ends(mr, &ax, &ay, &bx, &by);
            if (app->move_end == 0) { ax = fx; ay = fy; } else { bx = fx; by = fy; }
            if (hypot(bx - ax, by - ay) >= 0.5) line_set_ends(mr, ax, ay, bx, by);
        } else {
            translate_region(mr, fx - app->move_last_x, fy - app->move_last_y);
        }
        region_prepare(mr);
        app->move_last_x = fx;
        app->move_last_y = fy;
        app->move_dirty = true;
        if (mr->type == REG_LINE) { lprof_refresh(app); update_region_details(app); }
        gtk_widget_queue_draw(f->area);
    }

    /* cross-frame cursor */
    double ra, dec;
    bool had = app->cross_valid;
    app->cross_valid = f->img.has_wcs && pix_to_icrs(&f->img, fx, fy, &ra, &dec);
    if (app->cross_valid) { app->cross_ra = ra; app->cross_dec = dec; }
    if (tiled(app) && (app->cross_valid || had))
        for (int i = 0; i < app->nframes; i++) {
            Frame *g = &app->frames[app->order[i]];
            if (g != f) gtk_widget_queue_draw(g->area);
        }

    update_status(app);

    if (app->is_drawing) {
        app->draw_x1 = fx;
        app->draw_y1 = fy;
        gtk_widget_queue_draw(f->area);
    }
}

void on_canvas_leave(GtkEventControllerMotion *ctrl, gpointer user_data) {
    (void)ctrl;
    Frame *f = user_data;
    AppState *app = f->app;
    if (app->hover == f) app->hover = NULL;
    if (app->cross_valid) {
        app->cross_valid = false;
        if (tiled(app)) redraw_frames(app);
    }
    update_status(app);
}

void on_canvas_pressed(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data) {
    Frame *f = user_data;
    AppState *app = f->app;
    if (f != app->cur) set_current_frame(app, f);
    gtk_widget_grab_focus(f->area);
    if (!f->data) return;

    guint btn = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
    double fx = 0, fy = 0;
    screen_to_image(f, x, y, &fx, &fy);

    if (btn == 3 && app->draw_mode != MODE_POLYGON) {
        app->is_scaling = true;
        app->scale_start_x = x;
        app->scale_start_y = y;
        app->scale_orig_min = f->vmin;
        app->scale_orig_max = f->vmax;
        return;
    }

    if (app->draw_mode == MODE_NAVIGATE || btn == 2) {
        if (btn == 1 && app->draw_mode == MODE_NAVIGATE) {
            int end = line_end_hit(f, f->selected_region, fx, fy);
            int hit = end >= 0 ? f->selected_region : hit_test_region(f, fx, fy);
            if (hit >= 0 && n_press >= 2) {           /* double-click: line profile, or exact centre / size */
                select_region(f, hit);
                app->is_moving = false;
                if (f->regions[hit].type == REG_LINE) open_line_profile(app);
                else open_region_dialog(app);
                return;
            }
            if (hit >= 0) {
                select_region(f, hit);
                regions_checkpoint(f);          /* dropped on release if nothing moved */
                app->move_end = end;
                app->is_moving = true;
                app->move_dirty = false;
                app->move_last_x = fx;
                app->move_last_y = fy;
                return;
            }
        }
        if (btn == 1 || btn == 2) {
            app->is_panning = true;
            app->pan_start_x = x;
            app->pan_start_y = y;
            app->pan_orig_x = f->view_pan_x;
            app->pan_orig_y = f->view_pan_y;
        }
        return;
    }

    if (app->draw_mode == MODE_POLYGON) {
        if (btn == 1) {
            if (n_press >= 2 && app->temp_poly_n >= 3) {
                finalize_temp_polygon(app);
                return;
            }
            if (app->temp_poly_n >= app->temp_poly_cap) {
                int nc = app->temp_poly_cap == 0 ? 16 : app->temp_poly_cap * 2;
                double *nx = realloc(app->temp_poly_x, (size_t)nc * sizeof(double));
                if (!nx) return;
                app->temp_poly_x = nx;
                double *ny = realloc(app->temp_poly_y, (size_t)nc * sizeof(double));
                if (!ny) return;
                app->temp_poly_y = ny;
                app->temp_poly_cap = nc;
            }
            app->temp_poly_x[app->temp_poly_n] = fx;
            app->temp_poly_y[app->temp_poly_n] = fy;
            app->temp_poly_n++;
            app->is_drawing = true;
            app->draw_x1 = fx;
            app->draw_y1 = fy;
            gtk_widget_queue_draw(f->area);
        } else if (btn == 3 && app->temp_poly_n >= 3) {
            finalize_temp_polygon(app);
        }
        return;
    }

    if (btn == 1) {
        app->is_drawing = true;
        app->draw_x0 = app->draw_x1 = fx;
        app->draw_y0 = app->draw_y1 = fy;
    }
}

void on_canvas_released(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data) {
    (void)n_press;
    Frame *f = user_data;
    AppState *app = f->app;
    if (f != app->cur) return;
    guint btn = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));

    if (app->is_scaling) { app->is_scaling = false; return; }
    if (app->is_panning) {
        app->is_panning = false;
        /* a click without dragging on a catalog marker: show the source */
        if (btn == 1 && app->draw_mode == MODE_NAVIGATE && f->ncats > 0 &&
            hypot(x - app->pan_start_x, y - app->pan_start_y) < 4.0) {
            int k;
            long r;
            if (catalogs_hit(f, x, y, &k, &r)) catwin_select(app, f, k, r);
        }
        return;
    }
    if (app->is_moving) {
        app->is_moving = false;
        if (app->move_dirty) recalc_fluxes(f);
        else regions_checkpoint_drop(f);
        return;
    }
    if (!app->is_drawing || app->draw_mode == MODE_POLYGON || btn != 1) return;

    double fx = 0, fy = 0;
    screen_to_image(f, x, y, &fx, &fy);
    app->is_drawing = false;

    DS9Region reg;
    memset(&reg, 0, sizeof(reg));
    reg.role = ROLE_SOURCE;
    reg.style = app->reg_new_style;

    if (app->draw_mode == MODE_LINE) {
        if (hypot(fx - app->draw_x0, fy - app->draw_y0) >= 1.0) {
            reg.type = REG_LINE;
            line_set_ends(&reg, app->draw_x0, app->draw_y0, fx, fy);
            add_region(f, reg);
        }
    } else if (app->draw_mode == MODE_ANNULUS) {
        double r = hypot(fx - app->draw_x0, fy - app->draw_y0);
        if (r >= 1.0) {
            reg.type = REG_ANNULUS;
            reg.cx = app->draw_x0; reg.cy = app->draw_y0;
            annulus_set_equal(&reg, 0.0, r, app->ann_new_n > 0 ? app->ann_new_n : 10);
            add_region(f, reg);
        }
    } else if (app->draw_mode == MODE_CIRCLE) {
        double r = hypot(fx - app->draw_x0, fy - app->draw_y0);
        if (r >= 1.0) {
            reg.type = REG_CIRCLE;
            reg.cx = app->draw_x0; reg.cy = app->draw_y0; reg.r1 = r;
            add_region(f, reg);
        }
    } else if (app->draw_mode == MODE_ELLIPSE) {
        double rx = fabs(fx - app->draw_x0), ry = fabs(fy - app->draw_y0);
        if (rx >= 1.0 && ry >= 1.0) {
            reg.type = REG_ELLIPSE;
            reg.cx = app->draw_x0; reg.cy = app->draw_y0; reg.r1 = rx; reg.r2 = ry;
            add_region(f, reg);
        }
    } else if (app->draw_mode == MODE_RECT) {
        double rx = 0.5 * fabs(fx - app->draw_x0), ry = 0.5 * fabs(fy - app->draw_y0);
        if (rx >= 1.0 && ry >= 1.0) {
            reg.type = REG_RECT;
            reg.cx = 0.5 * (app->draw_x0 + fx); reg.cy = 0.5 * (app->draw_y0 + fy);
            reg.r1 = rx; reg.r2 = ry;
            add_region(f, reg);
        }
    }
    gtk_widget_queue_draw(f->area);
}

void on_pinch_begin(GtkGesture *g, GdkEventSequence *seq, gpointer user_data) {
    (void)g; (void)seq;
    Frame *f = user_data;
    f->app->pinch_zoom0 = f->view_zoom;
    if (f != f->app->cur) set_current_frame(f->app, f);
}

void on_pinch_scale(GtkGestureZoom *g, double scale, gpointer user_data) {
    Frame *f = user_data;
    AppState *app = f->app;
    if (!f->data || app->pinch_zoom0 <= 0) return;
    double cx, cy;
    if (!gtk_gesture_get_bounding_box_center(GTK_GESTURE(g), &cx, &cy)) {
        int W, H;
        frame_dims(f, &W, &H);
        cx = W * 0.5; cy = H * 0.5;
    }
    double zs = app->zoom_sens > 0 ? app->zoom_sens : 1.0;
    zoom_to(f, app->pinch_zoom0 * pow(scale, zs), cx, cy);
}

gboolean on_canvas_scroll(GtkEventControllerScroll *ctrl, double dx, double dy, gpointer user_data) {
    (void)dx;
    Frame *f = user_data;
    AppState *app = f->app;
    if (!f->data) return FALSE;
    if (f != app->cur) set_current_frame(app, f);
    /* Mouse wheels send ±1 per notch; trackpads / Magic Mouse send pixels:
     * treat ~25 px as one notch, and cap single events */
    if (gtk_event_controller_scroll_get_unit(ctrl) == GDK_SCROLL_UNIT_SURFACE) dy /= 25.0;
    dy = fmax(-2.0, fmin(2.0, dy));
    double zs = app->zoom_sens > 0 ? app->zoom_sens : 1.0;
    double factor = exp(-0.07 * zs * dy);   /* ≈7 % per notch at sensitivity 1 */
    int W, H;
    frame_dims(f, &W, &H);
    double sx = app->hover == f ? app->mouse_x : W * 0.5;
    double sy = app->hover == f ? app->mouse_y : H * 0.5;
    zoom_to(f, f->view_zoom * factor, sx, sy);
    return TRUE;
}

void zoom_center(Frame *f, double new_zoom) {
    int W, H;
    frame_dims(f, &W, &H);
    zoom_to(f, new_zoom, W * 0.5, H * 0.5);
}

void zoom_fit(Frame *f) {
    f->view_zoom = 1.0;
    f->view_pan_x = f->view_pan_y = 0.0;
    update_zoom_label(f->app);
    gtk_widget_queue_draw(f->area);
    sync_views_from(f->app, f);
}

void zoom_one_to_one(Frame *f) {
    if (f->img.width <= 0) return;
    int W, H;
    frame_dims(f, &W, &H);
    zoom_center(f, 1.0 / base_scale_for(f, W, H));
}

void step_slice(AppState *app, long delta) {
    Frame *f = app->cur;
    if (!f || f->img.nslices <= 1) return;
    long cur = f->want_slice >= 0 ? f->want_slice : 0;
    long next = cur + delta;
    if (next < 0) next = 0;
    if (next >= f->img.nslices) next = f->img.nslices - 1;
    gtk_adjustment_set_value(app->slice_adj, (double)next + 1.0);
}

static void cycle_frame(AppState *app, int dir) {
    if (app->nframes < 2) return;
    int pos = frame_number(app, app->cur) - 1;
    pos = (pos + dir + app->nframes) % app->nframes;
    set_current_frame(app, &app->frames[app->order[pos]]);
}

gboolean on_canvas_key(GtkEventControllerKey *ctrl, guint keyval, guint keycode,
                       GdkModifierType state, gpointer user_data) {
    (void)ctrl; (void)keycode; (void)state;
    Frame *f = user_data;
    AppState *app = f->app;
    Frame *c = app->cur;
    switch (keyval) {
    case GDK_KEY_Right: case GDK_KEY_Page_Up: case GDK_KEY_period:
        step_slice(app, +1); return TRUE;
    case GDK_KEY_Left: case GDK_KEY_Page_Down: case GDK_KEY_comma:
        step_slice(app, -1); return TRUE;
    case GDK_KEY_Up: step_slice(app, +10); return TRUE;
    case GDK_KEY_Down: step_slice(app, -10); return TRUE;
    case GDK_KEY_Tab: cycle_frame(app, +1); return TRUE;
    case GDK_KEY_ISO_Left_Tab: cycle_frame(app, -1); return TRUE;
    case GDK_KEY_space:
        if (c->img.nslices > 1)
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->play_btn),
                                         !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(app->play_btn)));
        return TRUE;
    case GDK_KEY_f: zoom_fit(c); return TRUE;
    case GDK_KEY_1: zoom_one_to_one(c); return TRUE;
    case GDK_KEY_plus: case GDK_KEY_equal: case GDK_KEY_KP_Add:
        zoom_center(c, c->view_zoom * 1.25); return TRUE;
    case GDK_KEY_minus: case GDK_KEY_KP_Subtract:
        zoom_center(c, c->view_zoom / 1.25); return TRUE;
    case GDK_KEY_c:
        gtk_check_button_set_active(GTK_CHECK_BUTTON(app->cont_check), !c->cont_on); return TRUE;
    case GDK_KEY_g:
        gtk_check_button_set_active(GTK_CHECK_BUTTON(app->grid_check), !app->show_grid); return TRUE;
    case GDK_KEY_v:
        if (c->vec && c->vec->ang) gtk_check_button_set_active(GTK_CHECK_BUTTON(app->vec_check), !c->vec->on);
        return TRUE;
    case GDK_KEY_Escape: cancel_drawing(app); return TRUE;
    case GDK_KEY_Delete: case GDK_KEY_BackSpace: delete_selected_region(c); return TRUE;
    default: return FALSE;
    }
}

void on_canvas_resize(GtkDrawingArea *area, int w, int h, gpointer user_data) {
    (void)area;
    Frame *f = user_data;
    AppState *app = f->app;
    if (w > 0 && h > 0) { app->fallback_w = w; app->fallback_h = h; }
    if (f == app->cur) update_zoom_label(app);
    if (app->lock_wcs && frame_loaded(app->cur)) {
        if (f == app->cur) sync_views_from(app, f);
        else sync_frame_from(f, app->cur);
    }
}

gboolean on_canvas_drop(GtkDropTarget *t, const GValue *value, double x, double y, gpointer user_data) {
    (void)t; (void)x; (void)y;
    Frame *f = user_data;
    if (!G_VALUE_HOLDS(value, G_TYPE_FILE)) return FALSE;
    char *path = g_file_get_path(g_value_get_object(value));
    if (!path) return FALSE;
    if (g_str_has_suffix(path, ".brewer")) { session_open(f->app, path); g_free(path); return TRUE; }
    set_current_frame(f->app, f);
    open_fits_into(f, path);
    g_free(path);
    return TRUE;
}

