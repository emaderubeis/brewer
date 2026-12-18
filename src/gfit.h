/* gfit.h — Fitting elliptical Gaussians to the pixels of a region. */
#pragma once

#define GFIT_MAX 3

/* One component in pixel space: peak, centre (0-based pixels), standard deviations along its own
 * axes (sx ≥ sy after the fit) and the angle of the sx axis from +x towards +y (radians) */
typedef struct {
    double amp, x0, y0, sx, sy, theta;
} GComp;

typedef struct {
    int ncomp;
    bool fit_bg;
    double bg;                       /* constant background (0 if not fitted) */
    GComp c[GFIT_MAX];
    GComp e[GFIT_MAX];               /* formal 1σ errors (covariance × reduced χ²) */
    double bg_err;
    long npix;
    int iterations;
    bool converged;
    double rms_resid, max_resid;     /* residuals (data − model) over the fitted pixels */
    char msg[200];
} GFitResult;

/* Fit ncomp Gaussians (+ a constant background) to n samples (x, y, v). sigma0: starting
 * standard deviation in pixels (e.g. of the beam; ≤ 0: from the data). false with msg on failure. */
bool gfit_fit(const double *x, const double *y, const double *v, long n, int ncomp, bool fit_bg, double sigma0,
              GFitResult *r);
double gfit_model(const GFitResult *r, double x, double y);

/* A component on the sky (the image's own frame; lengths in arcsec, PA east of north in degrees) */
typedef struct {
    double ra, dec;                 /* world position (ICRS, or l, b for Galactic images) */
    double e_ra, e_dec;             /* arcsec */
    double fwhm_maj, fwhm_min, pa;  /* fitted, with the beam */
    double e_maj, e_min, e_pa;
    double peak, e_peak;            /* image units */
    double flux, e_flux;            /* mJy (NAN if the unit gives no flux density) */
    double d_maj, d_min, d_pa;      /* deconvolved; d_maj ≤ 0: point source */
    double d_ul;                    /* unresolved: upper limit on the deconvolved major axis (2σ) */
    bool deconv_ok, unresolved, condon, sky;
} GSky;

/* Sky quantities of component k. noise: rms in image units; beam from the image (may be none);
 * to_mjy/ppb: flux scaling (ppb ≤ 0 or NAN: no flux). Errors after Condon (1997) when a beam and
 * the noise are known, else the formal fit errors. */
void gfit_sky(const GFitResult *r, int k, const FITSImage *im, double noise, double bmaj, double bmin, double bpa,
              double ppb, double to_mjy, GSky *s);
