/* gfit.c — Fitting elliptical Gaussians (plus a constant background) to the pixels of a region:
 * Levenberg–Marquardt with analytic derivatives; sky positions, sizes, position angles, fluxes,
 * deconvolution from the beam, and errors after Condon (1997, PASP 109, 166). */
#include "brewer.h"

#define FWHM_SIGMA 2.3548200450309493   /* √(8 ln 2) */

static int npar(int nc, bool bg) { return 6 * nc + (bg ? 1 : 0); }

static void unpack(const double *p, int nc, bool bg, GFitResult *r) {
    for (int k = 0; k < nc; k++) {
        const double *q = p + 6 * k;
        r->c[k] = (GComp){q[0], q[1], q[2], fabs(q[3]), fabs(q[4]), q[5]};
    }
    r->bg = bg ? p[6 * nc] : 0.0;
}

static inline void abc(const GComp *c, double *a, double *b, double *cc) {
    double ct = cos(c->theta), st = sin(c->theta), s2 = sin(2 * c->theta);
    double ix = 1.0 / (2 * c->sx * c->sx), iy = 1.0 / (2 * c->sy * c->sy);
    *a = ct * ct * ix + st * st * iy;
    *b = s2 * (ix - iy) / 2;             /* the sx axis at +θ (counter-clockwise from +x) */
    *cc = st * st * ix + ct * ct * iy;
}

double gfit_model(const GFitResult *r, double x, double y) {
    double m = r->bg;
    for (int k = 0; k < r->ncomp; k++) {
        const GComp *c = &r->c[k];
        double a, b, cc, dx = x - c->x0, dy = y - c->y0;
        abc(c, &a, &b, &cc);
        m += c->amp * exp(-(a * dx * dx + 2 * b * dx * dy + cc * dy * dy));
    }
    return m;
}

/* χ², and JᵀJ, Jᵀr when jtj != NULL */
static double evaluate(const double *p, int nc, bool bg, const double *x, const double *y, const double *v, long n,
                       double *jtj, double *jtr) {
    int np = npar(nc, bg);
    GFitResult r = {.ncomp = nc};
    unpack(p, nc, bg, &r);
    double A[GFIT_MAX], B[GFIT_MAX], C[GFIT_MAX], da[GFIT_MAX][3], db[GFIT_MAX][3], dc[GFIT_MAX][3];
    for (int k = 0; k < nc; k++) {
        const GComp *c = &r.c[k];
        abc(c, &A[k], &B[k], &C[k]);
        double ct = cos(c->theta), st = sin(c->theta), s2 = sin(2 * c->theta), c2 = cos(2 * c->theta);
        double sx3 = c->sx * c->sx * c->sx, sy3 = c->sy * c->sy * c->sy;
        double ix = 1.0 / (2 * c->sx * c->sx), iy = 1.0 / (2 * c->sy * c->sy);
        double sgx = p[6 * k + 3] < 0 ? -1 : 1, sgy = p[6 * k + 4] < 0 ? -1 : 1;     /* d|s|/ds */
        da[k][0] = -ct * ct / sx3 * sgx;  db[k][0] = -s2 / (2 * sx3) * sgx;  dc[k][0] = -st * st / sx3 * sgx;
        da[k][1] = -st * st / sy3 * sgy;  db[k][1] = s2 / (2 * sy3) * sgy;   dc[k][1] = -ct * ct / sy3 * sgy;
        da[k][2] = s2 * (iy - ix);        db[k][2] = c2 * (ix - iy);         dc[k][2] = -s2 * (iy - ix);
    }
    if (jtj) {
        memset(jtj, 0, sizeof(double) * np * np);
        memset(jtr, 0, sizeof(double) * np);
    }
    double chi2 = 0, g[6 * GFIT_MAX + 1];
    for (long i = 0; i < n; i++) {
        double m = r.bg;
        for (int k = 0; k < nc; k++) {
            const GComp *c = &r.c[k];
            double dx = x[i] - c->x0, dy = y[i] - c->y0;
            double e = exp(-(A[k] * dx * dx + 2 * B[k] * dx * dy + C[k] * dy * dy)), E = c->amp * e;
            m += E;
            if (!jtj) continue;
            double *q = g + 6 * k;
            q[0] = e;
            q[1] = E * (2 * A[k] * dx + 2 * B[k] * dy);
            q[2] = E * (2 * B[k] * dx + 2 * C[k] * dy);
            for (int t = 0; t < 3; t++)
                q[3 + t] = -E * (da[k][t] * dx * dx + 2 * db[k][t] * dx * dy + dc[k][t] * dy * dy);
        }
        double res = v[i] - m;
        chi2 += res * res;
        if (!jtj) continue;
        if (bg) g[np - 1] = 1.0;
        for (int a = 0; a < np; a++) {
            jtr[a] += g[a] * res;
            for (int b = 0; b <= a; b++) jtj[a * np + b] += g[a] * g[b];
        }
    }
    if (jtj)
        for (int a = 0; a < np; a++)
            for (int b = a + 1; b < np; b++) jtj[a * np + b] = jtj[b * np + a];
    return chi2;
}

