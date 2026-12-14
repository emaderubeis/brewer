/* export.c — Publication figures (PDF/PNG). */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * Publication figure export (PDF vector / PNG raster)
 *
 * Exports the current frame's visible area (snapped to whole pixels) with its
 * colour scale and contour settings: white page, WCS axes with sexagesimal
 * (or galactic / pixel) ticks, vertical colour bar, restoring beam, regions,
 * optional coordinate grid and channel label. All geometry is laid out in
 * points; PNG is the same drawing scaled by dpi/72.
 * ------------------------------------------------------------------------- */
#define MAX_TICKS 48
#define PDF_MAX_IMAGE_PX 3000      /* embedded-image cap for PDF (block-averaged above this) */
#define PNG_MAX_PX 20000

enum { TK_RA = 0, TK_DEC, TK_DEG, TK_PIX };

typedef struct { double rel[MAX_TICKS], abs[MAX_TICKS]; int n; double step; } TickVals;
typedef struct { double pos[MAX_TICKS]; char lbl[MAX_TICKS][112]; int n; } TickSet;
typedef struct { double ox, oy, s; } PageXf;   /* page X = ox + fx*s ; Y = oy - fy*s */

static double wrap180(double d) { return fmod(fmod(d + 180.0, 360.0) + 360.0, 360.0) - 180.0; }

double nice_125(double target) {
    if (!(target > 0)) return 1.0;
    double mag = pow(10.0, floor(log10(target)));
    double n = target / mag;
    return (n <= 1.0 ? 1 : n <= 2.0 ? 2 : n <= 5.0 ? 5 : 10) * mag;
}

static double choose_step(double span, int kind) {
    static const double ra_s[] = {0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 20, 30, 60, 120, 300,
                                  600, 900, 1200, 1800, 3600, 7200, 10800, 21600};
    static const double arcs[] = {0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 20, 30, 60, 120, 300,
                                  600, 900, 1200, 1800, 3600, 7200, 18000, 36000, 72000, 180000};
    double target = span / 6.0;
    if (kind == TK_RA) {
        for (size_t i = 0; i < G_N_ELEMENTS(ra_s); i++)
            if (ra_s[i] / 240.0 >= target) return ra_s[i] / 240.0;   /* 1 deg = 240 s of time */
        return 90.0;
    }
    if (kind == TK_DEC) {
        for (size_t i = 0; i < G_N_ELEMENTS(arcs); i++)
            if (arcs[i] / 3600.0 >= target) return arcs[i] / 3600.0;
        return 90.0;
    }
    if (kind == TK_DEG && target > 10.0) {           /* wide fields in degrees: 15°, 30°, 45°, … */
        static const double deg[] = {15, 30, 45, 60, 90};
        for (size_t i = 0; i < G_N_ELEMENTS(deg); i++)
            if (deg[i] >= target) return deg[i];
        return 90.0;
    }
    return nice_125(target);
}

/* Value of coordinate `which` (0 = lon/x, 1 = lat/y) at a pixel; lon relative to ref. NaN on failure. */
static double coord_value(const FITSImage *im, int kind, int which, double ref, double px, double py) {
    if (kind == TK_PIX) return which == 0 ? px + 1.0 : py + 1.0;   /* 1-based like ds9 */
    double lon, lat;
    if (!pix_to_world(im, px, py, &lon, &lat)) return NAN;
    return which == 0 ? wrap180(lon - ref) : lat;
}

static void fmt_tick(int kind, double v, double step, char *buf, size_t n) {
    if (kind == TK_RA) {
        double step_s = step * 240.0;
        int dec = step_s >= 1.0 - 1e-9 ? 0 : step_s >= 0.1 - 1e-12 ? 1 : 2;
        long long sc = dec == 0 ? 1 : dec == 1 ? 10 : 100;
        double secs = fmod(fmod(v, 360.0) + 360.0, 360.0) * 240.0;
        long long u = llround(secs * sc) % (86400LL * sc);
        long long h = u / (3600 * sc), m = (u / (60 * sc)) % 60, su = u % (60 * sc);
        if (step_s >= 3600 - 1e-9) snprintf(buf, n, "%lld<sup>h</sup>", h);
        else if (step_s >= 60 - 1e-9) snprintf(buf, n, "%lld<sup>h</sup>%02lld<sup>m</sup>", h, m);
        else if (dec == 0) snprintf(buf, n, "%lld<sup>h</sup>%02lld<sup>m</sup>%02lld<sup>s</sup>", h, m, su);
        else snprintf(buf, n, "%lld<sup>h</sup>%02lld<sup>m</sup>%02lld<sup>s</sup>.%0*lld", h, m, su / sc, dec, su % sc);
    } else if (kind == TK_DEC) {
        double step_as = step * 3600.0;
        int dec = step_as >= 1.0 - 1e-9 ? 0 : step_as >= 0.1 - 1e-12 ? 1 : 2;
        long long sc = dec == 0 ? 1 : dec == 1 ? 10 : 100;
        const char *sign = v < 0 ? "−" : "+";
        long long u = llround(fabs(v) * 3600.0 * sc);
        long long d = u / (3600 * sc), m = (u / (60 * sc)) % 60, su = u % (60 * sc);
        if (u == 0) sign = "";
        if (step_as >= 3600 - 1e-9) snprintf(buf, n, "%s%lld°", sign, d);
        else if (step_as >= 60 - 1e-9) snprintf(buf, n, "%s%lld°%02lld′", sign, d, m);
        else if (dec == 0) snprintf(buf, n, "%s%lld°%02lld′%02lld″", sign, d, m, su);
        else snprintf(buf, n, "%s%lld°%02lld′%02lld″.%0*lld", sign, d, m, su / sc, dec, su % sc);
    } else {
        int dec = step >= 1.0 ? 0 : (int)ceil(-log10(step) - 1e-9);
        if (dec > 6) dec = 6;
        double vv = fabs(v) < step * 1e-6 ? 0.0 : v;
        char num[64];
        snprintf(num, sizeof(num), "%.*f", dec, vv);
        snprintf(buf, n, "%s%s%s", num[0] == '-' ? "−" : "", num[0] == '-' ? num + 1 : num,
                 kind == TK_DEG ? "°" : "");
    }
}

/* Tick values covering the coordinate range seen along the crop boundary */
static void tick_values(const FITSImage *im, int kind, int which, double ref,
                        double cx0, double cx1, double cy0, double cy1, TickVals *tv) {
    double mn = INFINITY, mx = -INFINITY;
    const int N = 200;
    for (int e = 0; e < 4; e++)
        for (int i = 0; i <= N; i++) {
            double t = (double)i / N, px, py;
            if (e == 0) { px = cx0 + (cx1 - cx0) * t; py = cy0; }
            else if (e == 1) { px = cx0 + (cx1 - cx0) * t; py = cy1; }
            else if (e == 2) { px = cx0; py = cy0 + (cy1 - cy0) * t; }
            else { px = cx1; py = cy0 + (cy1 - cy0) * t; }
            double v = coord_value(im, kind, which, ref, px, py);
            if (isfinite(v)) { mn = fmin(mn, v); mx = fmax(mx, v); }
        }
    /* the interior too: all-sky projections leave the edges outside the sky, a pole can be inside */
    for (int j = 1; j < 40; j++)
        for (int i = 1; i < 40; i++) {
            double v = coord_value(im, kind, which, ref, cx0 + (cx1 - cx0) * i / 40.0, cy0 + (cy1 - cy0) * j / 40.0);
            if (isfinite(v)) { mn = fmin(mn, v); mx = fmax(mx, v); }
        }
    tv->n = 0;
    if (!(mx > mn)) return;
    double step = choose_step(mx - mn, kind);
    tv->step = step;
    bool lon = which == 0 && kind != TK_PIX;
    double base = lon ? ref : 0.0;
    for (double k = ceil((base + mn) / step - 1e-9); k * step <= base + mx + 1e-12 && tv->n < MAX_TICKS; k += 1.0) {
        double a = k * step;
        tv->abs[tv->n] = lon ? fmod(fmod(a, 360.0) + 360.0, 360.0) : a;   /* longitudes in 0 … 360 */
        tv->rel[tv->n] = lon ? wrap180(a - ref) : a;
        tv->n++;
    }
}

