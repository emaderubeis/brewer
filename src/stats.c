/* stats.c — Per-plane statistics and the clipped rms (findrms). */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * Per-plane statistics (computed in the worker thread)
 * ------------------------------------------------------------------------- */
static double std_ddof0(const float *v, size_t n, double *mean_out) {
    double s = 0.0;
    for (size_t i = 0; i < n; i++) s += v[i];
    double mean = s / (double)n, ss = 0.0;
    for (size_t i = 0; i < n; i++) { double d = v[i] - mean; ss += d * d; }
    if (mean_out) *mean_out = mean;
    return sqrt(ss / (double)n);
}

/* Port of findrms() (C. Tasse / kMS):
 *   m = values with |v| > maskSup; rms0 = std(m); med = median(m)
 *   repeat up to 10x: rms = std(m[|m - med| < 3 rms_old]); stop when |Δrms/rms_old| < 0.1
 * `sorted` must be sorted ascending (it is, after the percentile pass). */
double findrms_sorted(const float *sorted, size_t n_in) {
    float *m = malloc(n_in * sizeof(float));
    if (!m) return 0.0;
    size_t n = 0;
    for (size_t i = 0; i < n_in; i++)
        if (fabsf(sorted[i]) > RMS_MASK_SUP) m[n++] = sorted[i];   /* stays sorted */
    if (n < 3) { free(m); return 0.0; }

    double med = (n % 2) ? m[n / 2] : 0.5 * ((double)m[n / 2 - 1] + (double)m[n / 2]);
    double rmsold = std_ddof0(m, n, NULL);
    double rms = rmsold;
    float *sel = malloc(n * sizeof(float));
    if (!sel) { free(m); return rmsold; }
    for (int it = 0; it < RMS_MAX_ITER; it++) {
        size_t k = 0;
        double cut = rmsold * RMS_CLIP;
        for (size_t i = 0; i < n; i++)
            if (fabs((double)m[i] - med) < cut) sel[k++] = m[i];
        if (k < 2) break;
        rms = std_ddof0(sel, k, NULL);
        if (rmsold <= 0.0 || fabs((rms - rmsold) / rmsold) < RMS_TOL) break;
        rmsold = rms;
    }
    free(sel);
    free(m);
    return rms;
}

void compute_stats(const float *d, size_t npix, SliceStats *st) {
    memset(st, 0, sizeof(*st));
    double mn = INFINITY, mx = -INFINITY;
    long long nvalid = 0;
    long long n = (long long)npix;

#pragma omp parallel for reduction(min:mn) reduction(max:mx) reduction(+:nvalid) schedule(static)
    for (long long i = 0; i < n; i++) {
        float v = d[i];
        if (isfinite(v)) {
            if (v < mn) mn = v;
            if (v > mx) mx = v;
            nvalid++;
        }
    }

    if (nvalid == 0) {
        st->min = 0.0; st->max = 1.0;
        for (int k = 0; k < N_PCT_PRESETS; k++) { st->lo[k] = 0.0; st->hi[k] = 1.0; }
        return;
    }
    st->valid = true;
    st->min = mn;
    st->max = mx;
    st->nvalid = nvalid;
    for (int k = 0; k < N_PCT_PRESETS; k++) { st->lo[k] = mn; st->hi[k] = mx; }

    /* Sample every k-th *valid* pixel, so NaN-heavy mosaics are handled well */
    long long step = nvalid > STATS_MAX_SAMPLES ? (nvalid + STATS_MAX_SAMPLES - 1) / STATS_MAX_SAMPLES : 1;
    size_t cap = (size_t)(nvalid / step + 1);
    float *s = malloc(cap * sizeof(float));
    if (!s) return;
    size_t m = 0;
    long long c = 0;
    for (long long i = 0; i < n && m < cap; i++) {
        float v = d[i];
        if (!isfinite(v)) continue;
        if (c++ % step == 0) s[m++] = v;
    }
    if (m >= 3) {
        qsort(s, m, sizeof(float), cmp_float);
        for (int k = 0; k < N_PCT_PRESETS; k++) {
            double q = 0.5 * (1.0 - kIntervalFrac[k]);
            st->lo[k] = s[(size_t)(q * (double)(m - 1))];
            st->hi[k] = s[(size_t)((1.0 - q) * (double)(m - 1))];
        }
        st->clip_rms = findrms_sorted(s, m);
        float med = s[m / 2];
        st->median = med;
        for (size_t i = 0; i < m; i++) s[i] = fabsf(s[i] - med);
        qsort(s, m, sizeof(float), cmp_float);
        st->mad_sigma = 1.4826 * s[m / 2];
    }
    free(s);
}