/* Solve M x = b (n×n, Gauss–Jordan with partial pivoting); inv: M⁻¹ if not NULL */
static bool solve(const double *M, const double *b, double *x, double *inv, int n) {
    double a[(6 * GFIT_MAX + 1) * (2 * (6 * GFIT_MAX + 1) + 1)];
    int w = 2 * n + 1;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) a[i * w + j] = M[i * n + j];
        for (int j = 0; j < n; j++) a[i * w + n + j] = i == j;
        a[i * w + 2 * n] = b ? b[i] : 0;
    }
    for (int c = 0; c < n; c++) {
        int pr = c;
        for (int i = c + 1; i < n; i++) if (fabs(a[i * w + c]) > fabs(a[pr * w + c])) pr = i;
        if (!(fabs(a[pr * w + c]) > 1e-300)) return false;
        if (pr != c) for (int j = 0; j < w; j++) { double t = a[c * w + j]; a[c * w + j] = a[pr * w + j]; a[pr * w + j] = t; }
        double d = a[c * w + c];
        for (int j = 0; j < w; j++) a[c * w + j] /= d;
        for (int i = 0; i < n; i++) {
            if (i == c || a[i * w + c] == 0) continue;
            double f = a[i * w + c];
            for (int j = 0; j < w; j++) a[i * w + j] -= f * a[c * w + j];
        }
    }
    for (int i = 0; i < n; i++) {
        if (x) x[i] = a[i * w + 2 * n];
        if (inv) for (int j = 0; j < n; j++) inv[i * n + j] = a[i * w + n + j];
    }
    return true;
}

/* Starting size from the intensity-weighted second moments of the pixels above half the peak near
 * (x0, y0). For a Gaussian these moments are (1 − ln 2)·σ² per axis. */
static void moments(const double *x, const double *y, const double *v, long n, double base, double amp, double x0,
                    double y0, double sigma0, GComp *c) {
    double s0 = sigma0 > 0 ? sigma0 : 1.5, rmax = sigma0 > 0 ? 6 * sigma0 : INFINITY;
    *c = (GComp){amp, x0, y0, s0, s0, 0};
    double sw = 0, mx = 0, my = 0;
    for (long i = 0; i < n; i++) {
        double w = v[i] - base, dx = x[i] - x0, dy = y[i] - y0;
        if (!(w > 0.5 * amp) || dx * dx + dy * dy > rmax * rmax) continue;
        sw += w; mx += w * x[i]; my += w * y[i];
    }
    if (!(sw > 0)) return;
    mx /= sw; my /= sw;
    double sxx = 0, syy = 0, sxy = 0;
    for (long i = 0; i < n; i++) {
        double w = v[i] - base, dx = x[i] - x0, dy = y[i] - y0;
        if (!(w > 0.5 * amp) || dx * dx + dy * dy > rmax * rmax) continue;
        double ex = x[i] - mx, ey = y[i] - my;
        sxx += w * ex * ex; syy += w * ey * ey; sxy += w * ex * ey;
    }
    sxx /= sw; syy /= sw; sxy /= sw;
    double tr = sxx + syy, det = sxx * syy - sxy * sxy, disc = sqrt(fmax(0, tr * tr / 4 - det));
    double k = 1.0 / (1.0 - M_LN2);
    c->sx = fmax(0.6, sqrt(fmax(tr / 2 + disc, 0) * k));
    c->sy = fmax(0.6, sqrt(fmax(tr / 2 - disc, 0) * k));
    c->theta = 0.5 * atan2(2 * sxy, sxx - syy);
}