/* Where the tick values cross an edge (ax,ay)->(bx,by); pos is x (horizontal edge) or y */
static void edge_crossings(const FITSImage *im, int kind, int which, double ref, const TickVals *tv,
                           double ax, double ay, double bx, double by, bool horizontal, TickSet *out) {
    const int N = 600;
    out->n = 0;
    double prev = NAN, prev_p = 0;
    for (int i = 0; i <= N; i++) {
        double t = (double)i / N;
        double px = ax + (bx - ax) * t, py = ay + (by - ay) * t;
        double v = coord_value(im, kind, which, ref, px, py);
        double p = horizontal ? px : py;
        if (i > 0 && isfinite(prev) && isfinite(v) && fabs(v - prev) < 90.0 && v != prev) {
            for (int k = 0; k < tv->n && out->n < MAX_TICKS; k++) {
                double c = tv->rel[k];
                if ((prev - c) * (v - c) < 0.0 || v == c) {
                    double frac = (c - prev) / (v - prev);
                    out->pos[out->n] = prev_p + (p - prev_p) * frac;
                    fmt_tick(kind, tv->abs[k], tv->step, out->lbl[out->n], sizeof(out->lbl[0]));
                    out->n++;
                }
            }
        }
        prev = v;
        prev_p = p;
    }
}

/* -------------------------------------------------------------------------
 * On-screen coordinate grid (same tick logic as the exported figures)
 * ------------------------------------------------------------------------- */
void draw_screen_grid(cairo_t *cr, Frame *f, int W, int H) {
    const FITSImage *im = &f->img;
    double ax, ay, bx, by;
    screen_to_image(f, 0, 0, &ax, &ay);
    screen_to_image(f, W, H, &bx, &by);
    double cx0 = fmax(-0.5, fmin(ax, bx)), cx1 = fmin(im->width - 0.5, fmax(ax, bx));
    double cy0 = fmax(-0.5, fmin(ay, by)), cy1 = fmin(im->height - 0.5, fmax(ay, by));
    if (!(cx1 - cx0 > 1e-6 && cy1 - cy0 > 1e-6)) return;

    int kx = TK_PIX, ky = TK_PIX;
    double ref = 0.0, lon, lat;
    if (im->has_wcs && pix_to_world(im, 0.5 * (cx0 + cx1), 0.5 * (cy0 + cy1), &lon, &lat)) {
        ref = lon;
        kx = im->is_galactic ? TK_DEG : TK_RA;
        ky = im->is_galactic ? TK_DEG : TK_DEC;
    }
    TickVals tvx, tvy;
    tick_values(im, kx, 0, ref, cx0, cx1, cy0, cy1, &tvx);
    tick_values(im, ky, 1, ref, cx0, cx1, cy0, cy1, &tvy);

    /* coordinate fields on a coarse grid, then iso-lines at the tick values */
    double sw = fabs(bx - ax) > 0 ? W * (cx1 - cx0) / fabs(bx - ax) : W;     /* visible part, screen px */
    double shh = fabs(by - ay) > 0 ? H * (cy1 - cy0) / fabs(by - ay) : H;
    long GN = (long)fmax(8, fmin(160, sw / 6)), GM = (long)fmax(8, fmin(160, shh / 6));
    float *gf[2] = {malloc((size_t)GN * GM * sizeof(float)), malloc((size_t)GN * GM * sizeof(float))};
    if (!gf[0] || !gf[1]) { free(gf[0]); free(gf[1]); return; }
    for (long j = 0; j < GM; j++)
        for (long i = 0; i < GN; i++) {
            double px = cx0 + (cx1 - cx0) * i / (GN - 1), py = cy0 + (cy1 - cy0) * j / (GM - 1);
            gf[0][j * GN + i] = (float)coord_value(im, kx, 0, ref, px, py);
            gf[1][j * GN + i] = (float)coord_value(im, ky, 1, ref, px, py);
        }
    uint32_t c0 = f->lut[LUT_SIZE / 4];
    double lum = 0.299 * ((c0 >> 16) & 0xFF) + 0.587 * ((c0 >> 8) & 0xFF) + 0.114 * (c0 & 0xFF);
    double gc = lum < 140 ? 1.0 : 0.0;
    double sxg = (cx1 - cx0) / (GN - 1), syg = (cy1 - cy0) / (GM - 1);
    SegBuf sb = {0};
    cairo_save(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, gc, gc, gc, 0.45);
    for (int pass = 0; pass < 2; pass++) {
        const TickVals *tv = pass ? &tvy : &tvx;
        for (int t = 0; t < tv->n; t++) {
            march_level(gf[pass], GN, 0, 0, GN, GM, 1, tv->rel[t], &sb, NULL, NULL);
            cairo_new_path(cr);
            for (size_t i = 0; i < sb.n; i++) {
                const float *q = sb.xy + i * 4;
                double s0x, s0y, s1x, s1y;
                image_to_screen(f, cx0 + q[0] * sxg, cy0 + q[1] * syg, &s0x, &s0y);
                image_to_screen(f, cx0 + q[2] * sxg, cy0 + q[3] * syg, &s1x, &s1y);
                cairo_move_to(cr, s0x, s0y);
                cairo_line_to(cr, s1x, s1y);
            }
            cairo_stroke(cr);
        }
    }
    free(sb.xy);
    free(gf[0]);
    free(gf[1]);

    /* labels just inside the bottom and left edges of the visible image */
    double sx, syA, syB, sxA, sxB, dummy;
    image_to_screen(f, cx0, cy0, &dummy, &syA);
    image_to_screen(f, cx0, cy1, &dummy, &syB);
    double ybot = syA > syB ? cy0 : cy1, sybot = fmax(syA, syB);
    image_to_screen(f, cx0, cy0, &sxA, &dummy);
    image_to_screen(f, cx1, cy0, &sxB, &dummy);
    double xleft = sxA < sxB ? cx0 : cx1, sxleft = fmin(sxA, sxB);
    static TickSet tb, tl;
    edge_crossings(im, kx, 0, ref, &tvx, cx0, ybot, cx1, ybot, true, &tb);
    edge_crossings(im, ky, 1, ref, &tvy, xleft, cy0, xleft, cy1, false, &tl);
    double ybottom_edge = sybot, ymid_s = NAN;
    if (tb.n == 0) {          /* the edges are off the sky (all-sky maps): label along the middle lines */
        ybot = 0.5 * (cy0 + cy1);
        image_to_screen(f, cx0, ybot, &dummy, &ymid_s);
        sybot = ymid_s + 10;
        edge_crossings(im, kx, 0, ref, &tvx, cx0, ybot, cx1, ybot, true, &tb);
    }
    if (tl.n == 0) {
        xleft = 0.5 * (cx0 + cx1);
        image_to_screen(f, xleft, cy0, &sxleft, &dummy);
        edge_crossings(im, ky, 1, ref, &tvy, xleft, cy0, xleft, cy1, false, &tl);
    }
    PangoLayout *L = make_layout(cr, "Sans 9");
    double last = -1e9;
    for (int pass = 0; pass < 2; pass++) {
        const TickSet *ts = pass ? &tl : &tb;
        last = -1e9;
        for (int i = 0; i < ts->n; i++) {
            int w, h;
            pango_layout_set_markup(L, ts->lbl[i], -1);
            pango_layout_get_pixel_size(L, &w, &h);
            double x, y;
            if (!pass) {
                image_to_screen(f, ts->pos[i], ybot, &sx, &dummy);
                x = sx - w / 2.0; y = sybot - h - 4;
                if (x < last + 6 || x < 2 || x + w > W - 2) continue;
                last = x + w;
            } else {
                image_to_screen(f, xleft, ts->pos[i], &dummy, &sx);
                x = sxleft + 4; y = sx - h / 2.0;
                if (y + h > ybottom_edge - h - 6 || y < 2) continue;   /* keep clear of the bottom labels */
                if (isfinite(ymid_s) && fabs(y + h / 2.0 - ymid_s) < h) continue;   /* … or the middle ones */
                if (fabs(y - last) < h + 2) continue;
                last = y;
            }
            cairo_set_source_rgba(cr, 0, 0, 0, 0.55);
            cairo_rectangle(cr, x - 3, y - 1, w + 6, h + 2);
            cairo_fill(cr);
            cairo_set_source_rgb(cr, 1, 1, 1);
            cairo_move_to(cr, x, y);
            pango_cairo_show_layout(cr, L);
        }
    }
    g_object_unref(L);
    cairo_restore(cr);
}

