/* win_spectrum.c — Region spectrum window (cubes). */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * Region spectrum for cubes (surface brightness / flux / peak vs spectral axis)
 *
 * A background thread reads only the region's bounding box (plus a margin for
 * the local noise) from every channel with fits_read_subset. Noise per channel:
 * background regions if any, otherwise the findrms() clipped rms of the pixels
 * around the region inside that box.
 * ------------------------------------------------------------------------- */
enum { SQ_MEAN = 0, SQ_MEDIAN, SQ_PEAK, SQ_FLUX, N_SQ };
enum { XM_NATIVE = 0, XM_VELO, XM_CHAN };
enum { SPK_NONE = 0, SPK_FREQ, SPK_VEL, SPK_FDEP, SPK_STOKES, SPK_OTHER };

static int spec_kind(const FITSImage *im) {
    if (!im->has_spec) return SPK_NONE;
    const char *ct = im->spec_ctype;
    if (strncmp(ct, "FREQ", 4) == 0) return SPK_FREQ;
    if (strncmp(ct, "VRAD", 4) == 0 || strncmp(ct, "VELO", 4) == 0 || strncmp(ct, "VOPT", 4) == 0 ||
        strncmp(ct, "FELO", 4) == 0 || strncmp(ct, "ZOPT", 4) == 0) return SPK_VEL;
    if (strncmp(ct, "FDEP", 4) == 0 || strncmp(ct, "FARADAY", 7) == 0 || strncmp(ct, "PHI", 3) == 0 ||
        strcmp(ct, "RM") == 0 || strncmp(ct, "RM-", 3) == 0) return SPK_FDEP;
    if (strncmp(ct, "STOKES", 6) == 0) return SPK_STOKES;
    return SPK_OTHER;
}

static double spec_raw(const FITSImage *im, long c) {
    return im->spec_crval + ((double)(c + 1) - im->spec_crpix) * im->spec_cdelt;
}

static double spec_hz(const FITSImage *im, long c) {
    char u[FLEN_VALUE];
    str_lower(im->spec_cunit, u, sizeof(u));
    double v = spec_raw(im, c);
    if (strcmp(u, "ghz") == 0) return v * 1e9;
    if (strcmp(u, "mhz") == 0) return v * 1e6;
    if (strcmp(u, "khz") == 0) return v * 1e3;
    return v;
}

static double spec_x(const SpecJob *j, int mode, long c) {
    const FITSImage *im = &j->img;
    if (mode == XM_CHAN) return (double)(c + 1);
    if (mode == XM_VELO) {
        if (j->kind == SPK_FREQ) return C_LIGHT_KMS * (1.0 - spec_hz(im, c) / im->restfreq);
        char u[FLEN_VALUE];
        str_lower(im->spec_cunit, u, sizeof(u));
        return strcmp(u, "km/s") == 0 ? spec_raw(im, c) : spec_raw(im, c) / 1000.0;
    }
    if (j->kind == SPK_FREQ) return spec_hz(im, c) / j->fscale;
    return spec_raw(im, c);
}

static void spec_xlabel(const SpecJob *j, int mode, char *buf, size_t n) {
    if (mode == XM_CHAN) snprintf(buf, n, "Channel");
    else if (mode == XM_VELO) snprintf(buf, n, "%s (km s<sup>−1</sup>)", j->kind == SPK_FREQ ? "Radio velocity" : "Velocity");
    else if (j->kind == SPK_FREQ) snprintf(buf, n, "Frequency (%s)", j->funit);
    else if (j->kind == SPK_FDEP) snprintf(buf, n, "Faraday depth φ (rad m<sup>−2</sup>)");
    else {
        char *e1 = g_markup_escape_text(j->img.spec_ctype, -1), *e2 = g_markup_escape_text(j->img.spec_cunit, -1);
        if (j->img.spec_cunit[0]) snprintf(buf, n, "%s (%s)", e1, e2);
        else snprintf(buf, n, "%s", e1);
        g_free(e1);
        g_free(e2);
    }
}

/* y value and 1σ error of quantity q at channel c, in display units */
static bool spec_y(const SpecJob *j, int q, long c, double *y, double *e) {
    const SpecPoint *p = &j->pts[c];
    if (!p->ok) return false;
    double nb = fmax(1.0, p->nbeams);
    switch (q) {
    case SQ_MEAN:   *y = p->mean * j->ysc;   *e = p->sigma / sqrt(nb) * j->ysc; break;
    case SQ_MEDIAN: *y = p->median * j->ysc; *e = 1.2533 * p->sigma / sqrt(nb) * j->ysc; break;
    case SQ_PEAK:   *y = p->maxv * j->ysc;   *e = p->sigma * j->ysc; break;
    default:        *y = p->flux;            *e = hypot(p->err_stat, p->err_cal); break;
    }
    return isfinite(*y);
}

