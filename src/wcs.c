/* wcs.c — Celestial WCS (built-in TAN/SIN, WCSLIB for every other projection and distortions),
 * sky frames (ICRS, FK5, FK4, Galactic, ecliptic, supergalactic) and the spectral axis. */
#include "brewer.h"
#include <wcslib.h>   /* pkg-config gives -I…/include/wcslib */

/* -------------------------------------------------------------------------
 * WCSLIB transformation shared by an image and the grids derived from it
 * (HiPS cutouts, RGB composites). WCSLIB keeps scratch space in its structs,
 * so every call is made under the lock.
 * ------------------------------------------------------------------------- */
struct WcsShared {
    gint refs;
    struct wcsprm wcs;        /* the two image axes (celestial) */
    GMutex lock;
    char *cards;              /* the celestial WCS cards of the header (80 chars each) */
    int ncards;
    bool copyable;            /* derived grids can be written by copying and rescaling the cards */
};

void wcs_ref(FITSImage *img) { if (img->wl) g_atomic_int_inc(&img->wl->refs); }

void wcs_unref(FITSImage *img) {
    struct WcsShared *w = img->wl;
    img->wl = NULL;
    if (!w || !g_atomic_int_dec_and_test(&w->refs)) return;
    wcsfree(&w->wcs);
    g_mutex_clear(&w->lock);
    g_free(w->cards);
    g_free(w);
}

/* Projection: 0-based pixel → native longitude, latitude (deg) of the image's own frame */
static bool native_p2s(const FITSImage *img, double px, double py, double *lon, double *lat) {
    if (img->wl) {
        struct WcsShared *w = img->wl;
        double pix[2] = {img->wl_x0 + img->wl_d * px + 1.0, img->wl_y0 + img->wl_d * py + 1.0};
        double imc[2], phi, theta, world[2];
        int stat = 0;
        g_mutex_lock(&w->lock);
        int r = wcsp2s(&w->wcs, 1, 2, pix, imc, &phi, &theta, world, &stat);
        int ilng = w->wcs.lng, ilat = w->wcs.lat;
        g_mutex_unlock(&w->lock);
        if (r || stat) return false;
        double l = fmod(world[ilng], 360.0);
        *lon = l < 0 ? l + 360.0 : l;
        *lat = world[ilat];
        return isfinite(*lon) && isfinite(*lat);
    }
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
    *lon = ra;
    *lat = dec * (180.0 / M_PI);
    return true;
}

static bool native_s2p(const FITSImage *img, double lon, double lat, double *px, double *py) {
    if (img->wl) {
        struct WcsShared *w = img->wl;
        double world[2], phi, theta, imc[2], pix[2];
        int stat = 0;
        g_mutex_lock(&w->lock);
        world[w->wcs.lng] = lon;
        world[w->wcs.lat] = lat;
        int r = wcss2p(&w->wcs, 1, 2, world, &phi, &theta, imc, pix, &stat);
        g_mutex_unlock(&w->lock);
        if (r || stat || !isfinite(pix[0]) || !isfinite(pix[1])) return false;
        *px = (pix[0] - 1.0 - img->wl_x0) / img->wl_d;
        *py = (pix[1] - 1.0 - img->wl_y0) / img->wl_d;
        return true;
    }
    double ra = lon * (M_PI / 180.0);
    double dec = lat * (M_PI / 180.0);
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

/* -------------------------------------------------------------------------
 * Sky frames. Every frame other than ICRS and Galactic is one rotation to ICRS
 * (prec), after removing the E-terms for FK4: FK5 with IAU 1976 precession and
 * the ICRS frame bias; FK4 as astropy (Newcomb precession, E-terms of the equinox,
 * the FK4 rotation term at the epoch of observation); ecliptic of the FK5 equinox
 * (IAU 1980 obliquity); supergalactic (de Vaucouleurs) via Galactic.
 * ------------------------------------------------------------------------- */
static void rot_vec(const double m[3][3], bool transpose, double lon, double lat, double *olon, double *olat) {
    double l = lon * M_PI / 180.0, b = lat * M_PI / 180.0;
    double v[3] = {cos(b) * cos(l), cos(b) * sin(l), sin(b)}, o[3];
    for (int i = 0; i < 3; i++)
        o[i] = transpose ? m[0][i] * v[0] + m[1][i] * v[1] + m[2][i] * v[2]
                         : m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2];
    double ol = atan2(o[1], o[0]) * 180.0 / M_PI;
    *olon = ol < 0.0 ? ol + 360.0 : ol;
    *olat = asin(fmax(-1.0, fmin(1.0, o[2] / sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2])))) * 180.0 / M_PI;
}

static void mat_mul(const double a[3][3], const double b[3][3], double o[3][3]) {
    double t[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) t[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
    memcpy(o, t, sizeof(t));
}

static void mat_t(const double a[3][3], double o[3][3]) {
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) o[i][j] = a[j][i];
}