PangoLayout *x_layout(cairo_t *cr, const ExportOpts *o, double size_pt) {
    PangoLayout *l = pango_cairo_create_layout(cr);
    PangoContext *ctx = pango_layout_get_context(l);
    pango_cairo_context_set_resolution(ctx, 72.0);
    cairo_font_options_t *fo = cairo_font_options_create();
    cairo_font_options_set_hint_metrics(fo, CAIRO_HINT_METRICS_OFF);
    cairo_font_options_set_hint_style(fo, CAIRO_HINT_STYLE_NONE);
    pango_cairo_context_set_font_options(ctx, fo);
    cairo_font_options_destroy(fo);
    pango_layout_context_changed(l);
    PangoFontDescription *fd = pango_font_description_new();
    pango_font_description_set_family(fd, o->font_family ? "Serif" : "Sans");
    pango_font_description_set_absolute_size(fd, size_pt * PANGO_SCALE);
    pango_layout_set_font_description(l, fd);
    pango_font_description_free(fd);
    return l;
}

/* Pango's <sup> derives its size in device space, so under the PNG dpi scale it
 * grows instead of shrinking. Replace it with an explicit size/rise in points. */
static char *x_fix_sup(PangoLayout *l, const char *text) {
    const PangoFontDescription *fd = pango_layout_get_font_description(l);
    double fs = fd ? pango_font_description_get_size(fd) / (double)PANGO_SCALE : 9.0;
    char open[96];
    snprintf(open, sizeof(open), "<span size=\"%d\" rise=\"%d\">",
             (int)lround(0.62 * fs * 1024), (int)lround(0.36 * fs * 1024));
    GString *out = g_string_new(NULL);
    for (const char *p = text; *p;) {
        if (strncmp(p, "<sup>", 5) == 0) { g_string_append(out, open); p += 5; }
        else if (strncmp(p, "</sup>", 6) == 0) { g_string_append(out, "</span>"); p += 6; }
        else g_string_append_c(out, *p++);
    }
    return g_string_free(out, FALSE);
}

void x_set(PangoLayout *l, const char *text, bool markup, double *w, double *h) {
    if (markup) {
        char *fixed = x_fix_sup(l, text);
        pango_layout_set_markup(l, fixed, -1);
        g_free(fixed);
    } else {
        pango_layout_set_text(l, text, -1);
    }
    PangoRectangle lg;
    pango_layout_get_extents(l, NULL, &lg);
    if (w) *w = (double)lg.width / PANGO_SCALE;
    if (h) *h = (double)lg.height / PANGO_SCALE;
}

/* Draw text with its anchor at (x,y): xa/ya = 0 left/top, 0.5 centre, 1 right/bottom */
void x_text(cairo_t *cr, PangoLayout *l, const char *text, bool markup,
            double x, double y, double xa, double ya, double angle) {
    double w, h;
    x_set(l, text, markup, &w, &h);
    cairo_save(cr);
    cairo_translate(cr, x, y);
    if (angle != 0.0) cairo_rotate(cr, angle);
    cairo_move_to(cr, -w * xa, -h * ya);
    pango_cairo_show_layout(cr, l);
    cairo_restore(cr);
}

/* Colour-bar unit: rescales Jy-based units to Jy / mJy / µJy, "/beam" → " beam⁻¹" */
static void cbar_unit(const FITSImage *im, double vmin, double vmax, double *scale, char *markup, size_t n) {
    char lower[64];
    str_lower(im->bunit, lower, sizeof(lower));
    char *p = strstr(lower, "jy");
    if (!p || !unit_in_mjy(im)) {        /* K, ADU, MJy/sr: as written */
        *scale = 1.0;
        char *esc = g_markup_escape_text(im->bunit, -1);
        snprintf(markup, n, "%s", esc);
        g_free(esc);
        return;
    }
    double to_jy = unit_to_mjy_factor(im) / 1000.0;
    double amax = fmax(fabs(vmin), fabs(vmax)) * to_jy;
    const char *u = "Jy";
    double mult = 1.0;
    if (amax < 1e-3) { u = "µJy"; mult = 1e6; }
    else if (amax < 1.0) { u = "mJy"; mult = 1e3; }
    *scale = to_jy * mult;
    const char *suffix = im->bunit + (p - lower) + 2;
    char sl[64];
    str_lower(suffix, sl, sizeof(sl));
    if (strcmp(sl, "/beam") == 0) snprintf(markup, n, "%s beam<sup>−1</sup>", u);
    else {
        char *esc = g_markup_escape_text(suffix, -1);
        snprintf(markup, n, "%s%s", u, esc);
        g_free(esc);
    }
}

static void x_region_path(cairo_t *cr, const DS9Region *reg, const PageXf *xf) {
    double X = xf->ox + reg->cx * xf->s, Y = xf->oy - reg->cy * xf->s;
    cairo_new_path(cr);
    if (reg->type == REG_CIRCLE) {
        cairo_arc(cr, X, Y, reg->r1 * xf->s, 0, 2 * M_PI);
    } else if (reg->type == REG_ANNULUS) {
        for (int k = 0; k < reg->ann_n; k++) {
            if (reg->ann_r[k] <= 0) continue;
            cairo_new_sub_path(cr);
            cairo_arc(cr, X, Y, reg->ann_r[k] * xf->s, 0, 2 * M_PI);
        }
    } else if (reg->type == REG_ELLIPSE || reg->type == REG_RECT) {
        cairo_save(cr);
        cairo_translate(cr, X, Y);
        cairo_rotate(cr, -reg->angle_deg * (M_PI / 180.0));
        if (reg->type == REG_ELLIPSE) {
            cairo_scale(cr, fmax(1e-4, reg->r1 * xf->s), fmax(1e-4, reg->r2 * xf->s));
            cairo_arc(cr, 0, 0, 1.0, 0, 2 * M_PI);
        } else {
            cairo_rectangle(cr, -reg->r1 * xf->s, -reg->r2 * xf->s, 2 * reg->r1 * xf->s, 2 * reg->r2 * xf->s);
        }
        cairo_restore(cr);
    } else if (reg->type == REG_POLYGON && reg->poly_n >= 3) {
        for (int i = 0; i < reg->poly_n; i++) {
            double vx = xf->ox + reg->poly_x[i] * xf->s, vy = xf->oy - reg->poly_y[i] * xf->s;
            if (i == 0) cairo_move_to(cr, vx, vy);
            else cairo_line_to(cr, vx, vy);
        }
        cairo_close_path(cr);
    } else if (reg->type == REG_LINE) {
        double ax, ay, bx, by;
        line_ends(reg, &ax, &ay, &bx, &by);
        cairo_move_to(cr, xf->ox + ax * xf->s, xf->oy - ay * xf->s);
        cairo_line_to(cr, xf->ox + bx * xf->s, xf->oy - by * xf->s);
    }
}

/* Contours for the export crop, at the export's pixel stride; segments in t's pixel coords */
static int export_contours(Frame *t, long ix0, long ix1, long iy0, long iy1, long k,
                           SegBuf *seg, double *levels) {
    Frame *s = contour_source(t);
    if (!s || !s->data || t->cont_nlev == 0) return 0;
    double sigma = contour_sigma(t, s);
    if (!(sigma > 0.0)) return 0;
    long x0, x1, y0, y1, step = k;
    if (s == t) {
        x0 = ix0; x1 = ix1; y0 = iy0; y1 = iy1;
    } else {
        if (!s->img.has_wcs || !t->img.has_wcs) return 0;
        double mnx = INFINITY, mxx = -INFINITY, mny = INFINITY, mxy = -INFINITY;
        for (int a = 0; a <= 4; a++)
            for (int b = 0; b <= 4; b++) {
                double px = ix0 - 0.5 + (ix1 - ix0 + 1) * a / 4.0, py = iy0 - 0.5 + (iy1 - iy0 + 1) * b / 4.0;
                double ra, dec, sx, sy;
                if (!pix_to_icrs(&t->img, px, py, &ra, &dec) || !icrs_to_pix(&s->img, ra, dec, &sx, &sy)) continue;
                mnx = fmin(mnx, sx); mxx = fmax(mxx, sx); mny = fmin(mny, sy); mxy = fmax(mxy, sy);
            }
        if (!(mxx > mnx)) return 0;
        x0 = (long)fmax(0, floor(mnx) - 2); x1 = (long)fmin(s->img.width - 1, ceil(mxx) + 2);
        y0 = (long)fmax(0, floor(mny) - 2); y1 = (long)fmin(s->img.height - 1, ceil(mxy) + 2);
        step = lround(k * pixel_scale_arcsec(&t->img) / pixel_scale_arcsec(&s->img));
        if (step < 1) step = 1;
    }
    if (x1 - x0 < step || y1 - y0 < step) return 0;
    x0 = (x0 / step) * step;
    y0 = (y0 / step) * step;
    long nx = (x1 - x0) / step + 1, ny = (y1 - y0) / step + 1;
    int nlev = t->cont_nlev;
    for (int i = 0; i < nlev; i++) levels[i] = t->cont_levels[i] * sigma;
    const FITSImage *tgt = (s == t) ? NULL : &t->img;
#pragma omp parallel for schedule(dynamic, 1)
    for (int i = 0; i < nlev; i++)
        march_level(s->data, s->img.width, x0, y0, nx, ny, step, levels[i], &seg[i], &s->img, tgt);
    return nlev;
}