static void spec_ylabel(const SpecJob *j, int q, bool markup, char *buf, size_t n) {
    static const char *names[] = {"Mean surface brightness", "Median surface brightness", "Peak surface brightness",
                                  "Integrated flux density"};
    char unit[96];
    if (q == SQ_FLUX) snprintf(unit, sizeof(unit), "%s", j->flux_unit);
    else if (markup && strcmp(j->yunit, "mJy/beam") == 0) snprintf(unit, sizeof(unit), "mJy beam<sup>−1</sup>");
    else snprintf(unit, sizeof(unit), "%s", j->yunit);
    snprintf(buf, n, "%s (%s)%s", names[q], unit, (j->bg_sub && j->nbkg) ? ", bkg-subtracted" : "");
}

static gpointer spec_thread(gpointer data) {
    SpecJob *j = data;
    const FITSImage *im = &j->img;
    const long W = im->width, H = im->height;
    fitsfile *fp = NULL;
    int st = 0;
    char tmp[FLEN_STATUS];

    g_mutex_lock(&g_fits_lock);
    if (fits_open_file(&fp, j->path, READONLY, &st) == 0) fits_movabs_hdu(fp, im->image_hdu, NULL, &st);
    if (st) {
        fits_get_errstatus(st, tmp);
        snprintf(j->err, sizeof(j->err), "%s", tmp);
        if (fp) { int s2 = 0; fits_close_file(fp, &s2); }
        g_mutex_unlock(&g_fits_lock);
        g_atomic_int_set(&j->failed, 1);
        return NULL;
    }
    g_mutex_unlock(&g_fits_lock);

    long rx0, rx1, ry0, ry1;
    region_prepare(&j->reg);
    if (!region_bbox(&j->reg, W, H, &rx0, &rx1, &ry0, &ry1)) {
        snprintf(j->err, sizeof(j->err), "The region lies outside the image.");
        g_atomic_int_set(&j->failed, 1);
        g_mutex_lock(&g_fits_lock); fits_close_file(fp, &st); g_mutex_unlock(&g_fits_lock);
        return NULL;
    }
    long rw = rx1 - rx0 + 1, rh = ry1 - ry0 + 1;
    /* noise box: region bbox + margin (≥ 8 beams), capped at 1200 px per side */
    double beam_px = (im->has_wcs && im->bmaj_arcsec > 0) ? im->bmaj_arcsec / pixel_scale_arcsec(im) : 3.0;
    long m = j->nbkg ? 0 : (long)fmax(fmax(rw, rh), 8.0 * beam_px);
    long ex0 = (long)fmax(0, rx0 - m), ex1 = (long)fmin(W - 1, rx1 + m);
    long ey0 = (long)fmax(0, ry0 - m), ey1 = (long)fmin(H - 1, ry1 + m);
    if (ex1 - ex0 + 1 > 1200 && rw <= 1200) { long s = (1200 - rw) / 2; ex0 = (long)fmax(0, rx0 - s); ex1 = (long)fmin(W - 1, ex0 + 1199); }
    if (ey1 - ey0 + 1 > 1200 && rh <= 1200) { long s = (1200 - rh) / 2; ey0 = (long)fmax(0, ry0 - s); ey1 = (long)fmin(H - 1, ey0 + 1199); }
    long ew = ex1 - ex0 + 1, eh = ey1 - ey0 + 1;

    /* region masks over its bbox: sub-pixel weight (0..16) and pixel-centre flag */
    unsigned char *wgt = malloc((size_t)rw * rh), *cen = malloc((size_t)rw * rh);
    float *buf = malloc((size_t)ew * eh * sizeof(float));
    float *vals = malloc((size_t)rw * rh * sizeof(float));
    const long NOISE_MAX = 40000;
    float *noise = malloc((size_t)NOISE_MAX * sizeof(float));
    /* background regions: bbox + centre mask */
    long (*bb)[4] = j->nbkg ? calloc((size_t)j->nbkg, sizeof(*bb)) : NULL;
    float **bbuf = j->nbkg ? calloc((size_t)j->nbkg, sizeof(float *)) : NULL;
    unsigned char **bcen = j->nbkg ? calloc((size_t)j->nbkg, sizeof(unsigned char *)) : NULL;
    bool ok = wgt && cen && buf && vals && noise && (!j->nbkg || (bb && bbuf && bcen));
    for (long y = ry0; ok && y <= ry1; y++)
        for (long x = rx0; x <= rx1; x++) {
            int s = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++)
                    if (point_in_region(&j->reg, x - 0.5 + (sx + 0.5) * 0.25, y - 0.5 + (sy + 0.5) * 0.25)) s++;
            size_t k = (size_t)(y - ry0) * rw + (x - rx0);
            wgt[k] = (unsigned char)s;
            cen[k] = point_in_region(&j->reg, x, y);
        }
    for (int b = 0; ok && b < j->nbkg; b++) {
        region_prepare(&j->bkg[b]);
        if (!region_bbox(&j->bkg[b], W, H, &bb[b][0], &bb[b][1], &bb[b][2], &bb[b][3])) { bb[b][0] = -1; continue; }
        long bw = bb[b][1] - bb[b][0] + 1, bh = bb[b][3] - bb[b][2] + 1;
        bbuf[b] = malloc((size_t)bw * bh * sizeof(float));
        bcen[b] = malloc((size_t)bw * bh);
        if (!bbuf[b] || !bcen[b]) { ok = false; break; }
        for (long y = bb[b][2]; y <= bb[b][3]; y++)
            for (long x = bb[b][0]; x <= bb[b][1]; x++)
                bcen[b][(size_t)(y - bb[b][2]) * bw + (x - bb[b][0])] = point_in_region(&j->bkg[b], x, y);
    }
    if (!ok) snprintf(j->err, sizeof(j->err), "Out of memory preparing the region masks.");
    snprintf(j->noise_src, sizeof(j->noise_src), "%s", j->nbkg ? "background regions" : "local clipped rms");

    long fpix[MAX_NAXIS], lpix[MAX_NAXIS], inc[MAX_NAXIS];
    for (int i = 0; i < MAX_NAXIS; i++) fpix[i] = lpix[i] = inc[i] = 1;
    float nul = NAN;
    int anyn = 0;

    for (long c = 0; ok && c < j->nchan; c++) {
        if (g_atomic_int_get(&j->cancel)) break;
        if (im->cube_axis >= 0) fpix[im->cube_axis] = lpix[im->cube_axis] = c + 1;
        if (im->stokes_axis >= 0 && im->stokes_axis != im->cube_axis) fpix[im->stokes_axis] = lpix[im->stokes_axis] = j->stokes + 1;
        g_mutex_lock(&g_fits_lock);
        fpix[0] = ex0 + 1; lpix[0] = ex1 + 1; fpix[1] = ey0 + 1; lpix[1] = ey1 + 1;
        fits_read_subset(fp, TFLOAT, fpix, lpix, inc, &nul, buf, &anyn, &st);
        for (int b = 0; !st && b < j->nbkg; b++) {
            if (bb[b][0] < 0) continue;
            fpix[0] = bb[b][0] + 1; lpix[0] = bb[b][1] + 1; fpix[1] = bb[b][2] + 1; lpix[1] = bb[b][3] + 1;
            fits_read_subset(fp, TFLOAT, fpix, lpix, inc, &nul, bbuf[b], &anyn, &st);
        }
        g_mutex_unlock(&g_fits_lock);
        if (st) {
            fits_get_errstatus(st, tmp);
            snprintf(j->err, sizeof(j->err), "Channel %ld: %s", c + 1, tmp);
            ok = false;
            break;
        }

        SpecPoint *p = &j->pts[c];
        /* noise and background level */
        double sigma = 0.0, bgmean = 0.0;
        if (j->nbkg) {
            double s = 0, ss = 0;
            long n = 0;
            for (int b = 0; b < j->nbkg; b++) {
                if (bb[b][0] < 0) continue;
                long bw = bb[b][1] - bb[b][0] + 1, bh = bb[b][3] - bb[b][2] + 1;
                for (long k = 0; k < bw * bh; k++) {
                    float v = bbuf[b][k];
                    if (bcen[b][k] && isfinite(v)) { s += v; ss += (double)v * v; n++; }
                }
            }
            if (n > 2) {
                bgmean = s / n;
                sigma = sqrt(fmax(0.0, (ss - s * s / n) / (n - 1)));
            }
        } else {
            long total = 0;
            for (long y = ey0; y <= ey1; y++)
                for (long x = ex0; x <= ex1; x++) {
                    bool in_r = x >= rx0 && x <= rx1 && y >= ry0 && y <= ry1 &&
                                (wgt[(size_t)(y - ry0) * rw + (x - rx0)] || cen[(size_t)(y - ry0) * rw + (x - rx0)]);
                    if (!in_r && isfinite(buf[(size_t)(y - ey0) * ew + (x - ex0)])) total++;
                }
            long stride = total > NOISE_MAX ? (total + NOISE_MAX - 1) / NOISE_MAX : 1, cnt = 0, nn = 0;
            for (long y = ey0; y <= ey1 && nn < NOISE_MAX; y++)
                for (long x = ex0; x <= ex1 && nn < NOISE_MAX; x++) {
                    bool in_r = x >= rx0 && x <= rx1 && y >= ry0 && y <= ry1 &&
                                (wgt[(size_t)(y - ry0) * rw + (x - rx0)] || cen[(size_t)(y - ry0) * rw + (x - rx0)]);
                    float v = buf[(size_t)(y - ey0) * ew + (x - ex0)];
                    if (in_r || !isfinite(v)) continue;
                    if (cnt++ % stride == 0) noise[nn++] = v;
                }
            if (nn >= 10) {
                qsort(noise, (size_t)nn, sizeof(float), cmp_float);
                sigma = findrms_sorted(noise, (size_t)nn);
            }
        }
        double sub = (j->bg_sub && j->nbkg) ? bgmean : 0.0;

        /* region: weighted flux + pixel-centre statistics */
        double eff = 0.0, wsum = 0.0;
        long n = 0;
        for (long y = ry0; y <= ry1; y++)
            for (long x = rx0; x <= rx1; x++) {
                size_t k = (size_t)(y - ry0) * rw + (x - rx0);
                float v = buf[(size_t)(y - ey0) * ew + (x - ex0)];
                if (!isfinite(v)) continue;
                if (wgt[k]) { double wt = wgt[k] / 16.0; eff += wt; wsum += wt * (v - sub); }
                if (cen[k]) vals[n++] = (float)(v - sub);
            }
        PixStats ps;
        pix_stats(vals, n, &ps);
        p->npix = n;
        p->mean = ps.mean; p->median = ps.median; p->std = ps.std; p->minv = ps.min; p->maxv = ps.max;
        double ppb = j->ppb_chan[c], npb = j->npb_chan[c];
        p->nbeams = eff / npb;
        p->flux = wsum / ppb * j->to_mjy;
        if (j->flux_per == PER_BEAM) p->err_stat = sigma * sqrt(fmax(0.0, p->nbeams)) * j->to_mjy;
        else p->err_stat = sigma / ppb * sqrt(fmax(0.0, eff * (isfinite(npb) ? npb : 1.0))) * j->to_mjy;
        p->err_cal = j->cal_frac * fabs(p->flux);
        p->sigma = sigma;
        p->bgmean = bgmean;
        p->ok = n > 0 && eff > 0;
        g_atomic_int_inc(&j->done);
    }
    if (!ok && j->err[0]) g_atomic_int_set(&j->failed, 1);

    g_mutex_lock(&g_fits_lock);
    int s2 = 0;
    fits_close_file(fp, &s2);
    g_mutex_unlock(&g_fits_lock);
    for (int b = 0; j->nbkg && b < j->nbkg; b++) { if (bbuf) free(bbuf[b]); if (bcen) free(bcen[b]); }
    free(bb); free(bbuf); free(bcen);
    free(wgt); free(cen); free(buf); free(vals); free(noise);
    return NULL;
}

