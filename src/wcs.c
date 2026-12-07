/* wcs.c — Celestial WCS (TAN/SIN, CD matrix) and the spectral axis. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * WCS Celestial Projection (TAN / SIN with full CD matrix support)
 * ------------------------------------------------------------------------- */
bool pix_to_world(const FITSImage *img, double px, double py,
                  double *ra_deg, double *dec_deg) {
    if (!img->has_wcs) return false;
    double dx = (px + 1.0) - img->crpix1;
    double dy = (py + 1.0) - img->crpix2;
    double xi = (img->cd11 * dx + img->cd12 * dy) * (M_PI / 180.0);
    double eta = (img->cd21 * dx + img->cd22 * dy) * (M_PI / 180.0);

    double ra0 = img->crval1 * (M_PI / 180.0);
    double dec0 = img->crval2 * (M_PI / 180.0);
    double sin_d0 = sin(dec0), cos_d0 = cos(dec0);
    double dra, dec;

    if (img->is_sin_proj) {
        double r2 = xi * xi + eta * eta;
        if (r2 > 1.0) return false;
        double cos_c = sqrt(1.0 - r2);
        dra = atan2(xi, cos_d0 * cos_c - eta * sin_d0);
        double sin_d = eta * cos_d0 + sin_d0 * cos_c;
        sin_d = fmax(-1.0, fmin(1.0, sin_d));
        dec = asin(sin_d);
    } else {
        double denom = cos_d0 - eta * sin_d0;
        dra = atan2(xi, denom);
        dec = atan2((eta * cos_d0 + sin_d0) * cos(dra), denom);
    }

    double ra = fmod((ra0 + dra) * (180.0 / M_PI), 360.0);
    if (ra < 0.0) ra += 360.0;
    *ra_deg = ra;
    *dec_deg = dec * (180.0 / M_PI);
    return true;
}

bool world_to_pix(const FITSImage *img, double ra_deg, double dec_deg,
                  double *px, double *py) {
    if (!img->has_wcs) return false;
    double ra = ra_deg * (M_PI / 180.0);
    double dec = dec_deg * (M_PI / 180.0);
    double ra0 = img->crval1 * (M_PI / 180.0);
    double dec0 = img->crval2 * (M_PI / 180.0);

    double dra = ra - ra0;
    double sin_d = sin(dec), cos_d = cos(dec);
    double sin_d0 = sin(dec0), cos_d0 = cos(dec0);
    double cos_dra = cos(dra), sin_dra = sin(dra);

    double xi, eta;
    if (img->is_sin_proj) {
        double cos_c = sin_d * sin_d0 + cos_d * cos_d0 * cos_dra;
        if (cos_c < 0.0) return false; /* far hemisphere */
        xi = cos_d * sin_dra;
        eta = sin_d * cos_d0 - cos_d * sin_d0 * cos_dra;
    } else {
        double denom = sin_d * sin_d0 + cos_d * cos_d0 * cos_dra;
        if (denom < 1e-12) return false;
        xi = (cos_d * sin_dra) / denom;
        eta = (sin_d * cos_d0 - cos_d * sin_d0 * cos_dra) / denom;
    }

    xi *= (180.0 / M_PI);
    eta *= (180.0 / M_PI);

    double det = img->cd11 * img->cd22 - img->cd12 * img->cd21;
    if (fabs(det) < 1e-24) return false;

    double dx = (img->cd22 * xi - img->cd12 * eta) / det;
    double dy = (-img->cd21 * xi + img->cd11 * eta) / det;

    *px = dx + img->crpix1 - 1.0;
    *py = dy + img->crpix2 - 1.0;
    return true;
}

/* ICRS(J2000) <-> Galactic rotation matrix (rows: galactic axes in equatorial frame) */
static const double kEqToGal[3][3] = {
    {-0.0548755604162154, -0.8734370902348850, -0.4838350155487132},
    {+0.4941094278755837, -0.4448296299600112, +0.7469822444972189},
    {-0.8676661490190047, -0.1980763734312015, +0.4559837761750669},
};

void sph_rotate(double lon, double lat, bool to_gal, double *olon, double *olat) {
    double l = lon * M_PI / 180.0, b = lat * M_PI / 180.0;
    double v[3] = {cos(b) * cos(l), cos(b) * sin(l), sin(b)}, o[3];
    for (int i = 0; i < 3; i++) {
        o[i] = 0.0;
        for (int j = 0; j < 3; j++) o[i] += (to_gal ? kEqToGal[i][j] : kEqToGal[j][i]) * v[j];
    }
    double ol = atan2(o[1], o[0]) * 180.0 / M_PI;
    if (ol < 0.0) ol += 360.0;
    *olon = ol;
    *olat = asin(fmax(-1.0, fmin(1.0, o[2]))) * 180.0 / M_PI;
}