static void x_stroke_segments(cairo_t *cr, const SegBuf *b, const PageXf *xf) {
    cairo_new_path(cr);
    for (size_t i = 0; i < b->n; i++) {
        const float *q = b->xy + i * 4;
        cairo_move_to(cr, xf->ox + q[0] * xf->s, xf->oy - q[1] * xf->s);
        cairo_line_to(cr, xf->ox + q[2] * xf->s, xf->oy - q[3] * xf->s);
    }
    cairo_stroke(cr);
}

static void x_stroke_lines(cairo_t *cr, const SegBuf *b, const PageXf *xf) {
    GPtrArray *lines = chain_segments(b);
    cairo_new_path(cr);
    for (guint i = 0; i < lines->len; i++) {
        GArray *ln = g_ptr_array_index(lines, i);
        for (guint p = 0; p < ln->len / 2; p++) {
            double x = xf->ox + g_array_index(ln, double, 2 * p) * xf->s;
            double y = xf->oy - g_array_index(ln, double, 2 * p + 1) * xf->s;
            if (p == 0) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
        }
    }
    cairo_stroke(cr);
    g_ptr_array_unref(lines);
}

static bool export_figure(Frame *f, const ExportOpts *o, const char *path, char *err, size_t elen) {
    const FITSImage *im = &f->img;
    if (!f->data) { snprintf(err, elen, "No image data loaded in this frame."); return false; }

    /* 1. crop = visible view, snapped to whole pixels */
    int W, H;
    frame_dims(f, &W, &H);
    double xs[4], ys[4];
    screen_to_image(f, 0, 0, &xs[0], &ys[0]);
    screen_to_image(f, W, 0, &xs[1], &ys[1]);
    screen_to_image(f, 0, H, &xs[2], &ys[2]);
    screen_to_image(f, W, H, &xs[3], &ys[3]);
    double xmin = fmin(fmin(xs[0], xs[1]), fmin(xs[2], xs[3])), xmax = fmax(fmax(xs[0], xs[1]), fmax(xs[2], xs[3]));
    double ymin = fmin(fmin(ys[0], ys[1]), fmin(ys[2], ys[3])), ymax = fmax(fmax(ys[0], ys[1]), fmax(ys[2], ys[3]));
    long ix0 = (long)fmax(0, floor(xmin + 0.5)), ix1 = (long)fmin(im->width - 1, ceil(xmax - 0.5));
    long iy0 = (long)fmax(0, floor(ymin + 0.5)), iy1 = (long)fmin(im->height - 1, ceil(ymax - 0.5));
    if (ix1 < ix0 || iy1 < iy0) { snprintf(err, elen, "The current view does not show any part of the image."); return false; }
    long cw = ix1 - ix0 + 1, ch = iy1 - iy0 + 1;
    double cx0 = ix0 - 0.5, cx1 = ix1 + 0.5, cy0 = iy0 - 0.5, cy1 = iy1 + 0.5;

    /* 2. ticks */
    int kx = TK_PIX, ky = TK_PIX;
    double ref = 0.0;
    if (im->has_wcs) {
        double lon, lat;
        if (pix_to_world(im, 0.5 * (cx0 + cx1), 0.5 * (cy0 + cy1), &lon, &lat)) {
            ref = lon;
            kx = im->is_galactic ? TK_DEG : TK_RA;
            ky = im->is_galactic ? TK_DEG : TK_DEC;
        }
    }
    TickVals tvx, tvy;
    tick_values(im, kx, 0, ref, cx0, cx1, cy0, cy1, &tvx);
    tick_values(im, ky, 1, ref, cx0, cx1, cy0, cy1, &tvy);
    static TickSet tb, tt, tl, tr;
    edge_crossings(im, kx, 0, ref, &tvx, cx0, cy0, cx1, cy0, true, &tb);
    edge_crossings(im, kx, 0, ref, &tvx, cx0, cy1, cx1, cy1, true, &tt);
    edge_crossings(im, ky, 1, ref, &tvy, cx0, cy0, cx0, cy1, false, &tl);
    edge_crossings(im, ky, 1, ref, &tvy, cx1, cy0, cx1, cy1, false, &tr);

    const char *xtitle = kx == TK_RA ? "Right Ascension (J2000)" : kx == TK_DEG ? "Galactic longitude" : "x (pixel)";
    const char *ytitle = ky == TK_DEC ? "Declination (J2000)" : ky == TK_DEG ? "Galactic latitude" : "y (pixel)";

    /* colour-bar ticks in display units */
    double cscale = 1.0;
    char cunit[96];
    cbar_unit(im, f->vmin, f->vmax, &cscale, cunit, sizeof(cunit));
    double dlo = f->vmin * cscale, dhi = f->vmax * cscale;
    double cstep = nice_125((dhi - dlo) / 5.0);
    int cdec = cstep >= 1.0 ? 0 : (int)fmin(6, ceil(-log10(cstep) - 1e-9));
    double cvals[64];
    char clbl[64][56];
    int nc = 0;
    for (double k = ceil(dlo / cstep - 1e-9); k * cstep <= dhi + 1e-9 * cstep && nc < 64; k += 1.0) {
        double v = k * cstep;
        if (fabs(v) < cstep * 1e-6) v = 0.0;
        char num[48];
        snprintf(num, sizeof(num), "%.*f", cdec, v);
        snprintf(clbl[nc], sizeof(clbl[0]), "%s%s", num[0] == '-' ? "−" : "", num[0] == '-' ? num + 1 : num);
        cvals[nc++] = v;
    }

    /* 3. measure and lay out (points) */
    const double fs = o->font_pt;
    const double tick = 0.35 * fs, pad = 0.35 * fs, lw_axes = 0.6;
    cairo_surface_t *ms = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 4, 4);
    cairo_t *mc = cairo_create(ms);
    PangoLayout *ML = x_layout(mc, o, fs);
    PangoLayout *MT = x_layout(mc, o, fs * 1.15);
    double w, h, lab_h = fs * 1.2, left_w = 0, cb_w = 0;
    x_set(ML, "0", false, NULL, &lab_h);
    for (int i = 0; i < tl.n; i++) { x_set(ML, tl.lbl[i], true, &w, &h); left_w = fmax(left_w, w); }
    for (int i = 0; i < tb.n; i++) { x_set(ML, tb.lbl[i], true, &w, &h); lab_h = fmax(lab_h, h); }
    for (int i = 0; i < nc; i++) { x_set(ML, clbl[i], false, &w, &h); cb_w = fmax(cb_w, w); }
    double title_h = 0;
    if (o->title[0]) x_set(MT, o->title, false, NULL, &title_h);
    double axt_h;
    x_set(ML, xtitle, false, NULL, &axt_h);
    g_object_unref(ML);
    g_object_unref(MT);
    cairo_destroy(mc);
    cairo_surface_destroy(ms);

    double Wpt = o->width_cm / 2.54 * 72.0;
    double left = 0.4 * fs + axt_h + pad + left_w + pad + tick;
    double right = o->checks[XC_CBAR] ? (1.0 * fs + 0.9 * fs + tick + pad + cb_w + pad + axt_h + 0.4 * fs) : 0.8 * fs + tick;
    double top = (o->title[0] ? title_h + 0.6 * fs : 0.6 * fs) + tick;
    double bottom = tick + pad + lab_h + pad + axt_h + 0.4 * fs;
    double pw = Wpt - left - right;
    if (pw < 40.0) { snprintf(err, elen, "Figure width too small for the labels; increase the width or reduce the font size."); return false; }
    double ph = pw * (double)ch / (double)cw;
    double Hpt = top + ph + bottom;
    double px0 = left, py0 = top;
    PageXf xf;
    xf.s = pw / (double)cw;
    xf.ox = px0 - cx0 * xf.s;
    xf.oy = py0 + ph + cy0 * xf.s;

    /* 4. image (block-averaged when the crop has more pixels than the output can show) */
    double out_px = o->format == XO_PNG ? pw / 72.0 * o->dpi : PDF_MAX_IMAGE_PX;
    long k = (long)ceil(fmax((double)cw, (double)ch) / fmax(out_px, 1.0) - 1e-9);
    if (o->format == XO_PNG) k = (long)floor((double)cw / fmax(pw / 72.0 * o->dpi, 1.0));
    if (k < 1) k = 1;
    int iw = (int)((cw + k - 1) / k), ih = (int)((ch + k - 1) / k);
    cairo_surface_t *img = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, iw, ih);
    if (cairo_surface_status(img) != CAIRO_STATUS_SUCCESS) {
        snprintf(err, elen, "Could not allocate the image buffer (%d × %d).", iw, ih);
        cairo_surface_destroy(img);
        return false;
    }
    uint32_t *ip = (uint32_t *)cairo_image_surface_get_data(img);
    int istride = cairo_image_surface_get_stride(img) / 4;
    const double lo = f->vmin, kk = (LUT_SIZE - 1) / (f->vmax - f->vmin);
    const float *data = f->data;
    const long wdat = im->width;
    RgbPrep xrp;
    bool xrgb = im->is_rgb && rgb_prepare(f, &xrp);