static long spec_current_channel(const SpecJob *j) {
    const Frame *f = &j->app->frames[j->slot];
    return (f->in_use && f->file_gen == j->gen) ? f->shown_slice : -1;
}

/* print: white page, black ink, layout in points; screen: theme colours */
static void spec_plot(cairo_t *cr, SpecJob *j, double W, double H, bool print, const GdkRGBA *fgc) {
    int q = j->q_dd ? (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(j->q_dd)) : SQ_MEAN;
    int xm = j->x_dd ? j->xmodes[gtk_drop_down_get_selected(GTK_DROP_DOWN(j->x_dd))] : XM_NATIVE;
    bool errs = j->err_check ? gtk_check_button_get_active(GTK_CHECK_BUTTON(j->err_check)) : true;
    Plot P;
    plot_begin(&P, cr, print, fgc);

    long ndone = g_atomic_int_get(&j->done);
    long nmax = ndone < j->nchan ? ndone : j->nchan;
    double *xs = malloc(sizeof(double) * (size_t)(j->nchan + 1)), *ys = malloc(sizeof(double) * (size_t)(j->nchan + 1));
    double *es = malloc(sizeof(double) * (size_t)(j->nchan + 1));
    long *cs = malloc(sizeof(long) * (size_t)(j->nchan + 1));
    long np = 0;
    for (long c = 0; c < nmax; c++) {
        double y, e;
        if (!spec_y(j, q, c, &y, &e)) continue;
        xs[np] = spec_x(j, xm, c); ys[np] = y; es[np] = isfinite(e) ? e : 0.0; cs[np] = c; np++;
    }
    double xmin = INFINITY, xmax = -INFINITY, ymin = INFINITY, ymax = -INFINITY;
    for (long i = 0; i < np; i++) {
        xmin = fmin(xmin, xs[i]); xmax = fmax(xmax, xs[i]);
        double lo = errs ? ys[i] - es[i] : ys[i], hi = errs ? ys[i] + es[i] : ys[i];
        ymin = fmin(ymin, lo); ymax = fmax(ymax, hi);
    }
    if (j->nchan > 1 && np < j->nchan) {      /* fix the x range while still loading */
        double a = spec_x(j, xm, 0), b = spec_x(j, xm, j->nchan - 1);
        xmin = fmin(a, b); xmax = fmax(a, b);
    }
    if (!(xmax > xmin)) { xmin -= 1; xmax += 1; }
    plot_pad_y(&ymin, &ymax);
    plot_set_x(&P, xmin, xmax, xm == XM_CHAN ? 1.0 : 0.0);
    plot_set_y_lin(&P, ymin, ymax);

    char ylab[160], xlab[160], title[300];
    spec_ylabel(j, q, true, ylab, sizeof(ylab));
    spec_xlabel(j, xm, xlab, sizeof(xlab));
    char *bn = g_path_get_basename(j->img.filepath);
    snprintf(title, sizeof(title), "%s · %s", j->reg.name, bn);
    g_free(bn);
    if (np == 0 && q == SQ_FLUX && j->flux_why[0] && g_atomic_int_get(&j->done) > 0) plot_message(&P, W, H, j->flux_why);
    else if (np == 0) plot_message(&P, W, H, g_atomic_int_get(&j->failed) ? "No data" : "Reading channels…");
    else if (plot_layout(&P, W, H, xlab, ylab, title)) {
        if (!print) { j->pl_x0 = P.px0; j->pl_w = P.pw; j->pl_xmin = P.xmin; j->pl_xmax = P.xmax; }
#define PX(v) plot_px(&P, (v))
#define PY(v) plot_py(&P, (v))
        double py0 = P.py0, ph = P.ph;
        plot_clip(&P);
        plot_zero_line(&P);
        long cur = print ? -1 : spec_current_channel(j);   /* current channel of the frame: not in figures */
        if (cur >= 0 && cur < j->nchan) {
            double X = PX(spec_x(j, xm, cur));
            double d[] = {3.0, 2.0};
            cairo_set_dash(cr, d, 2, 0);
            cairo_set_source_rgba(cr, 0.95, 0.55, 0.1, 0.9);
            cairo_set_line_width(cr, 1.0);
            cairo_move_to(cr, X, py0); cairo_line_to(cr, X, py0 + ph);
            cairo_stroke(cr);
            cairo_set_dash(cr, NULL, 0, 0);
        }
        const double lr = 0.16, lg = 0.42, lb = 0.85;
        if (errs) {           /* ±1σ band, broken at gaps */
            cairo_set_source_rgba(cr, lr, lg, lb, 0.22);
            long i = 0;
            while (i < np) {
                long k = i;
                while (k + 1 < np && cs[k + 1] == cs[k] + 1) k++;
                cairo_new_path(cr);
                for (long t = i; t <= k; t++) cairo_line_to(cr, PX(xs[t]), PY(ys[t] + es[t]));
                for (long t = k; t >= i; t--) cairo_line_to(cr, PX(xs[t]), PY(ys[t] - es[t]));
                cairo_close_path(cr);
                cairo_fill(cr);
                i = k + 1;
            }
        }
        cairo_set_source_rgb(cr, lr, lg, lb);
        cairo_set_line_width(cr, 1.2);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_new_path(cr);
        for (long i = 0; i < np; i++) {
            if (i > 0 && cs[i] == cs[i - 1] + 1) cairo_line_to(cr, PX(xs[i]), PY(ys[i]));
            else cairo_move_to(cr, PX(xs[i]), PY(ys[i]));
        }
        cairo_stroke(cr);
        if (np <= 160) {
            for (long i = 0; i < np; i++) {
                cairo_new_path(cr);
                cairo_arc(cr, PX(xs[i]), PY(ys[i]), np <= 60 ? 2.2 : 1.5, 0, 2 * M_PI);
                cairo_fill(cr);
            }
        }
        if (!print && j->hover >= 0) {
            for (long i = 0; i < np; i++)
                if (cs[i] == j->hover) {
                    cairo_set_source_rgb(cr, 0.95, 0.55, 0.1);
                    cairo_new_path(cr);
                    cairo_arc(cr, PX(xs[i]), PY(ys[i]), 4.0, 0, 2 * M_PI);
                    cairo_fill(cr);
                }
        }
#undef PX
#undef PY
        plot_unclip(&P);
        plot_axes(&P);
    }
    plot_end(&P);
    free(xs); free(ys); free(es); free(cs);
}