bool gfit_fit(const double *x, const double *y, const double *v, long n, int ncomp, bool fit_bg, double sigma0,
              GFitResult *r) {
    memset(r, 0, sizeof *r);
    ncomp = CLAMP(ncomp, 1, GFIT_MAX);
    r->ncomp = ncomp;
    r->fit_bg = fit_bg;
    r->npix = n;
    int np = npar(ncomp, fit_bg);
    if (n < np + 2) { snprintf(r->msg, sizeof r->msg, "Too few pixels (%ld) for %d parameters.", n, np); return false; }

    /* starting values: the brightest pixel, then the brightest residual for each next component */
    double base = 0;
    if (fit_bg) {                        /* a low percentile as the background */
        double *s = g_new(double, n);
        memcpy(s, v, sizeof(double) * n);
        qsort(s, n, sizeof(double), cmp_double);
        base = s[n / 10];
        g_free(s);
    }
    double p[6 * GFIT_MAX + 1] = {0};
    GFitResult cur = {.ncomp = 0, .bg = base};
    for (int k = 0; k < ncomp; k++) {
        long best = 0;
        double bv = -INFINITY;
        for (long i = 0; i < n; i++) {
            double res = v[i] - gfit_model(&cur, x[i], y[i]);
            if (res > bv) { bv = res; best = i; }
        }
        GComp c;
        moments(x, y, v, n, base, bv, x[best], y[best], k == 0 ? sigma0 : (sigma0 > 0 ? sigma0 : cur.c[0].sy), &c);
        if (k > 0) { c.sx = c.sy = sigma0 > 0 ? sigma0 : fmax(0.8, cur.c[0].sy); c.theta = 0; }
        if (fabs(c.sx - c.sy) < 0.02 * c.sx) { c.sx *= 1.05; c.sy *= 0.95; }   /* not exactly round */
        cur.c[cur.ncomp++] = c;
        double *q = p + 6 * k;
        q[0] = c.amp; q[1] = c.x0; q[2] = c.y0; q[3] = c.sx; q[4] = c.sy; q[5] = c.theta;
    }
    if (fit_bg) p[6 * ncomp] = base;

    /* Levenberg–Marquardt */
    double jtj[(6 * GFIT_MAX + 1) * (6 * GFIT_MAX + 1)], jtr[6 * GFIT_MAX + 1], aug[(6 * GFIT_MAX + 1) * (6 * GFIT_MAX + 1)];
    double d[6 * GFIT_MAX + 1], pn[6 * GFIT_MAX + 1];
    double chi2 = evaluate(p, ncomp, fit_bg, x, y, v, n, jtj, jtr), lambda = 1e-3;
    int it;
    for (it = 0; it < 500; it++) {
        memcpy(aug, jtj, sizeof(double) * np * np);
        double dmax = 0;
        for (int a = 0; a < np; a++) dmax = fmax(dmax, jtj[a * np + a]);
        for (int a = 0; a < np; a++)        /* Marquardt damping, never zero (round sources leave θ free) */
            aug[a * np + a] += lambda * fmax(jtj[a * np + a], 1e-9 * dmax);
        if (!solve(aug, jtr, d, NULL, np)) { lambda *= 10; if (lambda > 1e15) break; continue; }
        for (int a = 0; a < np; a++) pn[a] = p[a] + d[a];
        for (int k = 0; k < ncomp; k++) {       /* keep the widths above a fifth of a pixel */
            if (fabs(pn[6 * k + 3]) < 0.2) pn[6 * k + 3] = 0.2;
            if (fabs(pn[6 * k + 4]) < 0.2) pn[6 * k + 4] = 0.2;
        }
        double c2 = evaluate(pn, ncomp, fit_bg, x, y, v, n, NULL, NULL);
        if (isfinite(c2) && c2 < chi2) {
            double gain = chi2 - c2;
            memcpy(p, pn, sizeof(double) * np);
            chi2 = evaluate(p, ncomp, fit_bg, x, y, v, n, jtj, jtr);
            lambda = fmax(lambda / 10, 1e-12);
            if (gain <= 1e-12 * chi2) { r->converged = true; break; }
        } else {
            lambda *= 10;
            if (lambda > 1e15) { r->converged = true; break; }   /* no step improves χ²: a minimum */
        }
    }
    r->iterations = it;
    unpack(p, ncomp, fit_bg, r);
    r->ncomp = ncomp;

    /* errors: (JᵀJ)⁻¹ × reduced χ² */
    double cov[(6 * GFIT_MAX + 1) * (6 * GFIT_MAX + 1)];
    double red = chi2 / (double)MAX(1, n - np);
    bool have_cov = solve(jtj, NULL, NULL, cov, np);
    if (!have_cov) {                     /* a round component leaves its angle undefined */
        double dmax = 0;
        for (int a = 0; a < np; a++) dmax = fmax(dmax, jtj[a * np + a]);
        for (int a = 0; a < np; a++) jtj[a * np + a] += 1e-12 * dmax;
        have_cov = solve(jtj, NULL, NULL, cov, np);
    }
    for (int k = 0; k < ncomp; k++) {
        double e[6];
        for (int t = 0; t < 6; t++) e[t] = have_cov ? sqrt(fmax(0, cov[(6 * k + t) * np + 6 * k + t] * red)) : NAN;
        r->e[k] = (GComp){e[0], e[1], e[2], e[3], e[4], e[5]};
    }
    r->bg_err = fit_bg && have_cov ? sqrt(fmax(0, cov[(np - 1) * np + np - 1] * red)) : 0;

    /* sx ≥ sy, θ in [0, π) */
    for (int k = 0; k < ncomp; k++) {
        GComp *c = &r->c[k], *e = &r->e[k];
        if (c->sy > c->sx) {
            double t = c->sx; c->sx = c->sy; c->sy = t;
            t = e->sx; e->sx = e->sy; e->sy = t;
            c->theta += M_PI / 2;
        }
        c->theta = fmod(c->theta, M_PI);
        if (c->theta < 0) c->theta += M_PI;
    }
    double ss = 0, mx = 0;
    for (long i = 0; i < n; i++) {
        double res = v[i] - gfit_model(r, x[i], y[i]);
        ss += res * res;
        mx = fmax(mx, fabs(res));
    }
    r->rms_resid = sqrt(ss / n);
    r->max_resid = mx;
    for (int k = 0; k < ncomp; k++)
        if (!isfinite(r->c[k].amp) || r->c[k].sx > 1e5) {
            snprintf(r->msg, sizeof r->msg, "The fit did not converge (component %d); try fewer components or "
                     "a region closer to the source.", k + 1);
            return false;
        }
    if (!r->converged) snprintf(r->msg, sizeof r->msg, "Stopped after %d iterations without converging.", it);
    return true;
}