#pragma omp parallel for schedule(static)
    for (int v = 0; v < ih; v++) {
        if (xrgb) {
            uint32_t *row = ip + (size_t)(ih - 1 - v) * istride;
            long ya = iy0 + (long)v * k, yb = fmin(iy1, ya + k - 1);
            for (int u = 0; u < iw; u++) {
                long xa = ix0 + (long)u * k, xb = fmin(ix1, xa + k - 1);
                double val[3];
                for (int c = 0; c < 3; c++) {
                    val[c] = NAN;
                    if (!xrp.d[c]) continue;
                    double sum = 0;
                    long cnt = 0;
                    for (long y = ya; y <= yb; y++)
                        for (long x = xa; x <= xb; x++) {
                            float q = xrp.d[c][(size_t)y * wdat + x];
                            if (isfinite(q)) { sum += q; cnt++; }
                        }
                    if (cnt) val[c] = sum / cnt;
                }
                bool ok;
                uint32_t cc = rgb_color(&xrp, val, &ok);
                row[u] = ok ? cc : 0x00000000u;
            }
            continue;
        }
        uint32_t *row = ip + (size_t)(ih - 1 - v) * istride;
        long ya = iy0 + (long)v * k, yb = fmin(iy1, ya + k - 1);
        for (int u = 0; u < iw; u++) {
            long xa = ix0 + (long)u * k, xb = fmin(ix1, xa + k - 1);
            double sum = 0;
            long cnt = 0;
            for (long y = ya; y <= yb; y++)
                for (long x = xa; x <= xb; x++) {
                    float val = data[(size_t)y * wdat + x];
                    if (isfinite(val)) { sum += val; cnt++; }
                }
            if (!cnt) { row[u] = 0x00000000u; continue; }   /* NaN → transparent (white page) */
            double t = (sum / cnt - lo) * kk;
            int li = t <= 0.0 ? 0 : (t >= LUT_SIZE - 1 ? LUT_SIZE - 1 : (int)t);
            row[u] = f->lut[li];
        }
    }
    cairo_surface_mark_dirty(img);

    /* 5. output surface */
    cairo_surface_t *surf;
    double sc = 1.0;
    if (o->format == XO_PDF) {
        surf = cairo_pdf_surface_create(path, Wpt, Hpt);
        char *bname = g_path_get_basename(im->filepath);
        cairo_pdf_surface_set_metadata(surf, CAIRO_PDF_METADATA_CREATOR, "Brewer");
        cairo_pdf_surface_set_metadata(surf, CAIRO_PDF_METADATA_TITLE, o->title[0] ? o->title : bname);
        g_free(bname);
    } else {
        sc = o->dpi / 72.0;
        int Wpx = (int)lround(Wpt * sc), Hpx = (int)lround(Hpt * sc);
        if (Wpx > PNG_MAX_PX || Hpx > PNG_MAX_PX) {
            snprintf(err, elen, "PNG would be %d × %d px; reduce the width or resolution.", Wpx, Hpx);
            cairo_surface_destroy(img);
            return false;
        }
        surf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, Wpx, Hpx);
    }
    if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
        snprintf(err, elen, "Cannot create output: %s", cairo_status_to_string(cairo_surface_status(surf)));
        cairo_surface_destroy(surf);
        cairo_surface_destroy(img);
        return false;
    }
    cairo_t *cr = cairo_create(surf);
    cairo_scale(cr, sc, sc);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);

    PangoLayout *L = x_layout(cr, o, fs);
    PangoLayout *LS = x_layout(cr, o, fs * 0.85);
    PangoLayout *LT = x_layout(cr, o, fs * 1.15);

    /* ---- plot area ---- */
    cairo_save(cr);
    cairo_rectangle(cr, px0, py0, pw, ph);
    cairo_clip(cr);
    cairo_save(cr);
    cairo_translate(cr, px0, py0 + ph - (double)ih * k * xf.s);
    cairo_scale(cr, k * xf.s, k * xf.s);
    cairo_set_source_surface(cr, img, 0, 0);
    bool upsample = k * xf.s * sc >= 1.0;
    cairo_pattern_set_filter(cairo_get_source(cr), (o->format == XO_PDF || upsample) ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);
    cairo_rectangle(cr, 0, 0, iw, ih);
    cairo_fill(cr);
    cairo_restore(cr);

    /* coordinate grid (iso-lines of the coordinate fields, via marching squares) */
    uint32_t c0 = f->lut[0];
    double lum = 0.299 * ((c0 >> 16) & 0xFF) + 0.587 * ((c0 >> 8) & 0xFF) + 0.114 * (c0 & 0xFF);
    double gcol = lum < 128 ? 1.0 : 0.0;
    if (o->checks[XC_GRID] && kx != TK_PIX) {
        const long GN = 160;
        long GM = (long)fmax(16, fmin(320, lround(GN * (double)ch / cw)));
        float *glon = malloc((size_t)GN * GM * sizeof(float)), *glat = malloc((size_t)GN * GM * sizeof(float));
        if (glon && glat) {
            for (long j = 0; j < GM; j++)
                for (long i = 0; i < GN; i++) {
                    double px = cx0 + (cx1 - cx0) * i / (GN - 1), py = cy0 + (cy1 - cy0) * j / (GM - 1);
                    glon[j * GN + i] = (float)coord_value(im, kx, 0, ref, px, py);
                    glat[j * GN + i] = (float)coord_value(im, ky, 1, ref, px, py);
                }
            PageXf gx = {xf.ox + cx0 * xf.s, xf.oy - cy0 * xf.s, 0};   /* grid index → page */
            double sxg = (cx1 - cx0) / (GN - 1) * xf.s, syg = (cy1 - cy0) / (GM - 1) * xf.s;
            cairo_set_source_rgba(cr, gcol, gcol, gcol, 0.4);
            cairo_set_line_width(cr, 0.4);
            double dashes[] = {1.5, 1.5};
            cairo_set_dash(cr, dashes, 2, 0);
            SegBuf sb = {0};
            for (int pass = 0; pass < 2; pass++) {
                const TickVals *tv = pass ? &tvy : &tvx;
                const float *g = pass ? glat : glon;
                for (int t = 0; t < tv->n; t++) {
                    march_level(g, GN, 0, 0, GN, GM, 1, tv->rel[t], &sb, NULL, NULL);
                    cairo_new_path(cr);
                    for (size_t i = 0; i < sb.n; i++) {
                        const float *q = sb.xy + i * 4;
                        cairo_move_to(cr, gx.ox + q[0] * sxg, gx.oy - q[1] * syg);
                        cairo_line_to(cr, gx.ox + q[2] * sxg, gx.oy - q[3] * syg);
                    }
                    cairo_stroke(cr);
                }
            }
            free(sb.xy);
            cairo_set_dash(cr, NULL, 0, 0);
        }
        free(glon);
        free(glat);
    }

    /* contours (vector) */
    if (o->checks[XC_CONTOURS]) {
        static SegBuf segs[MAX_CONTOUR_LEVELS];
        double levels[MAX_CONTOUR_LEVELS];
        int nlev = export_contours(f, ix0, ix1, iy0, iy1, k, segs, levels);
        double cw = f->cont_style.width > 0 ? f->cont_style.width : CONT_DEFAULT_WIDTH;
        cairo_set_source_rgb(cr, f->cont_style.r, f->cont_style.g, f->cont_style.b);
        cairo_set_line_width(cr, 0.5 * cw);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        for (int i = 0; i < nlev; i++) {
            int dash = contour_level_dash(f, levels[i]);
            apply_dash(cr, dash, cw, 0.5);
            if (dash != LS_SOLID) x_stroke_lines(cr, &segs[i], &xf);
            else x_stroke_segments(cr, &segs[i], &xf);
        }
        cairo_set_dash(cr, NULL, 0, 0);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        for (int i = 0; i < MAX_CONTOUR_LEVELS; i++) segs[i].n = 0;
    }

    /* vectors (with a scale bar when a length map sets the lengths) */
    size_t nvec = 0;
    const float *vs = o->checks[XC_VECTORS] && f->vec && f->vec->on ? vectors_segments(f, &nvec) : NULL;
    if (vs && nvec) {
        const VecOverlay *v = f->vec;
        cairo_set_source_rgb(cr, v->style.r, v->style.g, v->style.b);
        cairo_set_line_width(cr, 0.5 * (v->style.width > 0 ? v->style.width : 1.5));
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_new_path(cr);
        for (size_t i = 0; i < nvec; i++) {
            const float *q = vs + 4 * i;
            if ((q[0] < ix0 - 1 && q[2] < ix0 - 1) || (q[0] > ix1 + 1 && q[2] > ix1 + 1) ||
                (q[1] < iy0 - 1 && q[3] < iy0 - 1) || (q[1] > iy1 + 1 && q[3] > iy1 + 1)) continue;
            cairo_move_to(cr, xf.ox + q[0] * xf.s, xf.oy - q[1] * xf.s);
            cairo_line_to(cr, xf.ox + q[2] * xf.s, xf.oy - q[3] * xf.s);
        }
        cairo_stroke(cr);
        double lp;
        char lab[64];
        if (vectors_legend(f, &lp, lab, sizeof lab)) {
            double Lb = lp * xf.s;
            pango_layout_set_text(LS, lab, -1);
            int tw, th;
            pango_layout_get_size(LS, &tw, &th);
            double tww = tw / (double)PANGO_SCALE, thh = th / (double)PANGO_SCALE, m = 0.4 * fs;
            double bw = fmax(Lb, tww) + 2 * m, bh = thh + 3 * m, bx = px0 + pw - bw - m, by = py0 + ph - bh - m;
            cairo_set_source_rgba(cr, 0, 0, 0, 0.55);
            cairo_rectangle(cr, bx, by, bw, bh);
            cairo_fill(cr);
            cairo_set_source_rgb(cr, v->style.r, v->style.g, v->style.b);
            cairo_move_to(cr, bx + (bw - Lb) / 2, by + m);
            cairo_line_to(cr, bx + (bw + Lb) / 2, by + m);
            cairo_stroke(cr);
            cairo_set_source_rgb(cr, 1, 1, 1);
            cairo_move_to(cr, bx + (bw - tww) / 2, by + 2 * m);
            pango_cairo_show_layout(cr, LS);
        }
    }

    /* regions */
    if (o->checks[XC_REGIONS]) {
        for (int i = 0; i < f->num_regions; i++) {
            const DS9Region *reg = &f->regions[i];
            region_prepare((DS9Region *)reg);
            x_region_path(cr, reg, &xf);
            double rr, rg, rb, rw = region_width(reg);
            region_rgb(reg, true, &rr, &rg, &rb);
            cairo_set_source_rgb(cr, rr, rg, rb);
            cairo_set_line_width(cr, 0.5 * rw);
            bool untouched = !reg->style.has_color && reg->style.width <= 0 && reg->style.dash == LS_SOLID;
            /* background regions keep their dashed print look unless styled */
            apply_dash(cr, untouched && reg->role == ROLE_BACKGROUND ? LS_DASHED : reg->style.dash, rw, 0.5);
            cairo_stroke(cr);
            cairo_set_dash(cr, NULL, 0, 0);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
            if (o->checks[XC_LABELS] && reg->name[0]) {
                double lx = xf.ox + reg->cx * xf.s, ly = xf.oy - reg->cy * xf.s;
                if (reg->type == REG_POLYGON && reg->poly_n > 0) {
                    lx = xf.ox + reg->poly_x[0] * xf.s;
                    ly = xf.oy - reg->poly_y[0] * xf.s;
                } else if (reg->type == REG_CIRCLE || reg->type == REG_ANNULUS) {
                    double R = reg->type == REG_ANNULUS ? reg->ann_r[reg->ann_n > 0 ? reg->ann_n - 1 : 0] : reg->r1;
                    lx += R * xf.s * 0.72;
                    ly -= R * xf.s * 0.72;
                }
                x_text(cr, LS, reg->name, false, lx + 2, ly - 1, 0.0, 1.0, 0);
            }
        }
    }

    /* channel / frequency label */
    if (o->checks[XC_CHANNEL] && im->is_rgb) {          /* legend: one coloured line per channel */
        static const double col[3][3] = {{0.80, 0.05, 0.05}, {0.05, 0.55, 0.10}, {0.10, 0.25, 0.90}};
        static const char *const tag[3] = {"R", "G", "B"};
        double y = py0 + 0.55 * fs, maxw = 0, hh = 0;
        char lines[3][200];
        int nl = 0, which[3];
        for (int c = 0; c < 3; c++) {
            if (!f->rgb[c].on) continue;
            char *nm = g_markup_escape_text(im->rgb_name[c], -1);
            snprintf(lines[nl], sizeof(lines[nl]), "%s  %s", tag[c], nm);
            g_free(nm);
            double tw, th;
            x_set(LS, lines[nl], true, &tw, &th);
            maxw = fmax(maxw, tw);
            hh = th;
            which[nl++] = c;
        }
        if (nl) {
            cairo_set_source_rgba(cr, 1, 1, 1, 0.85);
            cairo_rectangle(cr, px0 + 0.4 * fs, py0 + 0.4 * fs, maxw + 0.6 * fs, nl * hh + 0.3 * fs);
            cairo_fill(cr);
            for (int i = 0; i < nl; i++) {
                const double *cc = col[which[i]];
                cairo_set_source_rgb(cr, cc[0], cc[1], cc[2]);
                x_text(cr, LS, lines[i], true, px0 + 0.7 * fs, y + i * hh, 0, 0, 0);
            }
        }
    } else if (o->checks[XC_CHANNEL] && im->nslices > 1) {
        char spec[160], lbl[220];
        format_spectral(im, f->shown_slice, spec, sizeof(spec));
        if (spec[0]) snprintf(lbl, sizeof(lbl), "%s", spec);
        else snprintf(lbl, sizeof(lbl), "channel %ld", f->shown_slice + 1);
        double tw, th;
        x_set(LS, lbl, false, &tw, &th);
        cairo_set_source_rgba(cr, 1, 1, 1, 0.85);
        cairo_rectangle(cr, px0 + 0.4 * fs, py0 + 0.4 * fs, tw + 0.6 * fs, th + 0.3 * fs);
        cairo_fill(cr);
        cairo_set_source_rgb(cr, 0, 0, 0);
        x_text(cr, LS, lbl, false, px0 + 0.7 * fs, py0 + 0.55 * fs, 0, 0, 0);
    }

    /* restoring beam */
    if (o->checks[XC_BEAM] && im->bmaj_arcsec > 0 && im->bmin_arcsec > 0 && im->has_wcs) {
        double det = im->cd11 * im->cd22 - im->cd12 * im->cd21;
        double pa = im->bpa_deg * (M_PI / 180.0);
        double a = 0.5 * im->bmaj_arcsec / 3600.0, b = 0.5 * im->bmin_arcsec / 3600.0;
        double wu[2] = {a * sin(pa), a * cos(pa)}, wv[2] = {b * cos(pa), -b * sin(pa)};
        double su[2] = {(im->cd22 * wu[0] - im->cd12 * wu[1]) / det * xf.s, -(-im->cd21 * wu[0] + im->cd11 * wu[1]) / det * xf.s};
        double sv[2] = {(im->cd22 * wv[0] - im->cd12 * wv[1]) / det * xf.s, -(-im->cd21 * wv[0] + im->cd11 * wv[1]) / det * xf.s};
        double R = fmax(hypot(su[0], su[1]), hypot(sv[0], sv[1]));
        if (R >= 0.4 && R < fmin(pw, ph) / 4.0) {
            double bp = 0.3 * fs + 1.0, box = 2 * R + 2 * bp;
            double bx = px0 + 0.4 * fs, by = py0 + ph - 0.4 * fs - box;
            cairo_rectangle(cr, bx, by, box, box);
            cairo_set_source_rgb(cr, 1, 1, 1);
            cairo_fill_preserve(cr);
            cairo_set_source_rgb(cr, 0, 0, 0);
            cairo_set_line_width(cr, 0.4);
            cairo_stroke(cr);
            cairo_save(cr);
            cairo_translate(cr, bx + box / 2, by + box / 2);
            cairo_matrix_t m;
            cairo_matrix_init(&m, su[0], su[1], sv[0], sv[1], 0, 0);
            cairo_transform(cr, &m);
            cairo_new_path(cr);
            cairo_arc(cr, 0, 0, 1, 0, 2 * M_PI);
            cairo_restore(cr);
            cairo_set_source_rgb(cr, 0.6, 0.6, 0.6);
            cairo_fill_preserve(cr);
            cairo_set_source_rgb(cr, 0, 0, 0);
            cairo_set_line_width(cr, 0.5);
            cairo_stroke(cr);
        }
    }
    cairo_restore(cr);   /* end plot clip */

    /* ---- frame, ticks, labels ---- */
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_set_line_width(cr, lw_axes);
    cairo_rectangle(cr, px0, py0, pw, ph);
    cairo_stroke(cr);
    cairo_set_line_width(cr, 0.5);
    #define XPOS(p) (px0 + ((p) - cx0) / (cx1 - cx0) * pw)
    #define YPOS(p) (py0 + ph - ((p) - cy0) / (cy1 - cy0) * ph)
    for (int i = 0; i < tb.n; i++) { cairo_move_to(cr, XPOS(tb.pos[i]), py0 + ph); cairo_rel_line_to(cr, 0, tick); }
    for (int i = 0; i < tt.n; i++) { cairo_move_to(cr, XPOS(tt.pos[i]), py0); cairo_rel_line_to(cr, 0, -tick); }
    for (int i = 0; i < tl.n; i++) { cairo_move_to(cr, px0, YPOS(tl.pos[i])); cairo_rel_line_to(cr, -tick, 0); }
    for (int i = 0; i < tr.n; i++) { cairo_move_to(cr, px0 + pw, YPOS(tr.pos[i])); cairo_rel_line_to(cr, tick, 0); }
    cairo_stroke(cr);

    double last = -1e9;
    for (int i = 0; i < tb.n; i++) {          /* sorted by x along the sampled edge */
        double X = XPOS(tb.pos[i]);
        x_set(L, tb.lbl[i], true, &w, &h);
        double l0 = X - w / 2;
        if (l0 < last + 0.5 * fs) continue;
        x_text(cr, L, tb.lbl[i], true, X, py0 + ph + tick + pad, 0.5, 0.0, 0);
        last = X + w / 2;
    }
    last = 1e9;
    for (int i = 0; i < tl.n; i++) {          /* sampled bottom → top: Y decreasing */
        double Y = YPOS(tl.pos[i]);
        x_set(L, tl.lbl[i], true, &w, &h);
        if (Y + h / 2 > last - 0.2 * fs) continue;
        x_text(cr, L, tl.lbl[i], true, px0 - tick - pad, Y, 1.0, 0.5, 0);
        last = Y - h / 2;
    }
    #undef XPOS
    #undef YPOS
    x_text(cr, L, xtitle, false, px0 + pw / 2, py0 + ph + tick + pad + lab_h + pad, 0.5, 0.0, 0);
    x_text(cr, L, ytitle, false, px0 - tick - pad - left_w - pad, py0 + ph / 2, 0.5, 1.0, -M_PI / 2);
    if (o->title[0]) x_text(cr, LT, o->title, false, px0 + pw / 2, 0.4 * fs, 0.5, 0.0, 0);

    /* ---- colour bar ---- */
    if (o->checks[XC_CBAR]) {
        double bx = px0 + pw + 1.0 * fs, bw = 0.9 * fs;
        const int NG = 512;
        cairo_surface_t *grad = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1, NG);
        uint32_t *gp = (uint32_t *)cairo_image_surface_get_data(grad);
        int gs = cairo_image_surface_get_stride(grad) / 4;
        for (int r = 0; r < NG; r++) gp[(size_t)r * gs] = f->lut[(int)((1.0 - (double)r / (NG - 1)) * (LUT_SIZE - 1))];
        cairo_surface_mark_dirty(grad);
        cairo_save(cr);
        cairo_translate(cr, bx, py0);
        cairo_scale(cr, bw, ph / NG);
        cairo_set_source_surface(cr, grad, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
        cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
        cairo_rectangle(cr, 0, 0, 1, NG);
        cairo_fill(cr);
        cairo_restore(cr);
        cairo_surface_destroy(grad);
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_set_line_width(cr, 0.5);
        cairo_rectangle(cr, bx, py0, bw, ph);
        cairo_stroke(cr);
        double lastY = 1e9;
        for (int i = 0; i < nc; i++) {
            double Y = py0 + ph - (cvals[i] - dlo) / (dhi - dlo) * ph;
            cairo_move_to(cr, bx + bw, Y);
            cairo_rel_line_to(cr, tick, 0);
            cairo_stroke(cr);
            x_set(L, clbl[i], false, &w, &h);
            if (Y + h / 2 > lastY - 0.1 * fs) continue;
            x_text(cr, L, clbl[i], false, bx + bw + tick + pad, Y, 0.0, 0.5, 0);
            lastY = Y - h / 2;
        }
        x_text(cr, L, cunit, true, bx + bw + tick + pad + cb_w + pad, py0 + ph / 2, 0.5, 0.0, -M_PI / 2);
    }

    g_object_unref(L);
    g_object_unref(LS);
    g_object_unref(LT);
    cairo_destroy(cr);
    cairo_surface_destroy(img);

    bool ok = true;
    if (o->format == XO_PNG) {
        cairo_status_t st = cairo_surface_write_to_png(surf, path);
        if (st != CAIRO_STATUS_SUCCESS) {
            snprintf(err, elen, "Writing PNG failed: %s", cairo_status_to_string(st));
            ok = false;
        }
    } else {
        cairo_surface_finish(surf);
        if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
            snprintf(err, elen, "Writing PDF failed: %s", cairo_status_to_string(cairo_surface_status(surf)));
            ok = false;
        }
    }
    cairo_surface_destroy(surf);
    return ok;
}