static void on_spec_draw(GtkDrawingArea *a, cairo_t *cr, int W, int H, gpointer u) {
    GdkRGBA fg;
    gtk_widget_get_color(GTK_WIDGET(a), &fg);
    spec_plot(cr, u, W, H, false, &fg);
}

static void spec_update_info(SpecJob *j) {
    char buf[400];
    long c = j->hover;
    if (c < 0 || c >= j->nchan || !j->pts[c].ok) {
        gtk_label_set_text(GTK_LABEL(j->info), "Hover over the plot for values · click to show that channel");
        return;
    }
    int q = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(j->q_dd));
    double y, e;
    spec_y(j, q, c, &y, &e);
    char spec[160] = "";
    format_spectral(&j->img, c, spec, sizeof(spec));
    const SpecPoint *p = &j->pts[c];
    snprintf(buf, sizeof(buf), "ch %ld%s%s · %.5g ± %.3g %s · N = %ld px · σ = %.4g %s",
             c + 1, spec[0] ? " · " : "", spec, y, e, q == SQ_FLUX ? j->flux_unit : j->yunit, p->npix,
             p->sigma * j->ysc, j->yunit);
    gtk_label_set_text(GTK_LABEL(j->info), buf);
}

static void on_spec_motion(GtkEventControllerMotion *m, double x, double y, gpointer u) {
    (void)m; (void)y;
    SpecJob *j = u;
    if (j->pl_w <= 0) return;
    int xm = j->xmodes[gtk_drop_down_get_selected(GTK_DROP_DOWN(j->x_dd))];
    long n = g_atomic_int_get(&j->done), best = -1;
    double bd = 1e18;
    for (long c = 0; c < n && c < j->nchan; c++) {
        if (!j->pts[c].ok) continue;
        double X = j->pl_x0 + (spec_x(j, xm, c) - j->pl_xmin) / (j->pl_xmax - j->pl_xmin) * j->pl_w;
        if (fabs(X - x) < bd) { bd = fabs(X - x); best = c; }
    }
    if (best != j->hover) {
        j->hover = best;
        spec_update_info(j);
        gtk_widget_queue_draw(j->area);
    }
}

