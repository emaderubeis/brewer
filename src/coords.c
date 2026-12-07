/* coords.c — Sky systems: ICRS, FK5 J2000, FK4 B1950, Galactic. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * Celestial systems for region editing: ICRS, FK5 (J2000), FK4 (B1950),
 * Galactic. Positions only (no proper motion), FK4 at epoch B1950.
 * ------------------------------------------------------------------------- */

static void sph2vec(double lon, double lat, double v[3]) {
    double a = lon * M_PI / 180.0, d = lat * M_PI / 180.0;
    v[0] = cos(d) * cos(a); v[1] = cos(d) * sin(a); v[2] = sin(d);
}
static void vec2sph(const double v[3], double *lon, double *lat) {
    double r = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    *lon = atan2(v[1], v[0]) * 180.0 / M_PI;
    if (*lon < 0) *lon += 360.0;
    *lat = asin(fmax(-1.0, fmin(1.0, v[2] / r))) * 180.0 / M_PI;
}
static void mat_vec(const double m[3][3], const double v[3], double o[3], bool transpose) {
    for (int i = 0; i < 3; i++)
        o[i] = transpose ? m[0][i] * v[0] + m[1][i] * v[1] + m[2][i] * v[2]
                         : m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2];
}

/* ICRS → FK5 J2000 orientation (USNO Circular 179; Mignard & Froeschlé 2000), as in astropy */
static void frame_bias_matrix(double rb[3][3]) {
    const double mas = M_PI / 180.0 / 3600000.0;
    const double eta0 = -19.9 * mas, xi0 = 9.1 * mas, da0 = -22.9 * mas;
    double a = da0, b = xi0, c = -eta0;
    double Rz[3][3] = {{cos(a), sin(a), 0}, {-sin(a), cos(a), 0}, {0, 0, 1}};
    double Ry[3][3] = {{cos(b), 0, -sin(b)}, {0, 1, 0}, {sin(b), 0, cos(b)}};
    double Rx[3][3] = {{1, 0, 0}, {0, cos(c), sin(c)}, {0, -sin(c), cos(c)}};
    double t[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            t[i][j] = 0;
            for (int k = 0; k < 3; k++) t[i][j] += Ry[i][k] * Rz[k][j];
        }
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            rb[i][j] = 0;
            for (int k = 0; k < 3; k++) rb[i][j] += Rx[i][k] * t[k][j];
        }
}

/* FK4 (B1950, E-terms removed) → FK5 (J2000) rotation: Murray 1989, A&A 218, 325, eq. 28
 * (the matrix used by astropy; positions at epoch B1950) */
static const double kB1950ToJ2000[3][3] = {
    {0.9999256794956877, -0.0111814832204662, -0.0048590038153592},
    {0.0111814832391717, +0.9999374848933135, -0.0000271625947142},
    {0.0048590037723143, -0.0000271702937440, +0.9999881946023742}};
/* E-terms of aberration at B1950 */
static const double kEterms[3] = {-1.6255741516894347e-06, -3.191905371563791e-07, -1.384290671929659e-07};

void icrs_to_sys(int cs, double ra, double dec, double *a, double *b) {
    if (cs == CS_GAL) { sph_rotate(ra, dec, true, a, b); return; }
    if (cs == CS_ICRS || cs == CS_IMAGE) { *a = ra; *b = dec; return; }
    double v[3], f5[3], rb[3][3];
    sph2vec(ra, dec, v);
    frame_bias_matrix(rb);
    mat_vec(rb, v, f5, false);
    if (cs == CS_FK5) { vec2sph(f5, a, b); return; }
    /* FK5 → FK4 without E-terms, then add the E-terms (iterated as astropy does) */
    double r[3];
    mat_vec(kB1950ToJ2000, f5, r, true);
    double r0[3] = {r[0], r[1], r[2]}, rr[3] = {r[0], r[1], r[2]};
    for (int it = 0; it < 10; it++) {
        double dot = kEterms[0] * rr[0] + kEterms[1] * rr[1] + kEterms[2] * rr[2];
        double n[3];
        for (int i = 0; i < 3; i++) n[i] = (r0[i] + kEterms[i]) / (1.0 + dot);
        double nn = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int i = 0; i < 3; i++) rr[i] = n[i] / nn;
    }
    vec2sph(rr, a, b);
}

void sys_to_icrs(int cs, double a, double b, double *ra, double *dec) {
    if (cs == CS_GAL) { sph_rotate(a, b, false, ra, dec); return; }
    if (cs == CS_ICRS || cs == CS_IMAGE) { *ra = a; *dec = b; return; }
    double v[3], f5[3], rb[3][3];
    sph2vec(a, b, v);
    if (cs == CS_FK4) {                  /* remove E-terms, rotate to FK5 J2000 */
        double dot = kEterms[0] * v[0] + kEterms[1] * v[1] + kEterms[2] * v[2];
        double r[3];
        for (int i = 0; i < 3; i++) r[i] = v[i] - kEterms[i] + dot * v[i];
        mat_vec(kB1950ToJ2000, r, f5, false);
    } else {
        memcpy(f5, v, sizeof(f5));
    }
    frame_bias_matrix(rb);
    double w[3];
    mat_vec(rb, f5, w, true);
    vec2sph(w, ra, dec);
}