/* ---- export dialog ---- */
static const char *kExportCheckNames[N_XCHECKS] = {
    "Colour bar", "Restoring beam", "Regions", "Region labels", "Contours", "Coordinate grid", "Channel / frequency label",
    "Vectors",
};

static void xo_defaults(AppState *app) {
    ExportOpts *o = &app->xo;
    memset(o, 0, sizeof(*o));
    o->format = XO_PDF;
    o->width_cm = 12.0;
    o->dpi = 300;
    o->font_pt = 9;
    o->checks[XC_CBAR] = o->checks[XC_BEAM] = o->checks[XC_REGIONS] = o->checks[XC_CHANNEL] = true;
    app->xo_init = true;
}

static void on_xo_format_changed(GObject *obj, GParamSpec *ps, gpointer u) {
    (void)obj; (void)ps;
    AppState *app = u;
    gtk_widget_set_sensitive(app->xo_dpi, gtk_drop_down_get_selected(GTK_DROP_DOWN(app->xo_fmt)) == XO_PNG);
}

static void xo_read_widgets(AppState *app) {
    ExportOpts *o = &app->xo;
    o->format = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(app->xo_fmt));
    o->width_cm = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->xo_width));
    o->dpi = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->xo_dpi));
    o->font_pt = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->xo_fsize));
    o->font_family = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(app->xo_font));
    snprintf(o->title, sizeof(o->title), "%s", gtk_editable_get_text(GTK_EDITABLE(app->xo_title)));
    for (int i = 0; i < N_XCHECKS; i++) o->checks[i] = gtk_check_button_get_active(GTK_CHECK_BUTTON(app->xo_checks[i]));
}