/* FK5 precession from Julian epoch ep0 to ep1 (IAU 1976; SLALIB sla_PREC) */
static void prec_fk5(double ep0, double ep1, double m[3][3]) {
    const double as2r = M_PI / 180.0 / 3600.0;
    double t0 = (ep0 - 2000.0) / 100.0, t = (ep1 - ep0) / 100.0, tas2r = t * as2r;
    double w = 2306.2181 + (1.39656 - 0.000139 * t0) * t0;
    double zeta = (w + ((0.30188 - 0.000344 * t0) + 0.017998 * t) * t) * tas2r;
    double z = (w + ((1.09468 + 0.000066 * t0) + 0.018203 * t) * t) * tas2r;
    double theta = ((2004.3109 + (-0.85330 - 0.000217 * t0) * t0) + ((-0.42665 - 0.000217 * t0) - 0.041833 * t) * t) * tas2r;
    prec_matrix(zeta, theta, z, m);
}

/* Frame → ICRS rotation for the image's frame, equinox and epoch */
static void frame_setup(FITSImage *img) {
    double rb[3][3], rbt[3][3], p[3][3], m[3][3];
    img->prec_on = false;
    icrs_bias_matrix(rb);
    mat_t(rb, rbt);
    switch (img->sky_frame) {
    case SKY_FK5:                        /* equinox → J2000, then FK5 → ICRS */
        prec_fk5(img->equinox, 2000.0, p);
        mat_mul(rbt, p, img->prec);
        img->prec_on = true;
        break;
    case SKY_ECL: {                      /* ecliptic → equator of the equinox → J2000 → ICRS */
        double t = (img->equinox - 2000.0) / 100.0;
        double eps = (84381.448 + (-46.8150 + (-0.00059 + 0.001813 * t) * t) * t) * M_PI / 180.0 / 3600.0;
        rot_axis_matrix(0, -eps, m);
        prec_fk5(img->equinox, 2000.0, p);
        mat_mul(p, m, m);
        mat_mul(rbt, m, img->prec);
        img->prec_on = true;
        break;
    }
    case SKY_FK4:
    case SKY_FK4NOE: {                   /* epoch: the date of observation, else the equinox (as astropy) */
        double ep = isfinite(img->obs_mjd) ? 2000.0 + (img->obs_mjd - 51544.5) / 365.25 : bepoch_to_jyear(img->equinox);
        fk4_setup(img->equinox, ep, img->prec, img->eterms);
        img->prec_on = true;
        break;
    }
    case SKY_SGAL: {                     /* rows of s: supergalactic axes in Galactic */
        double lp = 47.37 * M_PI / 180, bp = 6.32 * M_PI / 180, lo = 137.37 * M_PI / 180;
        double z[3] = {cos(bp) * cos(lp), cos(bp) * sin(lp), sin(bp)}, x[3] = {cos(lo), sin(lo), 0};
        double s[3][3], st[3][3], g[3][3];
        for (int j = 0; j < 3; j++) {
            s[0][j] = x[j];
            s[2][j] = z[j];
        }
        s[1][0] = z[1] * x[2] - z[2] * x[1];
        s[1][1] = z[2] * x[0] - z[0] * x[2];
        s[1][2] = z[0] * x[1] - z[1] * x[0];
        mat_t(s, st);
        mat_t(kEqToGal, g);              /* Galactic → ICRS */
        mat_mul(g, st, img->prec);
        img->prec_on = true;
        break;
    }
    default:
        break;
    }
}

/* Image frame → ICRS; Galactic → ICRS too (pix_to_world keeps l, b) */
static void frame_to_icrs(const FITSImage *img, double lon, double lat, double *ra, double *dec) {
    if (img->sky_frame == SKY_GAL) sph_rotate(lon, lat, false, ra, dec);
    else if (img->sky_frame == SKY_FK4 || img->sky_frame == SKY_FK4NOE)
        fk4_apply(img->prec, img->eterms, img->sky_frame == SKY_FK4, lon, lat, ra, dec);
    else if (img->prec_on) rot_vec(img->prec, false, lon, lat, ra, dec);
    else { *ra = lon; *dec = lat; }
}

static void icrs_to_frame(const FITSImage *img, double ra, double dec, double *lon, double *lat) {
    if (img->sky_frame == SKY_GAL) sph_rotate(ra, dec, true, lon, lat);
    else if (img->sky_frame == SKY_FK4 || img->sky_frame == SKY_FK4NOE)
        fk4_unapply(img->prec, img->eterms, img->sky_frame == SKY_FK4, ra, dec, lon, lat);
    else if (img->prec_on) rot_vec(img->prec, true, ra, dec, lon, lat);
    else { *lon = ra; *lat = dec; }
}

/* -------------------------------------------------------------------------
 * Public conversions. pix_to_world gives ICRS RA/Dec, or l, b for Galactic
 * images; pix_to_icrs always gives ICRS.
 * ------------------------------------------------------------------------- */
