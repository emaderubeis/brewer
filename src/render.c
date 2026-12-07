/* render.c — Screen <-> image transforms and the viewport renderer. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * Screen <-> FITS pixel transforms (per frame)
 * ------------------------------------------------------------------------- */
void frame_dims(const Frame *f, int *W, int *H) {
    int w = gtk_widget_get_width(f->area), h = gtk_widget_get_height(f->area);
    if (w <= 0 || h <= 0) { w = f->app->fallback_w; h = f->app->fallback_h; } /* hidden frame */
    if (w <= 0) w = 800;
    if (h <= 0) h = 600;
    *W = w;
    *H = h;
}

double base_scale_for(const Frame *f, double W, double H) {
    return fmin(W / f->img.width, H / f->img.height) * 0.95;
}

double view_scale(const Frame *f) {
    int W, H;
    frame_dims(f, &W, &H);
    return base_scale_for(f, W, H) * f->view_zoom;
}

void image_to_screen(const Frame *f, double fx, double fy, double *sx, double *sy) {
    int W, H;
    frame_dims(f, &W, &H);
    double scale = base_scale_for(f, W, H) * f->view_zoom;
    *sx = W * 0.5 + f->view_pan_x + (fx - (f->img.width - 1) * 0.5) * scale;
    *sy = H * 0.5 + f->view_pan_y - (fy - (f->img.height - 1) * 0.5) * scale;
}

void screen_to_image(const Frame *f, double sx, double sy, double *fx, double *fy) {
    int W, H;
    frame_dims(f, &W, &H);
    double scale = base_scale_for(f, W, H) * f->view_zoom;
    *fx = (sx - W * 0.5 - f->view_pan_x) / scale + (f->img.width - 1) * 0.5;
    *fy = -(sy - H * 0.5 - f->view_pan_y) / scale + (f->img.height - 1) * 0.5;
}

/* Make frame g show the same sky position at its centre, at the same angular
 * scale (arcsec per screen pixel), as frame f. Without WCS on both: pixel match. */
void sync_frame_from(Frame *g, Frame *f) {
    if (g == f || !frame_loaded(g) || !frame_loaded(f)) return;
    int Wf, Hf, Wg, Hg;
    frame_dims(f, &Wf, &Hf);
    frame_dims(g, &Wg, &Hg);
    double sf = view_scale(f);
    double fx, fy, gx, gy, sg, ra, dec;
    screen_to_image(f, Wf * 0.5, Hf * 0.5, &fx, &fy);
    if (f->img.has_wcs && g->img.has_wcs && pix_to_icrs(&f->img, fx, fy, &ra, &dec) &&
        icrs_to_pix(&g->img, ra, dec, &gx, &gy)) {
        sg = sf * pixel_scale_arcsec(&g->img) / pixel_scale_arcsec(&f->img);
    } else {
        gx = fx; gy = fy; sg = sf;
    }
    double base = base_scale_for(g, Wg, Hg);
    if (base <= 0.0) return;
    g->view_zoom = sg / base;
    g->view_pan_x = -(gx - (g->img.width - 1) * 0.5) * sg;
    g->view_pan_y = (gy - (g->img.height - 1) * 0.5) * sg;
    gtk_widget_queue_draw(g->area);
}

void sync_views_from(AppState *app, Frame *f) {
    if (!app->lock_wcs || !frame_loaded(f)) return;
    for (int i = 0; i < app->nframes; i++) sync_frame_from(&app->frames[app->order[i]], f);
}

/* Zoom to a new factor keeping the image point under (sx, sy) fixed */
void zoom_to(Frame *f, double new_zoom, double sx, double sy) {
    if (f->img.width <= 0) return;
    int W, H;
    frame_dims(f, &W, &H);
    double base = base_scale_for(f, W, H);
    double max_zoom = fmax(50.0, 64.0 / base);
    new_zoom = fmax(0.05, fmin(max_zoom, new_zoom));
    double fx, fy;
    screen_to_image(f, sx, sy, &fx, &fy);
    f->view_zoom = new_zoom;
    double ns = base * new_zoom;
    f->view_pan_x = sx - W * 0.5 - (fx - (f->img.width - 1) * 0.5) * ns;
    f->view_pan_y = sy - H * 0.5 + (fy - (f->img.height - 1) * 0.5) * ns;
    update_zoom_label(f->app);
    gtk_widget_queue_draw(f->area);
    sync_views_from(f->app, f);
    update_status(f->app);
}

