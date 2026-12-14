/* regions.c — Region geometry, sub-pixel photometry and pixel statistics. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * DS9 Region geometry & sub-pixel radio flux photometry
 * ------------------------------------------------------------------------- */
/* n equal rings between rin and rout */
void annulus_set_equal(DS9Region *r, double rin, double rout, int n) {
    if (n < 1) n = 1;
    if (n > MAX_ANN_RADII - 1) n = MAX_ANN_RADII - 1;
    r->ann_n = n + 1;
    for (int i = 0; i <= n; i++) r->ann_r[i] = rin + (rout - rin) * i / n;
    r->r1 = rin;
    r->r2 = rout;
}

void region_prepare(DS9Region *reg) {
    double a = reg->angle_deg * (M_PI / 180.0);
    reg->ca = cos(a);
    reg->sa = sin(a);
}

/* Line region: midpoint (cx, cy), half-length r1, angle_deg from the image x axis */
void line_ends(const DS9Region *r, double *x0, double *y0, double *x1, double *y1) {
    double a = r->angle_deg * (M_PI / 180.0), c = cos(a) * r->r1, s = sin(a) * r->r1;
    *x0 = r->cx - c; *y0 = r->cy - s;
    *x1 = r->cx + c; *y1 = r->cy + s;
}

void line_set_ends(DS9Region *r, double x0, double y0, double x1, double y1) {
    r->cx = 0.5 * (x0 + x1);
    r->cy = 0.5 * (y0 + y1);
    r->r1 = 0.5 * hypot(x1 - x0, y1 - y0);
    r->r2 = 0;
    r->angle_deg = (x1 != x0 || y1 != y0) ? atan2(y1 - y0, x1 - x0) * (180.0 / M_PI) : 0.0;
}

/* Distance (pixels) from (x, y) to a segment; *t = position along it (0..1) */
double seg_dist(double x, double y, double x0, double y0, double x1, double y1, double *t) {
    double dx = x1 - x0, dy = y1 - y0, L2 = dx * dx + dy * dy, u = 0;
    if (L2 > 0) u = fmax(0.0, fmin(1.0, ((x - x0) * dx + (y - y0) * dy) / L2));
    if (t) *t = u;
    return hypot(x - (x0 + u * dx), y - (y0 + u * dy));
}

bool point_in_region(const DS9Region *reg, double x, double y) {
    if (reg->type == REG_LINE) return false;            /* a line has no area */
    if (reg->type == REG_CIRCLE) {
        double dx = x - reg->cx, dy = y - reg->cy;
        return (dx * dx + dy * dy) <= (reg->r1 * reg->r1);
    } else if (reg->type == REG_ANNULUS) {
        if (reg->ann_n < 2) return false;
        double d = hypot(x - reg->cx, y - reg->cy);       /* same test as the radial-profile rings */
        return d >= reg->ann_r[0] && d <= reg->ann_r[reg->ann_n - 1];
    } else if (reg->type == REG_ELLIPSE || reg->type == REG_RECT) {
        double dx = x - reg->cx, dy = y - reg->cy;
        double ux = dx * reg->ca + dy * reg->sa;
        double uy = -dx * reg->sa + dy * reg->ca;
        if (reg->type == REG_ELLIPSE) {
            if (reg->r1 <= 0.0 || reg->r2 <= 0.0) return false;
            return ((ux * ux) / (reg->r1 * reg->r1) + (uy * uy) / (reg->r2 * reg->r2)) <= 1.0;
        }
        return (fabs(ux) <= reg->r1) && (fabs(uy) <= reg->r2);
    } else if (reg->type == REG_POLYGON && reg->poly_n >= 3) {
        bool inside = false;
        for (int i = 0, j = reg->poly_n - 1; i < reg->poly_n; j = i++) {
            double xi = reg->poly_x[i], yi = reg->poly_y[i];
            double xj = reg->poly_x[j], yj = reg->poly_y[j];
            bool intersect = ((yi > y) != (yj > y)) &&
                             (x < (xj - xi) * (y - yi) / ((yj - yi) + 1e-15) + xi);
            if (intersect) inside = !inside;
        }
        return inside;
    }
    return false;
}