bool pix_to_world(const FITSImage *img, double px, double py, double *ra_deg, double *dec_deg) {
    if (!img->has_wcs) return false;
    double lon, lat;
    if (!native_p2s(img, px, py, &lon, &lat)) return false;
    if (img->sky_frame == SKY_ICRS || img->sky_frame == SKY_GAL) { *ra_deg = lon; *dec_deg = lat; return true; }
    frame_to_icrs(img, lon, lat, ra_deg, dec_deg);
    return true;
}

bool world_to_pix(const FITSImage *img, double ra_deg, double dec_deg, double *px, double *py) {
    if (!img->has_wcs) return false;
    double lon = ra_deg, lat = dec_deg;
    if (img->sky_frame != SKY_ICRS && img->sky_frame != SKY_GAL) icrs_to_frame(img, ra_deg, dec_deg, &lon, &lat);
    return native_s2p(img, lon, lat, px, py);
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

/* Name of the image's sky frame, e.g. "FK4 B1950" */
const char *sky_frame_name(const FITSImage *img, char *buf, size_t n) {
    switch (img->sky_frame) {
    case SKY_FK5: snprintf(buf, n, "FK5 J%g", img->equinox); break;
    case SKY_FK4: snprintf(buf, n, "FK4 B%g", img->equinox); break;
    case SKY_FK4NOE: snprintf(buf, n, "FK4-NO-E B%g", img->equinox); break;
    case SKY_GAL: snprintf(buf, n, "Galactic"); break;
    case SKY_ECL: snprintf(buf, n, "ecliptic J%g", img->equinox); break;
    case SKY_SGAL: snprintf(buf, n, "supergalactic"); break;
    default: snprintf(buf, n, "ICRS"); break;
    }
    return buf;
}

/* -------------------------------------------------------------------------
 * Reading the celestial WCS of a header (cards: 80-char records, no separators)
 * ------------------------------------------------------------------------- */
static bool card_key(const char *card, char *key) {
    int k = 0;
    while (k < 8 && card[k] != ' ' && card[k] != '=') { key[k] = card[k]; k++; }
    key[k] = 0;
    return k > 0 && card[8] == '=';
}

static bool card_str(const char *cards, int n, const char *key, char *out, size_t on) {
    for (int i = n - 1; i >= 0; i--) {            /* the last occurrence wins */
        const char *c = cards + (size_t)i * 80;
        char k[9];
        if (!card_key(c, k) || strcmp(k, key)) continue;
        char v[72];
        memcpy(v, c + 10, 70);
        v[70] = 0;
        char *q = strchr(v, '\'');
        if (q) {
            char *e = strchr(q + 1, '\'');
            if (e) *e = 0;
            snprintf(out, on, "%s", q + 1);
        } else {
            char *sl = strchr(v, '/');
            if (sl) *sl = 0;
            snprintf(out, on, "%s", v);
        }
        g_strstrip(out);
        return true;
    }
    return false;
}

static bool card_num(const char *cards, int n, const char *key, double *v) {
    char s[80];
    if (!card_str(cards, n, key, s, sizeof s) || !s[0]) return false;
    char *e = NULL;
    for (char *p = s; *p; p++) if (*p == 'D' || *p == 'd') *p = 'E';   /* Fortran exponents */
    *v = g_ascii_strtod(s, &e);
    return e != s;
}

/* Is this keyword part of the celestial WCS of axes 1 and 2 (primary description)? */
static bool is_wcs_key(const char *k) {
    static const char *const exact[] = {"CTYPE1", "CTYPE2", "CUNIT1", "CUNIT2", "CRVAL1", "CRVAL2", "CRPIX1", "CRPIX2",
                                        "CDELT1", "CDELT2", "CROTA1", "CROTA2", "CD1_1", "CD1_2", "CD2_1", "CD2_2",
                                        "PC1_1", "PC1_2", "PC2_1", "PC2_2", "CD001001", "CD001002", "CD002001", "CD002002",
                                        "PC001001", "PC001002", "PC002001", "PC002002", "LONPOLE", "LATPOLE", "RADESYS",
                                        "RADECSYS", "EQUINOX", "EPOCH", "MJD-OBS", "DATE-OBS", "A_ORDER", "B_ORDER",
                                        "AP_ORDER", "BP_ORDER", "A_DMAX", "B_DMAX", "PROJP1", "PROJP2", NULL};
    for (int i = 0; exact[i]; i++) if (!strcmp(k, exact[i])) return true;
    if ((!strncmp(k, "PV1_", 4) || !strncmp(k, "PV2_", 4) || !strncmp(k, "PS1_", 4) || !strncmp(k, "PS2_", 4)) && isdigit((unsigned char)k[4])) return true;
    const char *p = k;
    if (!strncmp(p, "AP_", 3) || !strncmp(p, "BP_", 3)) p += 3;
    else if (!strncmp(p, "A_", 2) || !strncmp(p, "B_", 2)) p += 2;
    else return false;
    int a, b;
    char tail;
    return sscanf(p, "%d_%d%c", &a, &b, &tail) == 2;
}

/* DATE-OBS ("YYYY-MM-DD[Thh:mm:ss]", or the old "DD/MM/YY") → MJD; NAN if unreadable */
static double date_obs_mjd(const char *s) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0;
    double sec = 0;
    if (sscanf(s, "%d-%d-%d", &y, &mo, &d) == 3) sscanf(s, "%*d-%*d-%*dT%d:%d:%lf", &h, &mi, &sec);
    else if (sscanf(s, "%d/%d/%d", &d, &mo, &y) == 3) y += y < 100 ? 1900 : 0;
    else return NAN;
    if (mo < 1 || mo > 12 || d < 1 || d > 31) return NAN;
    /* days from civil (proleptic Gregorian) */
    int yy = y - (mo <= 2), era = (yy >= 0 ? yy : yy - 399) / 400, yoe = yy - era * 400;
    int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    double days = era * 146097.0 + doe - 719468.0;               /* days since 1970-01-01 */
    return days + 40587.0 + (h + mi / 60.0 + sec / 3600.0) / 24.0;
}