static void on_spec_click(GtkGestureClick *g, int n, double x, double y, gpointer u) {
    (void)g; (void)n; (void)x; (void)y;
    SpecJob *j = u;
    AppState *app = j->app;
    Frame *f = &app->frames[j->slot];
    if (j->hover < 0 || !f->in_use || f->file_gen != j->gen) return;
    if (f == app->cur) gtk_adjustment_set_value(app->slice_adj, (double)j->hover + 1.0);
    else request_slice(f, j->hover);
}

static void on_spec_param(GObject *o, GParamSpec *p, gpointer u) {
    (void)o; (void)p;
    SpecJob *j = u;
    spec_update_info(j);
    gtk_widget_queue_draw(j->area);
}

static void on_spec_check(GtkCheckButton *b, gpointer u) { (void)b; gtk_widget_queue_draw(((SpecJob *)u)->area); }

static gboolean spec_tick(gpointer u) {
    SpecJob *j = u;
    long d = g_atomic_int_get(&j->done);
    char buf[300];
    bool failed = g_atomic_int_get(&j->failed);
    if (failed) snprintf(buf, sizeof(buf), "Stopped: %s", j->err);
    else if (d < j->nchan) snprintf(buf, sizeof(buf), "Reading channel %ld of %ld…", d + 1, j->nchan);
    else snprintf(buf, sizeof(buf), "%ld channels · noise from %s%s", j->nchan, j->noise_src,
                  j->cal_frac > 0 ? " · flux errors include calibration term" : "");
    gtk_label_set_text(GTK_LABEL(j->status), buf);
    gtk_widget_queue_draw(j->area);
    if (failed || d >= j->nchan) { j->timer = 0; return G_SOURCE_REMOVE; }
    return G_SOURCE_CONTINUE;
}