bool region_bbox(const DS9Region *reg, long w, long h,
                 long *x0, long *x1, long *y0, long *y1) {
    double min_x = 0, max_x = 0, min_y = 0, max_y = 0;
    if (reg->type == REG_CIRCLE || reg->type == REG_ANNULUS) {
        double R = reg->type == REG_ANNULUS ? (reg->ann_n > 0 ? reg->ann_r[reg->ann_n - 1] : 0) : reg->r1;
        min_x = reg->cx - R; max_x = reg->cx + R;
        min_y = reg->cy - R; max_y = reg->cy + R;
    } else if (reg->type == REG_ELLIPSE || reg->type == REG_RECT) {
        double r_bound = hypot(reg->r1, reg->r2);
        min_x = reg->cx - r_bound; max_x = reg->cx + r_bound;
        min_y = reg->cy - r_bound; max_y = reg->cy + r_bound;
    } else if (reg->type == REG_LINE) {
        double ax, ay, bx, by;
        line_ends(reg, &ax, &ay, &bx, &by);
        min_x = fmin(ax, bx); max_x = fmax(ax, bx);
        min_y = fmin(ay, by); max_y = fmax(ay, by);
    } else if (reg->type == REG_POLYGON && reg->poly_n > 0) {
        min_x = max_x = reg->poly_x[0];
        min_y = max_y = reg->poly_y[0];
        for (int i = 1; i < reg->poly_n; i++) {
            min_x = fmin(min_x, reg->poly_x[i]); max_x = fmax(max_x, reg->poly_x[i]);
            min_y = fmin(min_y, reg->poly_y[i]); max_y = fmax(max_y, reg->poly_y[i]);
        }
    }
    *x0 = (long)fmax(0, floor(min_x - 1.0));
    *x1 = (long)fmin(w - 1, ceil(max_x + 1.0));
    *y0 = (long)fmax(0, floor(min_y - 1.0));
    *y1 = (long)fmin(h - 1, ceil(max_y + 1.0));
    return *x0 <= *x1 && *y0 <= *y1;
}

void fmt_noise(double value, const FITSImage *img, char *buf, size_t n) {
    char suffix[48] = "";
    double f;
    int per;
    if (!unit_in_mjy(img)) {                                           /* K, ADU, MJy/sr, … */
        snprintf(buf, n, "%.4g%s%.40s", value, img->bunit[0] ? " " : "", img->bunit);
        return;
    }
    unit_parse(img->bunit, &f, &per, suffix, sizeof suffix);
    const char *pu = per == PER_BEAM ? "/beam" : per == PER_PIXEL ? "/pixel" : per == PER_SR ? "/sr" :
                     per == PER_ARCSEC2 ? "/arcsec²" : "";
    double mjy = value * f;
    if (mjy > 0.0 && mjy < 1.0) snprintf(buf, n, "%.2f µJy%s%s", mjy * 1000.0, pu, suffix);
    else snprintf(buf, n, "%.4g mJy%s%s", mjy, pu, suffix);
}

/* ---- region statistics helpers ---- */

/* k-th smallest (0-based) by Hoare selection; partially reorders a[]. Values must be finite. */
static float qselect(float *a, long n, long k) {
    long lo = 0, hi = n - 1;
    while (lo < hi) {
        float pivot = a[lo + (hi - lo) / 2];
        long i = lo, j = hi;
        while (i <= j) {
            while (a[i] < pivot) i++;
            while (a[j] > pivot) j--;
            if (i <= j) { float t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; }
        }
        if (k <= j) hi = j;
        else if (k >= i) lo = i;
        else return a[k];
    }
    return a[k];
}

/* Median like numpy (mean of the two middle values for even n); reorders a[] */
static double median_inplace(float *a, long n) {
    if (n <= 0) return NAN;
    float upper = qselect(a, n, n / 2);
    if (n % 2) return upper;
    float lower = a[0];                       /* after selection a[0..n/2-1] <= upper */
    for (long i = 1; i < n / 2; i++) if (a[i] > lower) lower = a[i];
    return 0.5 * ((double)lower + (double)upper);
}

/* Sample statistics (std/var with ddof = 1, like CASA imstat); reorders v[] */
void pix_stats(float *v, long n, PixStats *ps) {
    ps->n = n;
    if (n <= 0) { ps->mean = ps->std = ps->var = ps->median = ps->min = ps->max = NAN; return; }
    double s = 0.0, mn = INFINITY, mx = -INFINITY;
    for (long i = 0; i < n; i++) { s += v[i]; if (v[i] < mn) mn = v[i]; if (v[i] > mx) mx = v[i]; }
    double mean = s / (double)n, ss = 0.0;
    for (long i = 0; i < n; i++) { double d = v[i] - mean; ss += d * d; }
    ps->mean = mean;
    ps->var = n > 1 ? ss / (double)(n - 1) : 0.0;
    ps->std = sqrt(ps->var);
    ps->min = mn;
    ps->max = mx;
    ps->median = median_inplace(v, n);
}