/* Frame-independent sky position (always ICRS) for cross-frame matching */
bool pix_to_icrs(const FITSImage *img, double px, double py, double *ra, double *dec) {
    double a, b;
    if (!pix_to_world(img, px, py, &a, &b)) return false;
    if (img->is_galactic) sph_rotate(a, b, false, ra, dec);
    else { *ra = a; *dec = b; }
    return true;
}

bool icrs_to_pix(const FITSImage *img, double ra, double dec, double *px, double *py) {
    double a = ra, b = dec;
    if (img->is_galactic) sph_rotate(ra, dec, true, &a, &b);
    return world_to_pix(img, a, b, px, py);
}

/* ds9-style sexagesimal, rounded once so 59.999s never prints as 60.00 */
void format_sexagesimal(double ra_deg, double dec_deg,
                        char *ra_buf, size_t ra_len, char *dec_buf, size_t dec_len) {
    double ra_h = fmod(ra_deg / 15.0, 24.0);
    if (ra_h < 0.0) ra_h += 24.0;
    long long ms = llround(ra_h * 3600.0 * 1000.0) % (24LL * 3600 * 1000);
    snprintf(ra_buf, ra_len, "%02lld:%02lld:%06.3f",
             ms / 3600000, (ms / 60000) % 60, (double)(ms % 60000) / 1000.0);

    char sign = dec_deg < 0.0 ? '-' : '+';
    long long cs = llround(fabs(dec_deg) * 3600.0 * 100.0);
    snprintf(dec_buf, dec_len, "%c%02lld:%02lld:%05.2f",
             sign, cs / 360000, (cs / 6000) % 60, (double)(cs % 6000) / 100.0);
}

double pixel_scale_arcsec(const FITSImage *img) {
    return sqrt(fabs(img->cd11 * img->cd22 - img->cd12 * img->cd21)) * 3600.0;
}

/* -------------------------------------------------------------------------
 * Spectral axis helpers
 * ------------------------------------------------------------------------- */
void format_spectral(const FITSImage *img, long slice, char *buf, size_t n) {
    if (!img->has_spec) { buf[0] = '\0'; return; }
    double v = img->spec_crval + ((double)(slice + 1) - img->spec_crpix) * img->spec_cdelt;
    const char *ct = img->spec_ctype;
    char unit[FLEN_VALUE];
    str_lower(img->spec_cunit, unit, sizeof(unit));

    if (strncmp(ct, "FREQ", 4) == 0) {
        double hz = v;
        if (strcmp(unit, "ghz") == 0) hz = v * 1e9;
        else if (strcmp(unit, "mhz") == 0) hz = v * 1e6;
        else if (strcmp(unit, "khz") == 0) hz = v * 1e3;
        char fbuf[48];
        if (hz >= 1e9) snprintf(fbuf, sizeof(fbuf), "%.6f GHz", hz / 1e9);
        else if (hz >= 1e6) snprintf(fbuf, sizeof(fbuf), "%.4f MHz", hz / 1e6);
        else snprintf(fbuf, sizeof(fbuf), "%.3f kHz", hz / 1e3);
        if (img->restfreq > 0.0) {
            double vr = C_LIGHT_KMS * (1.0 - hz / img->restfreq);
            snprintf(buf, n, "%s   v = %+.2f km/s", fbuf, vr);
        } else {
            snprintf(buf, n, "%s", fbuf);
        }
    } else if (strncmp(ct, "VRAD", 4) == 0 || strncmp(ct, "VELO", 4) == 0 ||
               strncmp(ct, "VOPT", 4) == 0 || strncmp(ct, "FELO", 4) == 0 ||
               strncmp(ct, "ZOPT", 4) == 0) {
        double kms = strcmp(unit, "km/s") == 0 ? v : v / 1000.0;
        snprintf(buf, n, "%.4s %+.3f km/s", ct, kms);
    } else if (strncmp(ct, "FDEP", 4) == 0 || strncmp(ct, "FARADAY", 7) == 0 || strncmp(ct, "PHI", 3) == 0 ||
               strcmp(ct, "RM") == 0 || strncmp(ct, "RM-", 3) == 0) {
        snprintf(buf, n, "φ = %+.3f rad m⁻²", v);
    } else if (strncmp(ct, "STOKES", 6) == 0) {
        static const char *pos[] = {"I", "Q", "U", "V"};
        static const char *neg[] = {"RR", "LL", "RL", "LR", "XX", "YY", "XY", "YX"};
        int s = (int)lround(v);
        const char *name = (s >= 1 && s <= 4) ? pos[s - 1] : (s <= -1 && s >= -8) ? neg[-s - 1] : "?";
        snprintf(buf, n, "Stokes %s", name);
    } else {
        snprintf(buf, n, "%s = %.6g %s", ct, v, img->spec_cunit);
    }
}