/* -------------------------------------------------------------------------
 * Sky quantities
 * ------------------------------------------------------------------------- */
static void eig2(double a, double b, double c, double *l1, double *l2, double *ve, double *vn) {
    /* symmetric [[a, b], [b, c]] in (east, north): eigenvalues l1 ≥ l2, unit eigenvector of l1 */
    double tr = a + c, disc = sqrt(fmax(0, (a - c) * (a - c) / 4 + b * b));
    *l1 = tr / 2 + disc;
    *l2 = tr / 2 - disc;
    double ex = b, ny = *l1 - a;
    if (fabs(ex) + fabs(ny) < 1e-300) { ex = *l1 - c; ny = b; }
    if (fabs(ex) + fabs(ny) < 1e-300) { ex = a >= c ? 1 : 0; ny = a >= c ? 0 : 1; }
    double nn = hypot(ex, ny);
    *ve = ex / nn;
    *vn = ny / nn;
}

static double pa_of(double ve, double vn) {
    double pa = atan2(ve, vn) * 180.0 / M_PI;
    pa = fmod(pa, 180.0);
    return pa < 0 ? pa + 180.0 : pa;
}

void gfit_sky(const GFitResult *r, int k, const FITSImage *im, double noise, double bmaj, double bmin, double bpa,
              double ppb, double to_mjy, GSky *s) {
    const GComp *c = &r->c[k], *e = &r->e[k];
    memset(s, 0, sizeof *s);
    double J[2][2];
    s->sky = wcs_local_jacobian(im, c->x0, c->y0, J) && pix_to_world(im, c->x0, c->y0, &s->ra, &s->dec);
    if (!s->sky) {                       /* pixels, north up and east left */
        J[0][0] = -1; J[0][1] = 0; J[1][0] = 0; J[1][1] = 1;
        s->ra = c->x0 + 1;
        s->dec = c->y0 + 1;
    }
    /* covariance of the component: pixel → (east, north) */
    double ct = cos(c->theta), st = sin(c->theta), vx = c->sx * c->sx, vy = c->sy * c->sy;
    double P[2][2] = {{ct * ct * vx + st * st * vy, ct * st * (vx - vy)}, {ct * st * (vx - vy), st * st * vx + ct * ct * vy}};
    double T[2][2], S[2][2];
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) T[i][j] = J[i][0] * P[0][j] + J[i][1] * P[1][j];
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) S[i][j] = T[i][0] * J[j][0] + T[i][1] * J[j][1];
    double l1, l2, ve, vn;
    eig2(S[0][0], S[0][1], S[1][1], &l1, &l2, &ve, &vn);
    s->fwhm_maj = FWHM_SIGMA * sqrt(fmax(l1, 0));
    s->fwhm_min = FWHM_SIGMA * sqrt(fmax(l2, 0));
    s->pa = pa_of(ve, vn);
    s->peak = c->amp;
    double sum = 2 * M_PI * c->amp * c->sx * c->sy;          /* Σ of the component over the pixels */
    bool flux = isfinite(ppb) && ppb > 0;
    s->flux = flux ? sum / ppb * to_mjy : NAN;

    bool beam = bmaj > 0 && bmin > 0 && s->sky;
    double TM = s->fwhm_maj, Tm = s->fwhm_min;
    if (beam && noise > 0 && TM > 0 && Tm > 0) {              /* Condon (1997) */
        double TN = sqrt(bmaj * bmin), snr = fabs(c->amp) / noise;
#define RHO(aM, am) (sqrt(TM * Tm / (4 * TN * TN) * pow(1 + (TN / TM) * (TN / TM), aM) * pow(1 + (TN / Tm) * (TN / Tm), am)) * snr)
        double r33 = RHO(1.5, 1.5), r51 = RHO(2.5, 0.5), r15 = RHO(0.5, 2.5);
#undef RHO
        s->e_peak = fabs(c->amp) * M_SQRT2 / r33;
        s->e_maj = TM * M_SQRT2 / r51;
        s->e_min = Tm * M_SQRT2 / r15;
        s->e_pa = TM > Tm * 1.0001 ? fmin(90.0, M_SQRT2 / r15 * 2 * TM * Tm / (TM * TM - Tm * Tm) * 180.0 / M_PI) : 90.0;
        double sx0 = s->e_maj / FWHM_SIGMA, sy0 = s->e_min / FWHM_SIGMA, pr = s->pa * M_PI / 180.0;
        s->e_ra = sqrt(sx0 * sx0 * sin(pr) * sin(pr) + sy0 * sy0 * cos(pr) * cos(pr));
        s->e_dec = sqrt(sx0 * sx0 * cos(pr) * cos(pr) + sy0 * sy0 * sin(pr) * sin(pr));
        if (flux)
            s->e_flux = fabs(s->flux) * sqrt(pow(s->e_peak / c->amp, 2) +
                                             TN * TN / (TM * Tm) * (pow(s->e_maj / TM, 2) + pow(s->e_min / Tm, 2)));
        s->condon = true;
    } else {                                                  /* formal errors (independent pixels) */
        double ps = sqrt(fabs(J[0][0] * J[1][1] - J[0][1] * J[1][0]));
        s->e_peak = e->amp;
        s->e_ra = hypot(J[0][0] * e->x0, J[0][1] * e->y0);
        s->e_dec = hypot(J[1][0] * e->x0, J[1][1] * e->y0);
        s->e_maj = FWHM_SIGMA * e->sx * ps;
        s->e_min = FWHM_SIGMA * e->sy * ps;
        s->e_pa = fmin(90.0, e->theta * 180.0 / M_PI);
        if (flux)
            s->e_flux = fabs(s->flux) * sqrt(pow(e->amp / c->amp, 2) + pow(e->sx / c->sx, 2) + pow(e->sy / c->sy, 2));
    }
    if (!flux) s->e_flux = NAN;

    /* deconvolution: subtract the beam's covariance */
    if (beam) {
        double b1 = pow(bmaj / FWHM_SIGMA, 2), b2 = pow(bmin / FWHM_SIGMA, 2), t = bpa * M_PI / 180.0;
        double ue = sin(t), un = cos(t);                      /* beam major axis (east, north) */
        double Be = b1 * ue * ue + b2 * un * un, Bn = b1 * un * un + b2 * ue * ue, Ben = (b1 - b2) * ue * un;
        double d1, d2, de, dn;
        eig2(S[0][0] - Be, S[0][1] - Ben, S[1][1] - Bn, &d1, &d2, &de, &dn);
        s->deconv_ok = true;
        if (d1 <= 0) s->d_maj = s->d_min = 0;                 /* point source */
        else {
            s->d_maj = FWHM_SIGMA * sqrt(d1);
            s->d_min = d2 > 0 ? FWHM_SIGMA * sqrt(d2) : 0;
            s->d_pa = pa_of(de, dn);
        }
        /* unresolved when the fitted major axis is within 2σ of the beam along it: an upper limit */
        double along = FWHM_SIGMA * sqrt(Be * ve * ve + 2 * Ben * ve * vn + Bn * vn * vn);
        double up = s->fwhm_maj + 2 * s->e_maj;
        s->unresolved = s->d_maj <= 0 || s->fwhm_maj - 2 * s->e_maj <= along;
        s->d_ul = up > along ? sqrt(up * up - along * along) : 0;
    }
}