/* Read the celestial WCS: projection, sky frame, and WCSLIB when the built-in TAN/SIN
 * is not enough. hdr: the header cards (80 chars each, ncards of them). */
void wcs_from_header(FITSImage *img, const char *hdr, int ncards, const long *naxes, int naxis) {
    char c1[72] = "", c2[72] = "";
    card_str(hdr, ncards, "CTYPE1", c1, sizeof c1);
    card_str(hdr, ncards, "CTYPE2", c2, sizeof c2);
    bool lon1 = !strncmp(c1, "RA", 2) || !strncmp(c1, "GLON", 4) || !strncmp(c1, "ELON", 4) || !strncmp(c1, "SLON", 4) ||
                !strncmp(c1, "HLON", 4);
    bool lat1 = !strncmp(c1, "DEC", 3) || !strncmp(c1, "GLAT", 4) || !strncmp(c1, "ELAT", 4) || !strncmp(c1, "SLAT", 4) ||
                !strncmp(c1, "HLAT", 4);
    bool lon2 = !strncmp(c2, "RA", 2) || !strncmp(c2, "GLON", 4) || !strncmp(c2, "ELON", 4) || !strncmp(c2, "SLON", 4) ||
                !strncmp(c2, "HLON", 4);
    bool lat2 = !strncmp(c2, "DEC", 3) || !strncmp(c2, "GLAT", 4) || !strncmp(c2, "ELAT", 4) || !strncmp(c2, "SLAT", 4) ||
                !strncmp(c2, "HLAT", 4);
    if (!((lon1 && lat2) || (lat1 && lon2))) {
        if (c1[0] || c2[0]) snprintf(img->wcs_note, sizeof img->wcs_note, "No celestial axes on the image plane (%s, %s).", c1, c2);
        return;
    }
    const char *cl = lon1 ? c1 : c2;
    /* sky frame */
    char rs[72] = "";
    double eq = NAN;
    if (!card_str(hdr, ncards, "RADESYS", rs, sizeof rs)) card_str(hdr, ncards, "RADECSYS", rs, sizeof rs);
    if (!card_num(hdr, ncards, "EQUINOX", &eq)) card_num(hdr, ncards, "EPOCH", &eq);
    char dobs[72];
    img->obs_mjd = NAN;
    if (!card_num(hdr, ncards, "MJD-OBS", &img->obs_mjd) && card_str(hdr, ncards, "DATE-OBS", dobs, sizeof dobs))
        img->obs_mjd = date_obs_mjd(dobs);
    for (char *p = rs; *p; p++) *p = (char)toupper((unsigned char)*p);
    if (!strncmp(cl, "GLON", 4)) img->sky_frame = SKY_GAL;
    else if (!strncmp(cl, "SLON", 4)) img->sky_frame = SKY_SGAL;
    else if (!strncmp(cl, "ELON", 4) || !strncmp(cl, "HLON", 4)) { img->sky_frame = SKY_ECL; img->equinox = isfinite(eq) ? eq : 2000.0; }
    else if (!strcmp(rs, "ICRS")) img->sky_frame = SKY_ICRS;
    else if (!strcmp(rs, "FK5") || !strcmp(rs, "GAPPT")) { img->sky_frame = SKY_FK5; img->equinox = isfinite(eq) ? eq : 2000.0; }
    else if (!strcmp(rs, "FK4")) { img->sky_frame = SKY_FK4; img->equinox = isfinite(eq) ? eq : 1950.0; }
    else if (!strcmp(rs, "FK4-NO-E")) { img->sky_frame = SKY_FK4NOE; img->equinox = isfinite(eq) ? eq : 1950.0; }
    else if (!isfinite(eq)) img->sky_frame = SKY_ICRS;                       /* FITS defaults */
    else if (eq < 1984.0) { img->sky_frame = SKY_FK4; img->equinox = eq; }
    else { img->sky_frame = SKY_FK5; img->equinox = eq; }
    if (img->sky_frame == SKY_FK5 && fabs(img->equinox - 2000.0) < 1e-9) img->equinox = 2000.0;
    img->is_galactic = img->sky_frame == SKY_GAL;
    frame_setup(img);

    /* projection code: the last three letters of "RA---ZEA-SIP" style types */
    const char *dash = strchr(cl, '-');
    char code[8] = "";
    if (dash) {
        while (*dash == '-') dash++;
        snprintf(code, sizeof code, "%.3s", dash);
    }
    /* distortion conventions: SIP, DSS as suffixes; TPV, TNX (TAN) and ZPX (ZPN) as projection codes */
    const char *dname = strstr(cl, "-SIP") ? "SIP" : strstr(cl, "-DSS") ? "DSS" : !strcmp(code, "TPV") ? "TPV" :
                        !strcmp(code, "TNX") ? "TNX" : !strcmp(code, "ZPX") ? "ZPX" : NULL;
    if (!strcmp(code, "TPV") || !strcmp(code, "TNX")) snprintf(code, sizeof code, "TAN");
    else if (!strcmp(code, "ZPX")) snprintf(code, sizeof code, "ZPN");
    snprintf(img->proj, sizeof img->proj, "%s", code[0] ? code : "CAR");
    bool distort = dname != NULL;
    bool simple = lon1 && (!strcmp(code, "TAN") || !strcmp(code, "SIN")) && !distort && (int)strlen(cl) == 8;
    double v;
    bool lookup = false;             /* distortion keywords that derived grids cannot carry over */
    for (int i = 0; i < ncards; i++) {
        char k[9];
        if (!card_key(hdr + (size_t)i * 80, k)) continue;
        if (!strncmp(k, "DP1", 3) || !strncmp(k, "DP2", 3) || !strncmp(k, "DQ1", 3) || !strncmp(k, "DQ2", 3) ||
            !strncmp(k, "CPDIS", 5) || !strncmp(k, "CQDIS", 5) || !strncmp(k, "WAT", 3) || !strncmp(k, "AMDX", 4)) lookup = true;
        if (!strncmp(k, "PV", 2) || !strncmp(k, "PROJP", 5) || !strcmp(k, "A_ORDER") || !strcmp(k, "B_ORDER")) simple = false;
    }
    if (lookup) simple = false;
    if (simple && card_num(hdr, ncards, "LONPOLE", &v) && fabs(v - 180.0) > 1e-9) simple = false;

    if (simple) {
        img->has_wcs = true;
        img->is_sin_proj = !strcmp(code, "SIN");
        img->crpix1 = img->crpix2 = 1.0;
        card_num(hdr, ncards, "CRVAL1", &img->crval1);
        card_num(hdr, ncards, "CRVAL2", &img->crval2);
        card_num(hdr, ncards, "CRPIX1", &img->crpix1);
        card_num(hdr, ncards, "CRPIX2", &img->crpix2);
        double cd11 = 0;
        if (card_num(hdr, ncards, "CD1_1", &cd11)) {
            img->cd11 = cd11;
            card_num(hdr, ncards, "CD1_2", &img->cd12);
            card_num(hdr, ncards, "CD2_1", &img->cd21);
            card_num(hdr, ncards, "CD2_2", &img->cd22);
        } else {
            double cdelt1 = 0, cdelt2 = 0, crota2 = 0;
            card_num(hdr, ncards, "CDELT1", &cdelt1);
            card_num(hdr, ncards, "CDELT2", &cdelt2);
            double pc11 = 1, pc12 = 0, pc21 = 0, pc22 = 1;
            if (card_num(hdr, ncards, "PC1_1", &pc11) | card_num(hdr, ncards, "PC1_2", &pc12) |
                card_num(hdr, ncards, "PC2_1", &pc21) | card_num(hdr, ncards, "PC2_2", &pc22)) {
                img->cd11 = cdelt1 * pc11;
                img->cd12 = cdelt1 * pc12;
                img->cd21 = cdelt2 * pc21;
                img->cd22 = cdelt2 * pc22;
            } else {
                card_num(hdr, ncards, "CROTA2", &crota2);
                double rad = crota2 * (M_PI / 180.0);
                img->cd11 = cdelt1 * cos(rad);
                img->cd12 = -cdelt2 * sin(rad);
                img->cd21 = cdelt1 * sin(rad);
                img->cd22 = cdelt2 * cos(rad);
            }
        }
        if (fabs(img->cd11 * img->cd22 - img->cd12 * img->cd21) < 1e-30) {
            img->has_wcs = false;
            snprintf(img->wcs_note, sizeof img->wcs_note, "The pixel scale is zero (CDELT / CD keywords).");
        }
        return;
    }

    /* ---- WCSLIB ---- */
    int nreject = 0, nwcs = 0;
    struct wcsprm *all = NULL;
    char *h = g_malloc((size_t)ncards * 80 + 1);
    memcpy(h, hdr, (size_t)ncards * 80);
    h[(size_t)ncards * 80] = 0;
    int r = wcspih(h, ncards, WCSHDR_all, 0, &nreject, &nwcs, &all);
    g_free(h);
    int pick = -1;
    for (int i = 0; r == 0 && i < nwcs; i++) if (all[i].alt[0] == ' ' || all[i].alt[0] == 0) { pick = i; break; }
    if (pick < 0) {
        snprintf(img->wcs_note, sizeof img->wcs_note, "WCSLIB could not read the celestial WCS (%s).", cl);
        if (all) wcsvfree(&nwcs, &all);
        return;
    }
    int nax[MAX_NAXIS] = {0}, stat[NWCSFIX];
    for (int i = 0; i < naxis && i < MAX_NAXIS && i < all[pick].naxis; i++) nax[i] = (int)naxes[i];
    wcsfix(0, nax, &all[pick], stat);          /* NCP → SIN, AIPS conventions, units, … */
    struct WcsShared *w = g_new0(struct WcsShared, 1);
    w->refs = 1;
    g_mutex_init(&w->lock);
    w->wcs.flag = -1;
    int nsub = 2, axes[2] = {1, 2};
    r = wcssub(1, &all[pick], &nsub, axes, &w->wcs);
    wcsvfree(&nwcs, &all);
    if (r == 0) r = wcsset(&w->wcs);
    if (r || w->wcs.lng < 0 || w->wcs.lat < 0) {
        snprintf(img->wcs_note, sizeof img->wcs_note, "WCSLIB could not set up the %s projection: %s", code,
                 r ? wcs_errmsg[r] : "no celestial axes");
        img->wl = w;
        wcs_unref(img);
        return;
    }
    /* the celestial cards, for writing derived grids */
    w->cards = g_malloc((size_t)ncards * 80 + 1);
    for (int i = 0; i < ncards; i++) {
        char k[9];
        if (card_key(hdr + (size_t)i * 80, k) && is_wcs_key(k)) memcpy(w->cards + (size_t)(w->ncards++) * 80, hdr + (size_t)i * 80, 80);
    }
    w->cards[(size_t)w->ncards * 80] = 0;
    w->copyable = !lookup && (!dname || !strcmp(dname, "SIP") || !strcmp(dname, "TPV"));
    img->wl = w;
    img->wl_x0 = img->wl_y0 = 0.0;
    img->wl_d = 1.0;
    img->has_wcs = true;
    img->is_sin_proj = !strcmp(code, "SIN");
    /* reference values and the local CD matrix at the image centre (pixel scale, north, beam) */
    img->crpix1 = w->wcs.crpix[0];
    img->crpix2 = w->wcs.crpix[1];
    img->crval1 = w->wcs.crval[w->wcs.lng];
    img->crval2 = w->wcs.crval[w->wcs.lat];
    double cx = 0.5 * (naxes[0] - 1), cy = 0.5 * (naxes[1] - 1), l0, b0, l1, b1, l2, b2;
    if (native_p2s(img, cx, cy, &l0, &b0) && native_p2s(img, cx + 1, cy, &l1, &b1) && native_p2s(img, cx, cy + 1, &l2, &b2)) {
        double cb = cos(b0 * M_PI / 180.0);
        double d1 = remainder(l1 - l0, 360.0), d2 = remainder(l2 - l0, 360.0);
        img->cd11 = d1 * cb; img->cd21 = b1 - b0;
        img->cd12 = d2 * cb; img->cd22 = b2 - b0;
    }
    if (fabs(img->cd11 * img->cd22 - img->cd12 * img->cd21) < 1e-30) {
        img->has_wcs = false;
        snprintf(img->wcs_note, sizeof img->wcs_note, "The %s projection gives no valid position at the image centre.", code);
        wcs_unref(img);
    } else if (distort) {
        snprintf(img->wcs_note, sizeof img->wcs_note, "%s projection with %s distortion.", code, dname);
    }
}