/* Geometric area in pixels² */
double region_area_pix(const DS9Region *r) {
    switch (r->type) {
    case REG_CIRCLE: return M_PI * r->r1 * r->r1;
    case REG_ANNULUS: {
        double a = r->ann_n > 1 ? r->ann_r[0] : 0, b = r->ann_n > 1 ? r->ann_r[r->ann_n - 1] : 0;
        return M_PI * (b * b - a * a);
    }
    case REG_ELLIPSE: return M_PI * r->r1 * r->r2;
    case REG_RECT: return 4.0 * r->r1 * r->r2;
    case REG_LINE: return 0.0;
    case REG_POLYGON: {
        double a = 0.0;
        for (int i = 0, j = r->poly_n - 1; i < r->poly_n; j = i++)
            a += r->poly_x[j] * r->poly_y[i] - r->poly_x[i] * r->poly_y[j];
        return fabs(0.5 * a);
    }
    }
    return 0.0;
}

/* Centre in pixel coords (area centroid for polygons) */
void region_centre(const DS9Region *r, double *cx, double *cy) {
    *cx = r->cx;
    *cy = r->cy;
    if (r->type != REG_POLYGON || r->poly_n < 3) return;
    double a = 0.0, sx = 0.0, sy = 0.0, mx = 0.0, my = 0.0;
    for (int i = 0, j = r->poly_n - 1; i < r->poly_n; j = i++) {
        double cr = r->poly_x[j] * r->poly_y[i] - r->poly_x[i] * r->poly_y[j];
        a += cr;
        sx += (r->poly_x[j] + r->poly_x[i]) * cr;
        sy += (r->poly_y[j] + r->poly_y[i]) * cr;
        mx += r->poly_x[i];
        my += r->poly_y[i];
    }
    if (fabs(a) > 1e-9) { *cx = sx / (3.0 * a); *cy = sy / (3.0 * a); }
    else { *cx = mx / r->poly_n; *cy = my / r->poly_n; }
}

/* Centre as text: lon/lat strings (sexagesimal or galactic degrees) and degrees. False without WCS. */
bool region_world(const FITSImage *im, const DS9Region *r, char *a, size_t na, char *b, size_t nb,
                  double *lon_deg, double *lat_deg) {
    double cx, cy, lon, lat;
    region_centre(r, &cx, &cy);
    if (!pix_to_world(im, cx, cy, &lon, &lat)) {
        snprintf(a, na, "%.2f", cx + 1.0);
        snprintf(b, nb, "%.2f", cy + 1.0);
        if (lon_deg) *lon_deg = NAN;
        if (lat_deg) *lat_deg = NAN;
        return false;
    }
    if (im->is_galactic) {
        snprintf(a, na, "%.5f°", lon);
        snprintf(b, nb, "%+.5f°", lat);
    } else {
        format_sexagesimal(lon, lat, a, na, b, nb);
    }
    if (lon_deg) *lon_deg = lon;
    if (lat_deg) *lat_deg = lat;
    return true;
}

static void fmt_len(const FITSImage *im, double px, char *buf, size_t n) {
    if (im->has_wcs) fmt_angle_arcsec(px * pixel_scale_arcsec(im), buf, n);
    else snprintf(buf, n, "%.1f px", px);
}