/* -------------------------------------------------------------------------
 * Viewport renderer: cost ~ window pixels, independent of image size
 * ------------------------------------------------------------------------- */
void render_view(Frame *f, int W, int H) {
    int sf = gtk_widget_get_scale_factor(f->area);
    if (sf < 1) sf = 1;
    int dw = W * sf, dh = H * sf;
    if (dw <= 0 || dh <= 0) return;

    RenderKey key;
    memset(&key, 0, sizeof(key));
    key.data = f->data;
    key.zoom = f->view_zoom;
    key.pan_x = f->view_pan_x;
    key.pan_y = f->view_pan_y;
    key.vmin = f->vmin;
    key.vmax = f->vmax;
    key.w = W; key.h = H; key.sf = sf;
    key.lut_gen = f->lut_gen;
    RgbPrep rp;
    bool rgb = f->img.is_rgb && rgb_prepare(f, &rp);
    if (rgb)
        for (int c = 0; c < 3; c++) { key.rd[c] = rp.d[c]; key.rlo[c] = rp.lo[c]; key.rhi[c] = rp.hi[c]; key.rst[c] = rp.st[c]; }
    if (f->view_surface && memcmp(&key, &f->render_key, sizeof(key)) == 0) return;

    if (!f->view_surface || f->vs_w != dw || f->vs_h != dh) {
        if (f->view_surface) cairo_surface_destroy(f->view_surface);
        f->view_surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, dw, dh);
        cairo_surface_set_device_scale(f->view_surface, sf, sf);
        f->vs_w = dw;
        f->vs_h = dh;
        free(f->col_idx);
        f->col_idx = malloc((size_t)dw * sizeof(long));
        if (!f->col_idx) return;
    }

    cairo_surface_flush(f->view_surface);
    uint32_t *pix = (uint32_t *)cairo_image_surface_get_data(f->view_surface);
    int stride = cairo_image_surface_get_stride(f->view_surface) / 4;

    const long w = f->img.width, h = f->img.height;
    const double scale = base_scale_for(f, W, H) * f->view_zoom;
    const double cx = W * 0.5 + f->view_pan_x;
    const double cy = H * 0.5 + f->view_pan_y;
    long *col = f->col_idx;

    for (int x = 0; x < dw; x++) {
        double fx = (((x + 0.5) / sf) - cx) / scale + (w - 1) * 0.5;
        long ix = (long)floor(fx + 0.5);
        col[x] = (ix >= 0 && ix < w) ? ix : -1;
    }

    const double lo = f->vmin;
    const double k = (LUT_SIZE - 1) / (f->vmax - f->vmin);
    const uint32_t *lut = f->lut;
    const float *data = f->data;

#pragma omp parallel for schedule(static) if ((long)dw * dh > 100000)
    for (int y = 0; y < dh; y++) {
        uint32_t *row = pix + (size_t)y * stride;
        double fy = -(((y + 0.5) / sf) - cy) / scale + (h - 1) * 0.5;
        long iy = (long)floor(fy + 0.5);
        if (iy < 0 || iy >= h) {
            for (int x = 0; x < dw; x++) row[x] = COLOR_BG;
            continue;
        }
        if (rgb) {
            size_t off = (size_t)iy * (size_t)w;
            for (int x = 0; x < dw; x++) {
                long ix = col[x];
                if (ix < 0) { row[x] = COLOR_BG; continue; }
                double v[3];
                for (int c = 0; c < 3; c++) v[c] = rp.d[c] ? rp.d[c][off + ix] : NAN;
                bool ok;
                uint32_t col_rgb = rgb_color(&rp, v, &ok);
                row[x] = ok ? col_rgb : COLOR_NAN;
            }
            continue;
        }
        const float *src = data + (size_t)iy * (size_t)w;
        for (int x = 0; x < dw; x++) {
            long ix = col[x];
            if (ix < 0) { row[x] = COLOR_BG; continue; }
            float v = src[ix];
            if (v != v) { row[x] = COLOR_NAN; continue; }
            double t = (v - lo) * k;
            int li = t <= 0.0 ? 0 : (t >= LUT_SIZE - 1 ? LUT_SIZE - 1 : (int)t);
            row[x] = lut[li];
        }
    }
    cairo_surface_mark_dirty(f->view_surface);
    f->render_key = key;
}