/* A grid derived from src: pixel p ↔ src pixel x0 + d·p + (d−1)/2 (cutouts, binning) */
void wcs_derive(const FITSImage *src, FITSImage *o, double x0, double y0, int d) {
    o->has_wcs = src->has_wcs;
    o->is_sin_proj = src->is_sin_proj;
    o->is_galactic = src->is_galactic;
    o->sky_frame = src->sky_frame;
    o->equinox = src->equinox;
    memcpy(o->prec, src->prec, sizeof o->prec);
    memcpy(o->eterms, src->eterms, sizeof o->eterms);
    o->obs_mjd = src->obs_mjd;
    o->prec_on = src->prec_on;
    snprintf(o->proj, sizeof o->proj, "%s", src->proj);
    o->crval1 = src->crval1;
    o->crval2 = src->crval2;
    o->cd11 = src->cd11 * d; o->cd12 = src->cd12 * d;
    o->cd21 = src->cd21 * d; o->cd22 = src->cd22 * d;
    o->crpix1 = (src->crpix1 - 1.0 - x0 - (d - 1) * 0.5) / d + 1.0;
    o->crpix2 = (src->crpix2 - 1.0 - y0 - (d - 1) * 0.5) / d + 1.0;
    o->wl = src->wl;
    if (o->wl) {
        wcs_ref(o);
        o->wl_x0 = src->wl_x0 + src->wl_d * (x0 + (d - 1) * 0.5);
        o->wl_y0 = src->wl_y0 + src->wl_d * (y0 + (d - 1) * 0.5);
        o->wl_d = src->wl_d * d;
    }
}