void fmt_region_size(const FITSImage *im, const DS9Region *r, char *buf, size_t n) {
    char a[32], b[32];
    switch (r->type) {
    case REG_CIRCLE:
        fmt_len(im, r->r1, a, sizeof(a));
        snprintf(buf, n, "radius %s", a);
        break;
    case REG_ANNULUS:
        if (r->ann_n > 1 && r->ann_r[0] > 0) fmt_len(im, r->ann_r[0], a, sizeof(a));
        else snprintf(a, sizeof(a), "%s", im->has_wcs ? "0″" : "0 px");
        fmt_len(im, r->ann_n > 1 ? r->ann_r[r->ann_n - 1] : 0, b, sizeof(b));
        snprintf(buf, n, "radii %s – %s, %d ring%s", a, b, r->ann_n - 1, r->ann_n == 2 ? "" : "s");
        break;
    case REG_ELLIPSE:
        fmt_len(im, r->r1, a, sizeof(a));
        fmt_len(im, r->r2, b, sizeof(b));
        snprintf(buf, n, "semi-axes %s × %s, θ %.1f°", a, b, r->angle_deg);
        break;
    case REG_RECT:
        fmt_len(im, 2.0 * r->r1, a, sizeof(a));
        fmt_len(im, 2.0 * r->r2, b, sizeof(b));
        snprintf(buf, n, "%s × %s, θ %.1f°", a, b, r->angle_deg);
        break;
    case REG_LINE:
        fmt_len(im, 2.0 * r->r1, a, sizeof(a));
        snprintf(buf, n, "length %s, θ %.1f°", a, r->angle_deg);
        break;
    case REG_POLYGON: {
        double mnx = INFINITY, mxx = -INFINITY, mny = INFINITY, mxy = -INFINITY;
        for (int i = 0; i < r->poly_n; i++) {
            mnx = fmin(mnx, r->poly_x[i]); mxx = fmax(mxx, r->poly_x[i]);
            mny = fmin(mny, r->poly_y[i]); mxy = fmax(mxy, r->poly_y[i]);
        }
        fmt_len(im, mxx - mnx, a, sizeof(a));
        fmt_len(im, mxy - mny, b, sizeof(b));
        snprintf(buf, n, "%d vertices, extent %s × %s", r->poly_n, a, b);
        break;
    }
    }
}

/* Unit for pixel statistics: Jy-based images in mJy (like the Peak column), others in BUNIT */
void stat_unit(const FITSImage *im, double *scale, char *label, size_t n) {
    char lower[64];
    str_lower(im->bunit, lower, sizeof(lower));
    char *p = strstr(lower, "jy");
    if (!p || !unit_in_mjy(im)) { *scale = 1.0; snprintf(label, n, "%s", im->bunit); return; }
    *scale = unit_to_mjy_factor(im);
    snprintf(label, n, "mJy%s", im->bunit + (p - lower) + 2);
}