static char *xo_default_name(const Frame *f, int format) {
    char *b = g_path_get_basename(f->img.filepath);
    static const char *exts[] = {".fits.gz", ".fits.fz", ".fits", ".fit", ".fts"};
    char lower[512];
    str_lower(b, lower, sizeof(lower));
    for (size_t i = 0; i < G_N_ELEMENTS(exts); i++) {
        size_t L = strlen(lower), E = strlen(exts[i]);
        if (L > E && strcmp(lower + L - E, exts[i]) == 0) { b[L - E] = '\0'; break; }
    }
    char *name = f->img.nslices > 1
        ? g_strdup_printf("%s_ch%03ld.%s", b, f->shown_slice + 1, format == XO_PNG ? "png" : "pdf")
        : g_strdup_printf("%s.%s", b, format == XO_PNG ? "png" : "pdf");
    g_free(b);
    return name;
}

static void on_xo_save_finish(GObject *src, GAsyncResult *res, gpointer u) {
    AppState *app = u;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path) return;
    const char *ext = app->xo.format == XO_PNG ? ".png" : ".pdf";
    char lower[PATH_MAX];
    str_lower(path, lower, sizeof(lower));
    size_t L = strlen(lower);
    char *final = (L >= 4 && strcmp(lower + L - 4, ext) == 0) ? g_strdup(path) : g_strconcat(path, ext, NULL);
    g_free(path);

    char err[256] = {0};
    if (export_figure(app->cur, &app->xo, final, err, sizeof(err))) {
        char *bn = g_path_get_basename(final);
        char msg[600];
        snprintf(msg, sizeof(msg), "Figure written: %s", bn);
        gtk_label_set_text(GTK_LABEL(app->st_hint), msg);
        g_free(bn);
        if (app->xo_win) gtk_window_destroy(GTK_WINDOW(app->xo_win));
    } else {
        show_alert(GTK_WINDOW(app->xo_win ? app->xo_win : app->window), "Export failed", err);
    }
    g_free(final);
}