/* Unit vector, in pixel coordinates (x right, y up), of the direction at position angle pa_deg
 * (from north through east, in the image's own sky frame) at pixel (px, py): small steps along
 * the great circle both ways (a central difference), projected back. Without a WCS: north up,
 * east left. */
static bool pa_step(const FITSImage *im, double lon, double lat, double t, double rho, double *qx, double *qy) {
    double b = lat * M_PI / 180.0;
    double b2 = asin(fmax(-1.0, fmin(1.0, sin(b) * cos(rho) + cos(b) * sin(rho) * cos(t))));
    double dl = atan2(sin(t) * sin(rho) * cos(b), cos(rho) - sin(b) * sin(b2));
    return native_s2p(im, lon + dl * 180.0 / M_PI, b2 * 180.0 / M_PI, qx, qy);
}

bool wcs_pa_direction(const FITSImage *im, double px, double py, double pa_deg, double *dx, double *dy) {
    double t = pa_deg * M_PI / 180.0;
    if (!im->has_wcs) { *dx = -sin(t); *dy = cos(t); return true; }
    double lon, lat, ax, ay, bx, by;
    if (!native_p2s(im, px, py, &lon, &lat)) return false;
    double ps = pixel_scale_arcsec(im);
    double rho = 0.1 * (ps > 0 ? ps : 1.0) / 3600.0 * M_PI / 180.0;    /* a tenth of a pixel */
    if (!pa_step(im, lon, lat, t, rho, &ax, &ay) || !pa_step(im, lon, lat, t + M_PI, rho, &bx, &by)) return false;
    double ux = ax - bx, uy = ay - by, n = hypot(ux, uy);
    if (!(n > 0) || !isfinite(n)) return false;
    *dx = ux / n;
    *dy = uy / n;
    return true;
}

