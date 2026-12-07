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
