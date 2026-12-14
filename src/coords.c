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

/* Besselian epoch → Julian date, Julian epoch (ERFA epb2jd, epj) */
static double bepoch_to_jd(double b) { return 2415020.31352 + (b - 1900.0) * 365.242198781; }
double bepoch_to_jyear(double b) { return 2000.0 + (bepoch_to_jd(b) - 2451545.0) / 365.25; }

/* E-terms of aberration for a Besselian equinox (as astropy's fk4_e_terms) */
static void fk4_eterms(double equinox, double e[3]) {
    double jd = bepoch_to_jd(equinox);
    double T = (jd - bepoch_to_jd(1950.0)) / 36525.0;
    double ek = (0.0056932 * M_PI / 180.0) * ((-0.000000126 * T - 0.00004193) * T + 0.01673011);
    double g = ((((0.012 * T + 1.65) * T + 6190.67) * T + 1015489.951) / 3600.0) * M_PI / 180.0;
    double t = (jd - 2451545.0) / 36525.0;
    double o = (84381.448 + (-46.8150 + (-0.00059 + 0.001813 * t) * t) * t) * M_PI / 648000.0;   /* IAU 1980 obliquity */
    e[0] = ek * sin(g);
    e[1] = -ek * cos(g) * cos(o);
    e[2] = -ek * cos(g) * sin(o);
}

static void mat3_mul(const double a[3][3], const double b[3][3], double o[3][3]) {
    double t[3][3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) t[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
    memcpy(o, t, sizeof(t));
}

/* Rotation of the reference frame about axis ax (0 x, 1 y, 2 z) by phi radians */
void rot_axis_matrix(int ax, double phi, double m[3][3]) {
    double c = cos(phi), s = sin(phi);
    memset(m, 0, sizeof(double) * 9);
    m[ax][ax] = 1.0;
    int i = (ax + 1) % 3, j = (ax + 2) % 3;
    m[i][i] = c; m[i][j] = s; m[j][i] = -s; m[j][j] = c;
}

/* Rz(−z)·Ry(θ)·Rz(−ζ), the precession matrix from the three equatorial precession angles */
void prec_matrix(double zeta, double theta, double z, double m[3][3]) {
    double r1[3][3], r2[3][3], r3[3][3];
    rot_axis_matrix(2, -zeta, r1);
    rot_axis_matrix(1, theta, r2);
    rot_axis_matrix(2, -z, r3);
    mat3_mul(r2, r1, m);
    mat3_mul(r3, m, m);
}

/* FK4 precession between Besselian equinoxes (Newcomb, as astropy's FK4NoETerms) */
static void fk4_prec(double b0, double b1, double m[3][3]) {
    double t1 = (b0 - 1850.0) / 1000.0, dt = (b1 - 1850.0) / 1000.0 - t1, f = dt / 3600.0 * M_PI / 180.0;
    double z1 = (0.060 * t1 + 139.720) * t1 + 23035.545;
    double zeta = ((17.995 * dt + (-0.27 * t1 + 30.240)) * dt + z1) * f;
    double z = ((18.325 * dt + (109.480 + 0.39 * t1)) * dt + z1) * f;
    double theta = ((-41.8 * dt + (-0.37 * t1 - 42.65)) * dt + ((-0.37 * t1 - 85.29) * t1 + 20051.12)) * f;
    prec_matrix(zeta, theta, z, m);
}

/* FK4 (E-terms removed) at a Besselian equinox → ICRS, for sources observed at Julian epoch 'epoch':
 * Newcomb precession to B1950, Murray (1989) rotation with the term for the rotation of the FK4
 * system, ICRS frame bias. et: the E-terms vector of the equinox. */
void fk4_setup(double equinox, double epoch, double m[3][3], double et[3]) {
    static const double kCorr[3][3] = {{-0.0026455262e-6, -1.1539918689e-6, +2.1111346190e-6},
                                       {+1.1540628161e-6, -0.0129042997e-6, +0.0236021478e-6},
                                       {-2.1112979048e-6, -0.0056024448e-6, +0.0102587734e-6}};
    double p[3][3], b[3][3], rb[3][3], rbt[3][3], T = (epoch - 1950.0) / 100.0;
    fk4_prec(equinox, 1950.0, p);
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) b[i][j] = kB1950ToJ2000[i][j] + kCorr[i][j] * T;
    frame_bias_matrix(rb);
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) rbt[i][j] = rb[j][i];
    mat3_mul(b, p, m);
    mat3_mul(rbt, m, m);
    fk4_eterms(equinox, et);
}