static void spec_job_free(SpecJob *j) {
    wcs_unref(&j->img);
    free(j->reg.poly_x);
    free(j->reg.poly_y);
    for (int b = 0; b < j->nbkg; b++) { free(j->bkg[b].poly_x); free(j->bkg[b].poly_y); }
    g_free(j->bkg);
    g_free(j->pts);
    g_free(j->ppb_chan);
    g_free(j->npb_chan);
    g_free(j);
}

static void on_spec_destroy(GtkWidget *w, gpointer u) {
    (void)w;
    SpecJob *j = u;
    if (j->timer) g_source_remove(j->timer);
    g_atomic_int_set(&j->cancel, 1);
    if (j->thread) g_thread_join(j->thread);
    j->app->spec_jobs = g_list_remove(j->app->spec_jobs, j);
    spec_job_free(j);
}

void spec_frame_changed(Frame *f) {
    for (GList *l = f->app->spec_jobs; l; l = l->next) {
        SpecJob *j = l->data;
        if (j->slot == f->slot && j->gen == f->file_gen) gtk_widget_queue_draw(j->area);
    }
}

static bool spec_write_csv(SpecJob *j, const char *path) {
    FILE *fp = fopen(path, "w");
    if (!fp) return false;
    char size[128], a[64], b[64];
    double lon, lat;
    fmt_region_size(&j->img, &j->reg, size, sizeof(size));
    region_world(&j->img, &j->reg, a, sizeof(a), b, sizeof(b), &lon, &lat);
    fprintf(fp, "# file=%s\n# region=%s centre=%s %s (%.7f, %.7f deg) size=%s\n", j->img.filepath, j->reg.name,
            a, b, lon, lat, size);
    fprintf(fp, "# noise=%s bkg_subtracted=%s calibration_uncertainty_percent=%.4g unit=%s\n", j->noise_src,
            (j->bg_sub && j->nbkg) ? "yes" : "no", j->cal_frac * 100.0, j->yunit);
    if (strcmp(j->flux_unit, "mJy")) fprintf(fp, "# flux_unit=%s\n", j->flux_unit);
    if (j->flux_why[0]) fprintf(fp, "# %s\n", j->flux_why);
    fprintf(fp, "channel,spectral_value,spectral_ctype,spectral_cunit,npix,mean,median,std,min,max,sigma,"
                "flux_mJy,flux_err_stat_mJy,flux_err_cal_mJy,flux_err_mJy,beams\n");
    long d = g_atomic_int_get(&j->done);
    for (long c = 0; c < d && c < j->nchan; c++) {
        const SpecPoint *p = &j->pts[c];
        if (!p->ok) continue;
        fprintf(fp, "%ld,%.10g,%s,%s,%ld,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.4g\n", c + 1,
                j->img.has_spec ? spec_raw(&j->img, c) : (double)(c + 1), j->img.spec_ctype, j->img.spec_cunit,
                p->npix, p->mean * j->ysc, p->median * j->ysc, p->std * j->ysc, p->minv * j->ysc, p->maxv * j->ysc,
                p->sigma * j->ysc, p->flux, p->err_stat, p->err_cal, hypot(p->err_stat, p->err_cal), p->nbeams);
    }
    bool ok = !ferror(fp);
    fclose(fp);
    return ok;
}