/* Local Jacobian at pixel (px, py), in arcsec per pixel, in the image's own frame:
 * J[0] = (∂east/∂x, ∂east/∂y), J[1] = (∂north/∂x, ∂north/∂y). Central differences of ±0.5 px. */
bool wcs_local_jacobian(const FITSImage *im, double px, double py, double J[2][2]) {
    if (!im->has_wcs) return false;
    double l0, b0, l[4], b[4];
    static const double off[4][2] = {{0.5, 0}, {-0.5, 0}, {0, 0.5}, {0, -0.5}};
    if (!native_p2s(im, px, py, &l0, &b0)) return false;
    for (int k = 0; k < 4; k++)
        if (!native_p2s(im, px + off[k][0], py + off[k][1], &l[k], &b[k])) return false;
    double cb = cos(b0 * M_PI / 180.0) * 3600.0;
    J[0][0] = remainder(l[0] - l[1], 360.0) * cb;
    J[0][1] = remainder(l[2] - l[3], 360.0) * cb;
    J[1][0] = (b[0] - b[1]) * 3600.0;
    J[1][1] = (b[2] - b[3]) * 3600.0;
    return isfinite(J[0][0] + J[0][1] + J[1][0] + J[1][1]);
}

/* Do two images have the same celestial pixel grid? */
bool wcs_same_grid(const FITSImage *a, const FITSImage *b) {
    if (a->has_wcs != b->has_wcs) return false;
    if (!a->has_wcs) return true;
    if (fabs(a->crpix1 - b->crpix1) > 1e-6 || fabs(a->crpix2 - b->crpix2) > 1e-6 || fabs(a->crval1 - b->crval1) > 1e-9 ||
        fabs(a->crval2 - b->crval2) > 1e-9 || fabs(a->cd11 - b->cd11) > 1e-12 || fabs(a->cd12 - b->cd12) > 1e-12 ||
        fabs(a->cd21 - b->cd21) > 1e-12 || fabs(a->cd22 - b->cd22) > 1e-12 || a->is_sin_proj != b->is_sin_proj ||
        a->sky_frame != b->sky_frame || fabs(a->equinox - b->equinox) > 1e-9 || strcmp(a->proj, b->proj) ||
        !a->wl != !b->wl)
        return false;
    if ((a->sky_frame == SKY_FK4 || a->sky_frame == SKY_FK4NOE) && memcmp(a->prec, b->prec, sizeof a->prec)) return false;
    if (!a->wl) return true;
    if (a->wl_x0 != b->wl_x0 || a->wl_y0 != b->wl_y0 || a->wl_d != b->wl_d) return false;
    return a->wl == b->wl || (a->wl->ncards == b->wl->ncards && !memcmp(a->wl->cards, b->wl->cards, (size_t)a->wl->ncards * 80));
}

