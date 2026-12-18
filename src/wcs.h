/* wcs.h — Celestial WCS (TAN/SIN, CD matrix) and the spectral axis. */
#pragma once

bool pix_to_world(const FITSImage *img, double px, double py,
        double *ra_deg, double *dec_deg);

bool world_to_pix(const FITSImage *img, double ra_deg, double dec_deg,
        double *px, double *py);

void sph_rotate(double lon, double lat, bool to_gal, double *olon, double *olat);

/* Frame-independent sky position (always ICRS) for cross-frame matching */
bool pix_to_icrs(const FITSImage *img, double px, double py, double *ra, double *dec);

bool icrs_to_pix(const FITSImage *img, double ra, double dec, double *px, double *py);

/* ds9-style sexagesimal, rounded once so 59.999s never prints as 60.00 */
void format_sexagesimal(double ra_deg, double dec_deg,
        char *ra_buf, size_t ra_len, char *dec_buf, size_t dec_len);

double pixel_scale_arcsec(const FITSImage *img);

void format_spectral(const FITSImage *img, long slice, char *buf, size_t n);

/* Celestial WCS from the header cards (80 chars each): built-in TAN/SIN, or WCSLIB */
void wcs_from_header(FITSImage *img, const char *hdr, int ncards, const long *naxes, int naxis);

/* WCSLIB transformations are shared between an image and the grids derived from it */
void wcs_ref(FITSImage *img);
void wcs_unref(FITSImage *img);

/* Grid derived from src: pixel p ↔ src pixel x0 + d·p + (d−1)/2 */
void wcs_derive(const FITSImage *src, FITSImage *o, double x0, double y0, int d);

/* Pixel-space unit vector of position angle pa_deg (north through east, image's own frame) */
bool wcs_pa_direction(const FITSImage *im, double px, double py, double pa_deg, double *dx, double *dy);

/* Local Jacobian (arcsec per pixel): J[0] = east, J[1] = north, columns d/dx, d/dy */
bool wcs_local_jacobian(const FITSImage *im, double px, double py, double J[2][2]);

/* Do two images have the same celestial pixel grid? */
bool wcs_same_grid(const FITSImage *a, const FITSImage *b);

/* Write the celestial WCS keywords of a 2-axis grid */
void wcs_write_keys(fitsfile *fp, const FITSImage *o, int *st);

/* "FK4 B1950", "ICRS", … */
const char *sky_frame_name(const FITSImage *img, char *buf, size_t n);