/* FK4 → ICRS with the matrix and E-terms of fk4_setup (eterms false: FK4-NO-E positions) */
void fk4_apply(const double m[3][3], const double et[3], bool eterms, double a, double b, double *ra, double *dec) {
    double v[3], r[3], w[3];
    sph2vec(a, b, v);
    if (eterms) {
        double dot = et[0] * v[0] + et[1] * v[1] + et[2] * v[2];
        for (int i = 0; i < 3; i++) r[i] = v[i] - et[i] + dot * v[i];
    } else {
        memcpy(r, v, sizeof(r));
    }
    mat_vec(m, r, w, false);
    vec2sph(w, ra, dec);
}

void fk4_unapply(const double m[3][3], const double et[3], bool eterms, double ra, double dec, double *a, double *b) {
    double v[3], r[3];
    sph2vec(ra, dec, v);
    mat_vec(m, v, r, true);
    if (!eterms) { vec2sph(r, a, b); return; }
    /* add the E-terms (iterated as astropy does) */
    double rr[3] = {r[0], r[1], r[2]};
    for (int it = 0; it < 10; it++) {
        double dot = et[0] * rr[0] + et[1] * rr[1] + et[2] * rr[2];
        double n[3];
        for (int i = 0; i < 3; i++) n[i] = (r[i] + et[i]) / (1.0 + dot);
        double nn = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int i = 0; i < 3; i++) rr[i] = n[i] / nn;
    }
    vec2sph(rr, a, b);
}

/* FK4 B1950 at epoch B1950 */
static double gB1950[3][3], gEt1950[3];
static void fk4_b1950(void) {
    static gsize once = 0;
    if (g_once_init_enter(&once)) {
        fk4_setup(1950.0, bepoch_to_jyear(1950.0), gB1950, gEt1950);
        g_once_init_leave(&once, 1);
    }
}

/* ICRS → FK4 B1950 (eterms: with the E-terms of aberration, as catalogues give FK4 positions;
 * without them for FK4-NO-E) */
void icrs_to_fk4(double ra, double dec, bool eterms, double *a, double *b) {
    fk4_b1950();
    fk4_unapply(gB1950, gEt1950, eterms, ra, dec, a, b);
}

/* FK4 B1950 → ICRS (eterms: the position includes the E-terms of aberration) */
void fk4_to_icrs(double a, double b, bool eterms, double *ra, double *dec) {
    fk4_b1950();
    fk4_apply(gB1950, gEt1950, eterms, a, b, ra, dec);
}

/* ICRS → FK5 J2000 rotation (frame bias) */
void icrs_bias_matrix(double rb[3][3]) { frame_bias_matrix(rb); }

void icrs_to_sys(int cs, double ra, double dec, double *a, double *b) {
    if (cs == CS_GAL) { sph_rotate(ra, dec, true, a, b); return; }
    if (cs == CS_ICRS || cs == CS_IMAGE) { *a = ra; *b = dec; return; }
    if (cs == CS_FK4) { icrs_to_fk4(ra, dec, true, a, b); return; }
    double v[3], f5[3], rb[3][3];
    sph2vec(ra, dec, v);
    frame_bias_matrix(rb);
    mat_vec(rb, v, f5, false);
    vec2sph(f5, a, b);
}

void sys_to_icrs(int cs, double a, double b, double *ra, double *dec) {
    if (cs == CS_GAL) { sph_rotate(a, b, false, ra, dec); return; }
    if (cs == CS_ICRS || cs == CS_IMAGE) { *ra = a; *dec = b; return; }
    if (cs == CS_FK4) { fk4_to_icrs(a, b, true, ra, dec); return; }
    double v[3], f5[3], rb[3][3];
    sph2vec(a, b, v);
    memcpy(f5, v, sizeof(f5));
    frame_bias_matrix(rb);
    double w[3];
    mat_vec(rb, f5, w, true);
    vec2sph(w, ra, dec);
}