static void spec_draw_print(cairo_t *cr, void *j, double W, double H) { spec_plot(cr, j, W, H, true, NULL); }
static bool spec_csv_cb(void *j, const char *path) { return spec_write_csv(j, path); }

static void spec_save_dialog(SpecJob *j, const char *ext) {
    char name[200];
    char stem[80];
    region_file_stem(j->reg.name, stem, sizeof(stem));
    snprintf(name, sizeof(name), "%s_spectrum.%s", stem, ext);
    plot_save_dialog(j->win, j->status, strcmp(ext, "csv") == 0 ? "Save Spectrum Data (CSV)" : "Save Spectrum Plot (PDF or PNG)",
                     name, j->img.filepath, spec_draw_print, spec_csv_cb, j);
}

static void on_spec_save_plot(GtkButton *b, gpointer u) { (void)b; spec_save_dialog(u, "pdf"); }
static void on_spec_save_csv(GtkButton *b, gpointer u) { (void)b; spec_save_dialog(u, "csv"); }

static DS9Region region_copy(const DS9Region *r) {
    DS9Region c = *r;
    c.poly_x = c.poly_y = NULL;
    if (r->poly_n > 0) {
        size_t sz = sizeof(double) * (size_t)r->poly_n;
        c.poly_x = malloc(sz);
        c.poly_y = malloc(sz);
        if (c.poly_x && c.poly_y) { memcpy(c.poly_x, r->poly_x, sz); memcpy(c.poly_y, r->poly_y, sz); }
        else { free(c.poly_x); free(c.poly_y); c.poly_x = c.poly_y = NULL; c.poly_n = 0; }
    }
    return c;
}

GtkWidget *button_p(const char *label, const char *tooltip, GCallback cb, gpointer data) {
    GtkWidget *b = gtk_button_new_with_label(label);
    if (tooltip) gtk_widget_set_tooltip_text(b, tooltip);
    g_signal_connect(b, "clicked", cb, data);
    return b;
}

