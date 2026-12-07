/* stats.h — Per-plane statistics and the clipped rms (findrms). */
#pragma once

/* Port of findrms() (C. Tasse / kMS):
 *   m = values with |v| > maskSup; rms0 = std(m); med = median(m)
 *   repeat up to 10x: rms = std(m[|m - med| < 3 rms_old]); stop when |Δrms/rms_old| < 0.1
 * `sorted` must be sorted ascending (it is, after the percentile pass). */
double findrms_sorted(const float *sorted, size_t n_in);

void compute_stats(const float *d, size_t npix, SliceStats *st);