void recalc_fluxes(Frame *f) {
    AppState *app = f->app;
    if (!f->data) return;
    bool is_cur = (f == app->cur);

    FluxUnits fu;
    flux_units(f, &fu);
    double ppb = fu.ppb, npb = fu.npb;
    char buf[160];
    if (is_cur) {
        if (isfinite(npb)) snprintf(buf, sizeof(buf), "%.2f", npb);
        else snprintf(buf, sizeof(buf), "— (no beam)");
        gtk_label_set_text(GTK_LABEL(app->inf_ppb), buf);
        update_reg_footnote(app);
    }

    double to_mjy = fu.to_mjy;
    long w = f->img.width, h = f->img.height;
    const float *data = f->data;

    for (int r = 0; r < f->num_regions; r++) region_prepare(&f->regions[r]);

    /* 1. Background mean and RMS from Background regions */
    double bg_sum = 0.0, bg_sumsq = 0.0;
    long bg_count = 0;
    for (int r = 0; r < f->num_regions; r++) {
        DS9Region *reg = &f->regions[r];
        if (reg->role != ROLE_BACKGROUND) continue;
        long x0, x1, y0, y1;
        if (!region_bbox(reg, w, h, &x0, &x1, &y0, &y1)) continue;
        for (long y = y0; y <= y1; y++) {
            for (long x = x0; x <= x1; x++) {
                double val = data[(size_t)y * w + x];
                if (isfinite(val) && point_in_region(reg, (double)x, (double)y)) {
                    bg_sum += val;
                    bg_sumsq += val * val;
                    bg_count++;
                }
            }
        }
    }

    double bg_mean = 0.0, bg_rms = 0.0;
    const char *rms_src = "clipped rms, plane";
    if (bg_count > 2) {
        bg_mean = bg_sum / (double)bg_count;
        double var = (bg_sumsq - (bg_sum * bg_sum) / (double)bg_count) / (double)(bg_count - 1);
        bg_rms = sqrt(fmax(0.0, var));
        rms_src = "bkg regions";
    } else if (f->stats) {
        bg_rms = f->stats->clip_rms > 0.0 ? f->stats->clip_rms : f->stats->mad_sigma;
    }

    if (is_cur) {
        char nb[64];
        fmt_noise(bg_rms, &f->img, nb, sizeof(nb));
        snprintf(buf, sizeof(buf), "%s  (%s)", nb, rms_src);
        gtk_label_set_text(GTK_LABEL(app->inf_rms), buf);
    }

    /* 2. Integrate flux density with 4x4 sub-pixel supersampling per region,
     *    and collect pixel-centre values for the region statistics */
    static float *stat_buf = NULL;
    static size_t stat_cap = 0;
    bool apply_bg_sub = gtk_check_button_get_active(GTK_CHECK_BUTTON(app->bg_sub_check));

    for (int r = 0; r < f->num_regions; r++) {
        DS9Region *reg = &f->regions[r];
        long x0, x1, y0, y1;
        reg->valid = false;
        if (reg->type == REG_LINE) {          /* no area: no flux or pixel statistics */
            reg->npix = 0;
            reg->st_mean = reg->st_std = reg->st_var = reg->st_median = reg->st_min = reg->st_max = NAN;
            continue;
        }
        if (!region_bbox(reg, w, h, &x0, &x1, &y0, &y1)) continue;

        double eff_pixels = 0.0, weighted_sum = 0.0, peak_val = -INFINITY;
        bool has_valid = false;
        double sub = (apply_bg_sub && reg->role == ROLE_SOURCE) ? bg_mean : 0.0;
        size_t need = (size_t)(x1 - x0 + 1) * (size_t)(y1 - y0 + 1);
        if (need > stat_cap) {
            float *nb = realloc(stat_buf, need * sizeof(float));
            if (nb) { stat_buf = nb; stat_cap = need; }
        }
        long nst = 0;

        for (long y = y0; y <= y1; y++) {
            for (long x = x0; x <= x1; x++) {
                double val = data[(size_t)y * w + x];
                if (!isfinite(val)) continue;                  /* NaN / Inf pixels never count */
                if ((size_t)nst < stat_cap && point_in_region(reg, (double)x, (double)y)) stat_buf[nst++] = (float)val;
                int sub_in = 0;
                for (int sy = 0; sy < 4; sy++) {
                    double py = (double)y - 0.5 + (sy + 0.5) * 0.25;
                    for (int sx = 0; sx < 4; sx++) {
                        double px = (double)x - 0.5 + (sx + 0.5) * 0.25;
                        if (point_in_region(reg, px, py)) sub_in++;
                    }
                }
                if (sub_in > 0) {
                    double weight = sub_in / 16.0;
                    double sub_v = val - sub;
                    eff_pixels += weight;
                    weighted_sum += weight * sub_v;
                    if (sub_v > peak_val) peak_val = sub_v;
                    has_valid = true;
                }
            }
        }

        PixStats ps;
        pix_stats(stat_buf, nst, &ps);
        reg->npix = ps.n;
        reg->st_mean = ps.mean; reg->st_std = ps.std; reg->st_var = ps.var;
        reg->st_median = ps.median; reg->st_min = ps.min; reg->st_max = ps.max;

        reg->valid = has_valid;
        if (has_valid) {
            reg->n_beams = eff_pixels / npb;
            reg->peak_mjy_bm = peak_val * (unit_in_mjy(&f->img) ? to_mjy : 1.0);   /* in the statistics unit */
            if (!fu.ok) {
                reg->flux_mjy = reg->flux_err_stat_mjy = reg->flux_err_cal_mjy = reg->flux_err_mjy = NAN;
                continue;
            }
            reg->flux_mjy = (weighted_sum / ppb) * to_mjy;
            /* σ_S = σ/ppb × √(N_pix × N_corr), N_corr = beam area in pixels (1 if no beam):
             * for Jy/beam this is σ √N_beams */
            if (fu.per == PER_BEAM) reg->flux_err_stat_mjy = (bg_rms * sqrt(fmax(0.0, reg->n_beams))) * to_mjy;
            else reg->flux_err_stat_mjy = bg_rms / ppb * sqrt(fmax(0.0, eff_pixels * (isfinite(npb) ? npb : 1.0))) * to_mjy;
            reg->flux_err_cal_mjy = app->cal_frac * fabs(reg->flux_mjy);
            reg->flux_err_mjy = hypot(reg->flux_err_stat_mjy, reg->flux_err_cal_mjy);
        }
    }

    if (is_cur) refresh_region_list(app);
}

void recalc_all_frames(AppState *app) {
    for (int i = 0; i < app->nframes; i++) recalc_fluxes(&app->frames[app->order[i]]);
}