static void on_xo_export(GtkButton *b, gpointer u) {
    (void)b;
    AppState *app = u;
    if (!app->cur->data) return;
    xo_read_widgets(app);
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, app->xo.format == XO_PNG ? "Export Figure as PNG" : "Export Figure as PDF");
    char *name = xo_default_name(app->cur, app->xo.format);
    gtk_file_dialog_set_initial_name(dlg, name);
    g_free(name);
    char *dir = g_path_get_dirname(app->cur->img.filepath);
    GFile *gdir = g_file_new_for_path(dir);
    gtk_file_dialog_set_initial_folder(dlg, gdir);
    g_object_unref(gdir);
    g_free(dir);
    gtk_file_dialog_save(dlg, GTK_WINDOW(app->xo_win), NULL, on_xo_save_finish, app);
    g_object_unref(dlg);
}

static void on_xo_cancel(GtkButton *b, gpointer u) { (void)b; gtk_window_destroy(GTK_WINDOW(((AppState *)u)->xo_win)); }
static void on_xo_destroy(GtkWidget *w, gpointer u) { (void)w; ((AppState *)u)->xo_win = NULL; }

void on_export_fig_clicked(GtkButton *btn, gpointer u) {
    (void)btn;
    AppState *app = u;
    if (!app->cur->data) {
        show_alert(GTK_WINDOW(app->window), "No FITS loaded", "Open a FITS image first.");
        return;
    }
    if (app->xo_win) { gtk_window_present(GTK_WINDOW(app->xo_win)); return; }
    if (!app->xo_init) xo_defaults(app);
    ExportOpts *o = &app->xo;
    o->checks[XC_CONTOURS] = app->cur->cont_on;
    o->checks[XC_VECTORS] = app->cur->vec && app->cur->vec->on;

    GtkWidget *win = gtk_window_new();
    add_close_keys(win);
    app->xo_win = win;
    g_signal_connect(win, "destroy", G_CALLBACK(on_xo_destroy), app);
    gtk_window_set_title(GTK_WINDOW(win), "Export Figure");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);
    gtk_window_set_resizable(GTK_WINDOW(win), FALSE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 14);
    gtk_widget_set_margin_bottom(box, 14);

    GtkWidget *g = grid_new();
    static const char *fmts[] = {"PDF (vector)", "PNG (raster)", NULL};
    app->xo_fmt = gtk_drop_down_new_from_strings(fmts);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(app->xo_fmt), (guint)o->format);
    labeled(g, 0, "Format", app->xo_fmt);

    app->xo_width = gtk_spin_button_new_with_range(3.0, 60.0, 0.1);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(app->xo_width), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->xo_width), o->width_cm);
    gtk_widget_set_tooltip_text(app->xo_width, "Figure width. A&A: 8.8 cm (one column), 17 cm (two columns); MNRAS: 8.4 / 17.4 cm");
    GtkWidget *wrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_hexpand(app->xo_width, TRUE);
    gtk_box_append(GTK_BOX(wrow), app->xo_width);
    gtk_box_append(GTK_BOX(wrow), gtk_label_new("cm"));
    labeled(g, 1, "Width", wrow);

    app->xo_dpi = gtk_spin_button_new_with_range(72, 1200, 50);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->xo_dpi), o->dpi);
    GtkWidget *drow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_hexpand(app->xo_dpi, TRUE);
    gtk_box_append(GTK_BOX(drow), app->xo_dpi);
    gtk_box_append(GTK_BOX(drow), gtk_label_new("dpi"));
    labeled(g, 2, "Resolution", drow);

    static const char *fonts[] = {"Sans-serif", "Serif", NULL};
    app->xo_font = gtk_drop_down_new_from_strings(fonts);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(app->xo_font), (guint)o->font_family);
    app->xo_fsize = gtk_spin_button_new_with_range(5, 24, 0.5);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(app->xo_fsize), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->xo_fsize), o->font_pt);
    GtkWidget *frow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_hexpand(app->xo_font, TRUE);
    gtk_box_append(GTK_BOX(frow), app->xo_font);
    gtk_box_append(GTK_BOX(frow), app->xo_fsize);
    gtk_box_append(GTK_BOX(frow), gtk_label_new("pt"));
    labeled(g, 3, "Font", frow);

    app->xo_title = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(app->xo_title), "none");
    gtk_editable_set_text(GTK_EDITABLE(app->xo_title), o->title);
    labeled(g, 4, "Title", app->xo_title);
    gtk_box_append(GTK_BOX(box), g);

    GtkWidget *cg = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(cg), 2);
    gtk_grid_set_column_spacing(GTK_GRID(cg), 18);
    for (int i = 0; i < N_XCHECKS; i++) {
        app->xo_checks[i] = gtk_check_button_new_with_label(kExportCheckNames[i]);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(app->xo_checks[i]), o->checks[i]);
        gtk_grid_attach(GTK_GRID(cg), app->xo_checks[i], i % 2, i / 2, 1, 1);
    }
    if (app->cur->img.nslices <= 1) gtk_widget_set_sensitive(app->xo_checks[XC_CHANNEL], FALSE);
    gtk_box_append(GTK_BOX(box), cg);

    GtkWidget *note = gtk_label_new("Exports the visible area of the current frame with its colour scale "
                                    "and contour settings. PDF keeps axes, contours and regions as vectors.");
    gtk_label_set_wrap(GTK_LABEL(note), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(note), 52);
    gtk_label_set_xalign(GTK_LABEL(note), 0.0);
    gtk_widget_add_css_class(note, "hint");
    gtk_box_append(GTK_BOX(box), note);

    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(brow, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(brow), button("Cancel", NULL, G_CALLBACK(on_xo_cancel), app));
    GtkWidget *ok = button("Export…", NULL, G_CALLBACK(on_xo_export), app);
    gtk_widget_add_css_class(ok, "suggested-action");
    gtk_box_append(GTK_BOX(brow), ok);
    gtk_box_append(GTK_BOX(box), brow);

    g_signal_connect(app->xo_fmt, "notify::selected", G_CALLBACK(on_xo_format_changed), app);
    on_xo_format_changed(NULL, NULL, app);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