/* Write the celestial WCS of grid o (2 axes) */
void wcs_write_keys(fitsfile *fp, const FITSImage *o, int *st) {
    if (!o->has_wcs) return;
    if (o->wl && !o->wl->copyable) {   /* DSS, TNX, ZPX, lookup tables: the local TAN approximation */
        FITSImage t = *o;
        t.wl = NULL;
        t.is_sin_proj = false;
        t.crpix1 = (o->width + 1) * 0.5;
        t.crpix2 = (o->height + 1) * 0.5;
        double a, b;
        if (native_p2s(o, t.crpix1 - 1.0, t.crpix2 - 1.0, &a, &b)) { t.crval1 = a; t.crval2 = b; }
        fits_write_comment(fp, "Celestial WCS: TAN approximation at the centre; the original distortion is not carried over", st);
        wcs_write_keys(fp, &t, st);
        return;
    }
    if (o->wl) {                       /* copy the original cards, shifted and scaled */
        const struct WcsShared *w = o->wl;
        double X0 = o->wl_x0, Y0 = o->wl_y0, D = o->wl_d;
        for (int i = 0; i < w->ncards; i++) {
            char card[81], k[9];
            memcpy(card, w->cards + (size_t)i * 80, 80);
            card[80] = 0;
            card_key(card, k);
            double v;
            bool num = card_num(card, 1, k, &v);
            int p = 0, q = 0;
            const char *t = !strncmp(k, "AP_", 3) || !strncmp(k, "BP_", 3) ? k + 3 : (!strncmp(k, "A_", 2) || !strncmp(k, "B_", 2)) ? k + 2 : NULL;
            if (num && !strcmp(k, "CRPIX1")) v = (v - 1.0 - X0) / D + 1.0;
            else if (num && !strcmp(k, "CRPIX2")) v = (v - 1.0 - Y0) / D + 1.0;
            else if (num && (!strncmp(k, "CDELT", 5) || (!strncmp(k, "CD", 2) && strchr(k, '_')) || !strncmp(k, "CD00", 4))) v *= D;
            else if (num && t && sscanf(t, "%d_%d", &p, &q) == 2) v *= pow(D, p + q - 1);   /* SIP coefficients */
            else {
                fits_write_record(fp, card, st);
                continue;
            }
            fits_update_key(fp, TDOUBLE, k, &v, NULL, st);
        }
        return;
    }
    const char *proj = o->is_sin_proj ? "SIN" : "TAN";
    char c1[16], c2[16];
    const char *ax = o->sky_frame == SKY_GAL ? "GLONGLAT" : o->sky_frame == SKY_ECL ? "ELONELAT" :
                     o->sky_frame == SKY_SGAL ? "SLONSLAT" : "RA--DEC-";
    snprintf(c1, sizeof(c1), "%.4s-%s", ax, proj);
    snprintf(c2, sizeof(c2), "%.4s-%s", ax + 4, proj);
    double v;
    fits_update_key(fp, TSTRING, "CTYPE1", c1, NULL, st);
    fits_update_key(fp, TSTRING, "CTYPE2", c2, NULL, st);
    v = o->crval1; fits_update_key(fp, TDOUBLE, "CRVAL1", &v, NULL, st);
    v = o->crval2; fits_update_key(fp, TDOUBLE, "CRVAL2", &v, NULL, st);
    v = o->crpix1; fits_update_key(fp, TDOUBLE, "CRPIX1", &v, NULL, st);
    v = o->crpix2; fits_update_key(fp, TDOUBLE, "CRPIX2", &v, NULL, st);
    v = o->cd11; fits_update_key(fp, TDOUBLE, "CD1_1", &v, NULL, st);
    v = o->cd12; fits_update_key(fp, TDOUBLE, "CD1_2", &v, NULL, st);
    v = o->cd21; fits_update_key(fp, TDOUBLE, "CD2_1", &v, NULL, st);
    v = o->cd22; fits_update_key(fp, TDOUBLE, "CD2_2", &v, NULL, st);
    if (o->sky_frame != SKY_GAL && o->sky_frame != SKY_SGAL) {
        const char *rs = o->sky_frame == SKY_FK5 || o->sky_frame == SKY_ECL ? "FK5" : o->sky_frame == SKY_FK4 ? "FK4" :
                         o->sky_frame == SKY_FK4NOE ? "FK4-NO-E" : "ICRS";
        fits_update_key(fp, TSTRING, "RADESYS", (char *)rs, NULL, st);
        v = o->sky_frame == SKY_ICRS ? 2000.0 : o->equinox;
        fits_update_key(fp, TDOUBLE, "EQUINOX", &v, NULL, st);
        if ((o->sky_frame == SKY_FK4 || o->sky_frame == SKY_FK4NOE) && isfinite(o->obs_mjd)) {
            v = o->obs_mjd;
            fits_update_key(fp, TDOUBLE, "MJD-OBS", &v, "epoch of observation (for FK4)", st);
        }
    }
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