void on_spectrum_clicked(GtkButton *btn, gpointer u) {
    (void)btn;
    AppState *app = u;
    Frame *f = app->cur;
    if (!f->data || f->img.nslices <= 1 || f->selected_region < 0 || f->selected_region >= f->num_regions) return;

    SpecJob *j = g_new0(SpecJob, 1);
    j->app = app;
    j->slot = f->slot;
    j->gen = f->file_gen;
    snprintf(j->path, sizeof(j->path), "%s", f->img.filepath);
    j->img = f->img;
    j->img.header_text = NULL;
    j->img.beam_tab = NULL;              /* per-channel beams: see j->ppb_chan */
    wcs_ref(&j->img);
    j->reg = region_copy(&f->regions[f->selected_region]);
    if (!j->reg.name[0]) region_label(f, &f->regions[f->selected_region], j->reg.name, sizeof(j->reg.name));
    j->bg_sub = gtk_check_button_get_active(GTK_CHECK_BUTTON(app->bg_sub_check));
    for (int i = 0; i < f->num_regions; i++)
        if (f->regions[i].role == ROLE_BACKGROUND && i != f->selected_region) j->nbkg++;
    if (j->nbkg) {
        j->bkg = g_new0(DS9Region, j->nbkg);
        int k = 0;
        for (int i = 0; i < f->num_regions; i++)
            if (f->regions[i].role == ROLE_BACKGROUND && i != f->selected_region) j->bkg[k++] = region_copy(&f->regions[i]);
    }
    j->stokes = f->stokes;
    j->ppb_chan = g_new(double, f->img.nslices);
    j->npb_chan = g_new(double, f->img.nslices);
    for (long c = 0; c < f->img.nslices; c++) {        /* the beam can change from channel to channel */
        double a = 0, b = 0;
        FluxUnits fu;
        beam_of_plane(f, c, &a, &b, NULL, NULL);
        flux_units_for(f, a, b, &fu);
        j->ppb_chan[c] = fu.ok ? fu.ppb : NAN;
        j->npb_chan[c] = fu.npb;
        if (c == 0 || (!fu.ok && !j->flux_why[0])) {
            j->to_mjy = fu.to_mjy;
            j->flux_per = fu.per;
            snprintf(j->flux_unit, sizeof j->flux_unit, "%s", fu.flux_unit[0] ? fu.flux_unit : "mJy");
            snprintf(j->flux_why, sizeof j->flux_why, "%s", fu.why);
        }
    }
    j->cal_frac = app->cal_frac;
    stat_unit(&f->img, &j->ysc, j->yunit, sizeof(j->yunit));
    j->nchan = f->img.nslices;
    j->pts = g_new0(SpecPoint, j->nchan);
    j->hover = -1;
    j->kind = spec_kind(&f->img);

    /* x-axis choices */
    const char *xnames[4];
    int nx = 0;
    if (j->kind == SPK_FREQ) {
        double hz = fmax(fabs(spec_hz(&j->img, 0)), fabs(spec_hz(&j->img, j->nchan - 1)));
        if (hz >= 1e9) { j->fscale = 1e9; j->funit = "GHz"; }
        else if (hz >= 1e6) { j->fscale = 1e6; j->funit = "MHz"; }
        else if (hz >= 1e3) { j->fscale = 1e3; j->funit = "kHz"; }
        else { j->fscale = 1; j->funit = "Hz"; }
        j->xmodes[nx] = XM_NATIVE; xnames[nx++] = "Frequency";
        if (j->img.restfreq > 0) { j->xmodes[nx] = XM_VELO; xnames[nx++] = "Radio velocity"; }
    } else if (j->kind == SPK_VEL) {
        j->xmodes[nx] = XM_VELO; xnames[nx++] = "Velocity";
    } else if (j->kind == SPK_FDEP) {
        j->xmodes[nx] = XM_NATIVE; xnames[nx++] = "Faraday depth";
    } else if (j->kind == SPK_OTHER) {
        j->xmodes[nx] = XM_NATIVE; xnames[nx++] = j->img.spec_ctype;
    }
    j->xmodes[nx] = XM_CHAN; xnames[nx++] = "Channel";
    xnames[nx] = NULL;
    j->nxmodes = nx;

    /* window */
    GtkWidget *win = gtk_window_new();
    add_close_keys(win);
    j->win = win;
    char title[400];
    char *bn = g_path_get_basename(f->img.filepath);
    snprintf(title, sizeof(title), "Spectrum — %s  (frame %d: %s)", j->reg.name, frame_number(app, f), bn);
    g_free(bn);
    gtk_window_set_title(GTK_WINDOW(win), title);
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_default_size(GTK_WINDOW(win), 760, 480);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    static const char *qnames[] = {"Mean", "Median", "Peak", "Integrated flux density", NULL};
    j->q_dd = gtk_drop_down_new_from_strings(qnames);
    j->x_dd = gtk_drop_down_new_from_strings(xnames);
    j->err_check = gtk_check_button_new_with_label("±1σ band");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(j->err_check), TRUE);
    GtkWidget *l1 = gtk_label_new("Quantity"), *l2 = gtk_label_new("X axis");
    gtk_widget_add_css_class(l1, "key");
    gtk_widget_add_css_class(l2, "key");
    gtk_box_append(GTK_BOX(row), l1);
    gtk_box_append(GTK_BOX(row), j->q_dd);
    gtk_box_append(GTK_BOX(row), l2);
    gtk_box_append(GTK_BOX(row), j->x_dd);
    gtk_box_append(GTK_BOX(row), j->err_check);
    GtkWidget *sp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(sp, TRUE);
    gtk_box_append(GTK_BOX(row), sp);
    GtkWidget *sv = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(sv, "linked");
    gtk_box_append(GTK_BOX(sv), button_p("Save plot…", "Save the plot as PDF or PNG (12 × 8 cm)", G_CALLBACK(on_spec_save_plot), j));
    gtk_box_append(GTK_BOX(sv), button_p("CSV…", "Save all per-channel values as CSV", G_CALLBACK(on_spec_save_csv), j));
    gtk_box_append(GTK_BOX(row), sv);
    gtk_box_append(GTK_BOX(box), row);

    j->area = gtk_drawing_area_new();
    gtk_widget_set_vexpand(j->area, TRUE);
    gtk_widget_set_size_request(j->area, 520, 300);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(j->area), on_spec_draw, j, NULL);
    GtkEventController *mc = gtk_event_controller_motion_new();
    g_signal_connect(mc, "motion", G_CALLBACK(on_spec_motion), j);
    gtk_widget_add_controller(j->area, mc);
    GtkGesture *click = gtk_gesture_click_new();
    g_signal_connect(click, "pressed", G_CALLBACK(on_spec_click), j);
    gtk_widget_add_controller(j->area, GTK_EVENT_CONTROLLER(click));
    gtk_box_append(GTK_BOX(box), j->area);

    j->info = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(j->info), 0.0);
    gtk_label_set_selectable(GTK_LABEL(j->info), TRUE);
    gtk_widget_add_css_class(j->info, "mono");
    gtk_box_append(GTK_BOX(box), j->info);
    j->status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(j->status), 0.0);
    gtk_widget_add_css_class(j->status, "hint");
    gtk_box_append(GTK_BOX(box), j->status);
    gtk_window_set_child(GTK_WINDOW(win), box);

    g_signal_connect(j->q_dd, "notify::selected", G_CALLBACK(on_spec_param), j);
    g_signal_connect(j->x_dd, "notify::selected", G_CALLBACK(on_spec_param), j);
    g_signal_connect(j->err_check, "toggled", G_CALLBACK(on_spec_check), j);
    g_signal_connect(win, "destroy", G_CALLBACK(on_spec_destroy), j);
    spec_update_info(j);

    app->spec_jobs = g_list_prepend(app->spec_jobs, j);
    j->thread = g_thread_new("spectrum", spec_thread, j);
    j->timer = g_timeout_add(150, spec_tick, j);
    gtk_window_present(GTK_WINDOW(win));
}

