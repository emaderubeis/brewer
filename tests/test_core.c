/* test_core.c — checks of the numerical core against reference values (astropy) and of file compatibility.
 * Built by "make test"; includes the whole program (src/unity.c) so internal functions can be called. */
#define main brewer_main
#include "../src/unity.c"
#undef main
#include "reference.h"
#include "reference_wcs.h"
#include "reference_pa.h"

static int n_fail = 0, n_ok = 0;
#define CHECK(cond, ...) do { if (cond) n_ok++; else { n_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* angular separation in milliarcseconds */
static double sep_mas(double a1, double d1, double a2, double d2) {
    double r = M_PI / 180.0;
    double sd = sin((d1 - d2) * r / 2), sa = sin((a1 - a2) * r / 2);       /* haversine: exact for tiny angles */
    double h = sd * sd + cos(d1 * r) * cos(d2 * r) * sa * sa;
    return 2.0 * asin(sqrt(fmin(1.0, h))) / r * 3600e3;
}

static void test_coords(void) {
    for (size_t i = 0; i < G_N_ELEMENTS(kRefCoords); i++) {
        const double *p = kRefCoords[i];
        double a, b, ra, dec;
        icrs_to_sys(CS_FK5, p[0], p[1], &a, &b);
        CHECK(sep_mas(a, b, p[2], p[3]) < 0.01, "FK5 point %zu: %.3f mas", i, sep_mas(a, b, p[2], p[3]));
        icrs_to_sys(CS_FK4, p[0], p[1], &a, &b);
        CHECK(sep_mas(a, b, p[4], p[5]) < 1.0, "FK4 point %zu: %.3f mas", i, sep_mas(a, b, p[4], p[5]));
        icrs_to_sys(CS_GAL, p[0], p[1], &a, &b);       /* ICRS-based Galactic: differs from astropy by ~25 mas */
        CHECK(sep_mas(a, b, p[6], p[7]) < 50.0, "Galactic point %zu: %.3f mas", i, sep_mas(a, b, p[6], p[7]));
        for (int cs = CS_ICRS; cs <= CS_GAL; cs++) {   /* round trip */
            icrs_to_sys(cs, p[0], p[1], &a, &b);
            sys_to_icrs(cs, a, b, &ra, &dec);
            CHECK(sep_mas(ra, dec, p[0], p[1]) < 0.01, "round trip system %d point %zu", cs, i);
        }
    }
}

static void write_image(const char *path, const char *proj, bool rgb_new, bool rgb_old) {
    int st = 0;
    fitsfile *fp;
    long nax[3] = {100, 80, 3};
    remove(path);
    fits_create_file(&fp, path, &st);
    fits_create_img(fp, FLOAT_IMG, (rgb_new || rgb_old) ? 3 : 2, nax, &st);
    char c1[16], c2[16];
    snprintf(c1, sizeof c1, "RA---%s", proj);
    snprintf(c2, sizeof c2, "DEC--%s", proj);
    double v, a = 25.0 * M_PI / 180.0, s = 1.0 / 3600.0;
    fits_update_key(fp, TSTRING, "CTYPE1", c1, NULL, &st);
    fits_update_key(fp, TSTRING, "CTYPE2", c2, NULL, &st);
    v = 150.0; fits_update_key(fp, TDOUBLE, "CRVAL1", &v, NULL, &st);
    v = 2.0;   fits_update_key(fp, TDOUBLE, "CRVAL2", &v, NULL, &st);
    v = 51.0;  fits_update_key(fp, TDOUBLE, "CRPIX1", &v, NULL, &st);
    v = 41.0;  fits_update_key(fp, TDOUBLE, "CRPIX2", &v, NULL, &st);
    v = -s * cos(a); fits_update_key(fp, TDOUBLE, "CD1_1", &v, NULL, &st);
    v = s * sin(a);  fits_update_key(fp, TDOUBLE, "CD1_2", &v, NULL, &st);
    v = s * sin(a);  fits_update_key(fp, TDOUBLE, "CD2_1", &v, NULL, &st);
    v = s * cos(a);  fits_update_key(fp, TDOUBLE, "CD2_2", &v, NULL, &st);
    if (rgb_new) {
        const char *names[3] = {"X-ray", "optical", "radio"}, *units[3] = {"cts", "", "Jy/beam"};
        double bmaj[3] = {0, 0, 10}, bmin[3] = {0, 0, 5}, bpa[3] = {0, 0, 30};
        fits_write_rgb_keys(fp, names, units, bmaj, bmin, bpa, &st);
    }
    if (rgb_old) {                       /* keywords written by EMAviewer */
        int t = 1;
        fits_update_key(fp, TLOGICAL, "EMARGB", &t, NULL, &st);
        fits_update_key_longstr(fp, "EMANAME1", "old red", NULL, &st);
        fits_update_key(fp, TSTRING, "EMAUNIT3", "Jy/beam", NULL, &st);
        v = 10.0 / 3600; fits_update_key(fp, TDOUBLE, "EMABMAJ3", &v, NULL, &st);
    }
    float *zero = calloc(100 * 80 * 3, sizeof(float));
    fits_write_img(fp, TFLOAT, 1, 100 * 80 * ((rgb_new || rgb_old) ? 3 : 1), zero, &st);
    free(zero);
    fits_close_file(fp, &st);
    CHECK(st == 0, "writing %s: cfitsio status %d", path, st);
}

static void test_wcs(const char *dir) {
    const char *projs[2] = {"TAN", "SIN"};
    const double (*refs[2])[4] = {kRefWcsTAN, kRefWcsSIN};
    for (int k = 0; k < 2; k++) {
        char *path = g_build_filename(dir, k ? "sin.fits" : "tan.fits", NULL), err[256];
        write_image(path, projs[k], false, false);
        FITSImage im;
        memset(&im, 0, sizeof im);
        CHECK(read_fits_header(path, &im, err, sizeof err), "read %s: %s", path, err);
        for (int i = 0; i < 5; i++) {
            const double *r = refs[k][i];
            double ra = 0, dec = 0, x = 0, y = 0;
            CHECK(pix_to_world(&im, r[0], r[1], &ra, &dec) && sep_mas(ra, dec, r[2], r[3]) < 0.01,
                  "%s pixel → sky, point %d: %.4f mas", projs[k], i, sep_mas(ra, dec, r[2], r[3]));
            CHECK(world_to_pix(&im, r[2], r[3], &x, &y) && hypot(x - r[0], y - r[1]) < 1e-6,
                  "%s sky → pixel, point %d", projs[k], i);
        }
        free(im.header_text);
        g_free(path);
    }
}

/* Projections (WCSLIB), distortions and sky frames against astropy; derived grids (HiPS cutouts,
 * RGB composites) written and read back */
static void test_wcs_frames(const char *dir) {
    for (size_t k = 0; k < G_N_ELEMENTS(kRefWcsFrames); k++) {
        const RefWcs *r = &kRefWcsFrames[k];
        FITSImage im;
        memset(&im, 0, sizeof im);
        im.width = r->naxes[0];
        im.height = r->naxes[1];
        wcs_from_header(&im, r->cards, (int)(strlen(r->cards) / 80), r->naxes, r->naxis);
        CHECK(im.has_wcs, "%s: no WCS (%s)", r->name, im.wcs_note);
        if (!im.has_wcs) continue;
        /* Galactic is ICRS-based (Hipparcos matrix): ~25 mas from astropy's FK4-based definition */
        double tol = im.sky_frame == SKY_GAL ? 50.0 : 0.1, ptol = tol / 3.6e6 / pixel_scale_arcsec(&im) * 3600 + 1e-6;
        for (int i = 0; i < 4; i++) {
            const double *p = r->pts[i];
            double ra = 0, dec = 0, x = 0, y = 0;
            CHECK(pix_to_icrs(&im, p[0], p[1], &ra, &dec) && sep_mas(ra, dec, p[2], p[3]) < tol,
                  "%s pixel → sky, point %d: %.4f mas", r->name, i, sep_mas(ra, dec, p[2], p[3]));
            CHECK(icrs_to_pix(&im, p[2], p[3], &x, &y) && hypot(x - p[0], y - p[1]) < ptol,
                  "%s sky → pixel, point %d: %g px", r->name, i, hypot(x - p[0], y - p[1]));
        }
        /* a 3× binned cutout from (37, 21): written, read back, same sky positions */
        FITSImage o;
        memset(&o, 0, sizeof o);
        wcs_derive(&im, &o, 37, 21, 3);
        o.width = 40;
        o.height = 30;
        char *path = g_build_filename(dir, "derived.fits", NULL), *bang = g_strconcat("!", path, NULL), err[256];
        fitsfile *fp;
        int st = 0;
        long ax[2] = {40, 30};
        fits_create_file(&fp, bang, &st);
        fits_create_img(fp, FLOAT_IMG, 2, ax, &st);
        wcs_write_keys(fp, &o, &st);
        fits_close_file(fp, &st);
        FITSImage rd;
        memset(&rd, 0, sizeof rd);
        CHECK(st == 0 && read_fits_header(path, &rd, err, sizeof err), "%s: cutout not written", r->name);
        double worst = 0;
        for (double P = 0; P < 40; P += 9.7)
            for (double Q = 0; Q < 30; Q += 7.1) {
                double a1, b1, a2, b2, a3, b3;
                if (!pix_to_icrs(&im, 37 + 3 * P + 1, 21 + 3 * Q + 1, &a1, &b1) || !pix_to_icrs(&o, P, Q, &a2, &b2) ||
                    !pix_to_icrs(&rd, P, Q, &a3, &b3)) { worst = INFINITY; continue; }
                worst = fmax(worst, fmax(sep_mas(a1, b1, a2, b2), sep_mas(a1, b1, a3, b3)));
            }
        CHECK(worst < 0.01, "%s: cutout grid off by %.3g mas", r->name, worst);
        free(rd.header_text);
        wcs_unref(&rd);
        wcs_unref(&o);
        wcs_unref(&im);
        g_free(bang);
        g_free(path);
    }
    /* unsupported or broken: no WCS, with a reason */
    FITSImage im;
    memset(&im, 0, sizeof im);
    static const char bad[] = "CTYPE1  = 'RA---XYZ'                                                            "
                              "CTYPE2  = 'DEC--XYZ'                                                            ";
    long nax[2] = {10, 10};
    wcs_from_header(&im, bad, 2, nax, 2);
    CHECK(!im.has_wcs && im.wcs_note[0], "unknown projection accepted");
    wcs_unref(&im);
}

/* BUNIT parsing, flux scaling, CASA per-channel beams */
static void test_units_beams(const char *dir) {
    static const struct { const char *u; bool jy; double f; int per; const char *suffix; } U[] = {
        {"Jy/beam", true, 1e3, PER_BEAM, ""},       {"JY/BEAM", true, 1e3, PER_BEAM, ""},
        {"mJy/beam", true, 1, PER_BEAM, ""},        {"uJy/beam", true, 1e-3, PER_BEAM, ""},
        {"\xc2\xb5Jy/beam", true, 1e-3, PER_BEAM, ""}, {"Jy beam-1", true, 1e3, PER_BEAM, ""},
        {"Jy/beam.km/s", true, 1e3, PER_BEAM, " km/s"}, {"Jy/beam/RMSF", true, 1e3, PER_BEAM, "/RMSF"},
        {"Jy/pixel", true, 1e3, PER_PIXEL, ""},     {"MJy/sr", true, 1e9, PER_SR, ""},
        {"Jy/arcsec2", true, 1e3, PER_ARCSEC2, ""}, {"Jy", true, 1e3, PER_NONE, ""},
        {"K", false, 1, PER_NONE, ""},              {"", false, 1, PER_NONE, ""},
        {"ADU", false, 1, PER_NONE, ""}};
    for (size_t i = 0; i < G_N_ELEMENTS(U); i++) {
        double f;
        int per;
        char sfx[48];
        bool jy = unit_parse(U[i].u, &f, &per, sfx, sizeof sfx);
        CHECK(jy == U[i].jy && (!jy || (f == U[i].f && per == U[i].per && !strcmp(sfx, U[i].suffix))),
              "unit '%s': jy %d f %g per %d suffix '%s'", U[i].u, jy, f, per, sfx);
    }
    /* flux scaling: 2″ pixels, 10″ × 6″ beam */
    static Frame fr;
    memset(&fr, 0, sizeof fr);
    FITSImage *im = &fr.img;
    im->has_wcs = true;
    im->cd11 = -2.0 / 3600; im->cd22 = 2.0 / 3600;
    FluxUnits fu;
    snprintf(im->bunit, sizeof im->bunit, "Jy/beam");
    flux_units(&fr, &fu);
    CHECK(!fu.ok && strstr(fu.why, "no beam"), "Jy/beam without a beam gives no flux");
    im->bmaj_arcsec = 10; im->bmin_arcsec = 6;
    flux_units(&fr, &fu);
    double npb = M_PI * 10 * 6 / (4 * M_LN2) / 4;
    CHECK(fu.ok && fabs(fu.ppb - npb) < 1e-9 && fu.to_mjy == 1e3, "Jy/beam: ppb %g (want %g)", fu.ppb, npb);
    snprintf(im->bunit, sizeof im->bunit, "MJy/sr");
    flux_units(&fr, &fu);
    double sr = 4.0 * pow(M_PI / 648000.0, 2);
    CHECK(fu.ok && fabs(fu.ppb * sr - 1) < 1e-12 && fu.to_mjy == 1e9, "MJy/sr: ppb %g", fu.ppb);
    snprintf(im->bunit, sizeof im->bunit, "Jy/pixel");
    im->bmaj_arcsec = 0;
    flux_units(&fr, &fu);
    CHECK(fu.ok && fu.ppb == 1 && isnan(fu.npb), "Jy/pixel without a beam");
    im->bunit[0] = 0;
    flux_units(&fr, &fu);
    CHECK(!fu.ok && strstr(fu.why, "BUNIT"), "no BUNIT gives no flux");
    /* the beam set by hand wins */
    fr.man_bmaj = 8; fr.man_bmin = 4; fr.man_bpa = 30;
    double a, b, p;
    int src;
    CHECK(beam_of_plane(&fr, 0, &a, &b, &p, &src) && a == 8 && b == 4 && p == 30 && src == BEAM_MANUAL, "manual beam");

    /* CASA cube: 4 channels × 2 polarizations, BEAMS table in arcsec / deg, no BMAJ in the header */
    char *path = g_build_filename(dir, "beams.fits", NULL), *bang = g_strconcat("!", path, NULL), err[256];
    fitsfile *fp;
    int st = 0;
    long ax[4] = {16, 16, 4, 2};
    fits_create_file(&fp, bang, &st);
    fits_create_img(fp, FLOAT_IMG, 4, ax, &st);
    fits_update_key(fp, TSTRING, "CTYPE1", "RA---SIN", NULL, &st);
    fits_update_key(fp, TSTRING, "CTYPE2", "DEC--SIN", NULL, &st);
    fits_update_key(fp, TSTRING, "CTYPE3", "FREQ", NULL, &st);
    fits_update_key(fp, TSTRING, "CTYPE4", "STOKES", NULL, &st);
    double cd = 1.0 / 3600, one = 1;
    fits_update_key(fp, TDOUBLE, "CDELT1", &cd, NULL, &st);
    fits_update_key(fp, TDOUBLE, "CDELT2", &cd, NULL, &st);
    fits_update_key(fp, TDOUBLE, "CDELT4", &one, NULL, &st);
    fits_update_key(fp, TSTRING, "BUNIT", "Jy/beam", NULL, &st);
    float zero[16 * 16 * 4 * 2] = {0};
    fits_write_img(fp, TFLOAT, 1, 16 * 16 * 8, zero, &st);
    char *tt[] = {"BMAJ", "BMIN", "BPA", "CHAN", "POL"}, *tf[] = {"1E", "1E", "1E", "1J", "1J"},
         *tu[] = {"arcsec", "arcsec", "deg", "", ""};
    fits_create_tbl(fp, BINARY_TBL, 8, 5, tt, tf, tu, "BEAMS", &st);
    for (int r = 0; r < 8; r++) {
        float maj = 5.0f + r, mn = 3.0f + 0.5f * r, pa = 10.0f * r;
        int ch = r / 2, pol = r % 2;
        fits_write_col(fp, TFLOAT, 1, r + 1, 1, 1, &maj, &st);
        fits_write_col(fp, TFLOAT, 2, r + 1, 1, 1, &mn, &st);
        fits_write_col(fp, TFLOAT, 3, r + 1, 1, 1, &pa, &st);
        fits_write_col(fp, TINT, 4, r + 1, 1, 1, &ch, &st);
        fits_write_col(fp, TINT, 5, r + 1, 1, 1, &pol, &st);
    }
    fits_close_file(fp, &st);
    memset(&fr, 0, sizeof fr);
    CHECK(st == 0 && read_fits_header(path, &fr.img, err, sizeof err), "CASA beams cube: %s", err);
    CHECK(fr.img.beam_nchan == 4 && fr.img.beam_npol == 2, "BEAMS table %ld × %d", fr.img.beam_nchan, fr.img.beam_npol);
    CHECK(fr.img.cube_axis == 2 && fr.img.nslices == 4 && fr.img.stokes_axis == 3 && fr.img.nstokes == 2 &&
          fr.img.stokes_code[0] == 1 && fr.img.stokes_code[1] == 2, "FREQ × STOKES axes: cube %d stokes %d",
          fr.img.cube_axis, fr.img.stokes_axis);
    fr.stokes = 1;
    CHECK(beam_of_plane(&fr, 2, &a, &b, &p, &src) && a == 10 && b == 5.5 && p == 50 && src == BEAM_TABLE,
          "channel 3, pol 2 beam %g %g %g", a, b, p);
    image_free(&fr.img);
    g_free(bang);
    g_free(path);
}

/* Vector directions: position angles against astropy; an angle map on another grid */
static void test_vectors(void) {
    for (size_t k = 0; k < G_N_ELEMENTS(kRefPa); k++) {
        const RefPa *r = &kRefPa[k];
        FITSImage im;
        memset(&im, 0, sizeof im);
        long nax[2] = {200, 200};
        im.width = im.height = 200;
        wcs_from_header(&im, r->cards, (int)(strlen(r->cards) / 80), nax, 2);
        double worst = 0;
        for (int i = 0; i < 6; i++) {
            const double *p = r->pts[i];
            double dx = 0, dy = 0;
            bool ok = wcs_pa_direction(&im, p[0], p[1], p[2], &dx, &dy);
            double e = ok ? fabs(atan2(dx * p[4] - dy * p[3], dx * p[3] + dy * p[4])) * 180 / M_PI : 999;
            worst = fmax(worst, e);
        }
        CHECK(worst < 1e-4, "%s: PA direction off by %.2g°", r->name, worst);
        wcs_unref(&im);
    }
    /* the angle map on a grid rotated by 30°, shown on a north-up image: PA 0 is vertical,
     * PA 45 with +90° points to the north-west (up-right on screen, east to the left) */
    FITSImage a, d;
    memset(&a, 0, sizeof a);
    memset(&d, 0, sizeof d);
    a.width = a.height = d.width = d.height = 64;
    a.has_wcs = d.has_wcs = true;
    a.crval1 = d.crval1 = 150; a.crval2 = d.crval2 = 20;
    a.crpix1 = a.crpix2 = d.crpix1 = d.crpix2 = 32.5;
    double s = 1.0 / 3600, c30 = cos(M_PI / 6), s30 = sin(M_PI / 6);
    a.cd11 = -s * c30; a.cd12 = -s * s30; a.cd21 = -s * s30; a.cd22 = s * c30;   /* rotation by 30° */
    d.cd11 = -s; d.cd22 = s;
    snprintf(a.proj, sizeof a.proj, "TAN");
    snprintf(d.proj, sizeof d.proj, "TAN");
    float ang[64 * 64];
    VecParams p = {.unit = VU_DEG, .step = 8, .length = 6, .len_min = NAN};
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < 64 * 64; i++) ang[i] = pass ? 45.0f : 0.0f;
        p.rot = pass ? 90 : 0;
        float *seg = NULL;
        char err[200];
        long n = vectors_geometry(&a, ang, NULL, &d, NULL, 0, &p, &seg, err, sizeof err);
        double worst = 0, want = pass ? 135.0 : 0.0;    /* PA of the drawn vector */
        for (long i = 0; i < n; i++) {
            const float *q = seg + 4 * i;
            double pa = atan2(-(q[2] - q[0]), q[3] - q[1]) * 180 / M_PI;    /* east = −x */
            double e = fabs(remainder(pa - want, 180.0));
            double len = hypot(q[2] - q[0], q[3] - q[1]);
            worst = fmax(worst, fmax(e, fabs(len - 6) * 10));
        }
        CHECK(n == 64 && worst < 0.01, "vectors across grids (pass %d): %ld vectors, off by %.3g", pass, n, worst);
        free(seg);
    }
    CHECK(fabs(nice_round(0.0437) - 0.05) < 1e-12 && fabs(nice_round(23) - 25) < 1e-9 && nice_round(180) == 200,
          "nice_round");
}

/* Gaussian fitting: exact recovery without noise, errors with noise, two components, sky sizes,
 * position angles and deconvolution */
static double gauss_rand(guint32 *s) {
    double u1 = 0, u2;
    while (u1 <= 1e-12) { *s = *s * 1664525u + 1013904223u; u1 = *s / 4294967296.0; }
    *s = *s * 1664525u + 1013904223u; u2 = *s / 4294967296.0;
    return sqrt(-2 * log(u1)) * cos(2 * M_PI * u2);
}

static long gauss_image(double *x, double *y, double *v, int N, const GFitResult *truth, double noise, guint32 seed) {
    long n = 0;
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++) {
            x[n] = i; y[n] = j;
            v[n] = gfit_model(truth, i, j) + (noise > 0 ? noise * gauss_rand(&seed) : 0);
            n++;
        }
    return n;
}

static void test_gfit(void) {
    enum { N = 48 };
    static double x[N * N], y[N * N], v[N * N];
    GFitResult t = {.ncomp = 1, .bg = 0.2}, r;
    t.c[0] = (GComp){5.0, 23.3, 21.7, 4.0, 2.5, 0.6};
    long n = gauss_image(x, y, v, N, &t, 0, 1);
    bool ok = gfit_fit(x, y, v, n, 1, true, 0, &r);
    const GComp *c = &r.c[0];
    CHECK(ok && fabs(c->amp - 5) < 1e-6 && fabs(c->x0 - 23.3) < 1e-6 && fabs(c->y0 - 21.7) < 1e-6 &&
          fabs(c->sx - 4) < 1e-6 && fabs(c->sy - 2.5) < 1e-6 && fabs(c->theta - 0.6) < 1e-6 && fabs(r.bg - 0.2) < 1e-6,
          "Gaussian fit without noise: amp %g x %g y %g sx %g sy %g th %g bg %g (%s)", c->amp, c->x0, c->y0, c->sx,
          c->sy, c->theta, r.bg, r.msg);

    /* with noise: within 4 formal σ */
    n = gauss_image(x, y, v, N, &t, 0.05, 7);
    ok = gfit_fit(x, y, v, n, 1, true, 0, &r);
    double w = 0;
    w = fmax(w, fabs(r.c[0].amp - 5) / r.e[0].amp);
    w = fmax(w, fabs(r.c[0].x0 - 23.3) / r.e[0].x0);
    w = fmax(w, fabs(r.c[0].sx - 4) / r.e[0].sx);
    w = fmax(w, fabs(r.c[0].theta - 0.6) / r.e[0].theta);
    CHECK(ok && w < 4 && fabs(r.rms_resid - 0.05) < 0.005, "Gaussian fit with noise: worst %.2fσ, residual rms %g", w,
          r.rms_resid);

    /* two blended components */
    GFitResult t2 = {.ncomp = 2};
    t2.c[0] = (GComp){4.0, 18, 24, 3, 3, 0};
    t2.c[1] = (GComp){2.0, 29, 22, 3.5, 2, 1.0};
    n = gauss_image(x, y, v, N, &t2, 0.01, 3);
    ok = gfit_fit(x, y, v, n, 2, false, 0, &r);
    int a = r.c[0].amp > r.c[1].amp ? 0 : 1, b = 1 - a;
    CHECK(ok && fabs(r.c[a].x0 - 18) < 0.05 && fabs(r.c[b].x0 - 29) < 0.05 && fabs(r.c[a].amp - 4) < 0.05 &&
          fabs(r.c[b].amp - 2) < 0.05 && fabs(r.c[b].sy - 2) < 0.05, "two components: x %g %g amp %g %g",
          r.c[a].x0, r.c[b].x0, r.c[a].amp, r.c[b].amp);

    /* sky: 2″ pixels, north up; a source of 12″ × 6″ FWHM at PA 30°, convolved with a 10″ × 8″
     * beam at PA 100°: the fit must give the convolved size, deconvolution the source */
    FITSImage im;
    memset(&im, 0, sizeof im);
    im.width = im.height = N;
    im.has_wcs = true;
    im.crval1 = 150; im.crval2 = 20; im.crpix1 = im.crpix2 = 24.5;
    im.cd11 = -2.0 / 3600; im.cd22 = 2.0 / 3600;
    snprintf(im.proj, sizeof im.proj, "TAN");
    const double F = 2.3548200450309493;
    double se1 = pow(12 / F, 2), se2 = pow(6 / F, 2), sp = 30 * M_PI / 180;      /* source covariance (e, n) */
    double sb1 = pow(10 / F, 2), sb2 = pow(8 / F, 2), bp = 100 * M_PI / 180;
    double E = se1 * sin(sp) * sin(sp) + se2 * cos(sp) * cos(sp) + sb1 * sin(bp) * sin(bp) + sb2 * cos(bp) * cos(bp);
    double Nn = se1 * cos(sp) * cos(sp) + se2 * sin(sp) * sin(sp) + sb1 * cos(bp) * cos(bp) + sb2 * sin(bp) * sin(bp);
    double EN = (se1 - se2) * sin(sp) * cos(sp) + (sb1 - sb2) * sin(bp) * cos(bp);
    /* to pixel covariance (east = −x, 2″ px): Pxx = E/4, Pyy = N/4, Pxy = −EN/4 */
    double Pxx = E / 4, Pyy = Nn / 4, Pxy = -EN / 4, tr = Pxx + Pyy, di = sqrt((Pxx - Pyy) * (Pxx - Pyy) / 4 + Pxy * Pxy);
    GFitResult s1 = {.ncomp = 1};
    s1.c[0] = (GComp){1.0, 23.5, 23.5, sqrt(tr / 2 + di), sqrt(tr / 2 - di), 0.5 * atan2(2 * Pxy, Pxx - Pyy)};
    n = gauss_image(x, y, v, N, &s1, 0, 1);
    ok = gfit_fit(x, y, v, n, 1, false, 0, &r);
    GSky g;
    gfit_sky(&r, 0, &im, 0.01, 10, 8, 100, 1.0, 1.0, &g);
    CHECK(ok && g.sky && g.deconv_ok && fabs(g.d_maj - 12) < 0.01 && fabs(g.d_min - 6) < 0.01 && fabs(g.d_pa - 30) < 0.05,
          "deconvolved %.3f × %.3f PA %.2f (want 12 × 6, 30°)", g.d_maj, g.d_min, g.d_pa);
    double conv_maj = F * sqrt((E + Nn) / 2 + sqrt((E - Nn) * (E - Nn) / 4 + EN * EN));
    CHECK(fabs(g.fwhm_maj - conv_maj) < 0.01, "fitted FWHM %.3f (want %.3f)", g.fwhm_maj, conv_maj);
    /* a point source: the fit equals the beam */
    double bx = sb1 * sin(bp) * sin(bp) + sb2 * cos(bp) * cos(bp), by = sb1 * cos(bp) * cos(bp) + sb2 * sin(bp) * sin(bp);
    double bxy = -(sb1 - sb2) * sin(bp) * cos(bp) / 4;
    tr = (bx + by) / 4; di = sqrt((bx / 4 - by / 4) * (bx / 4 - by / 4) / 4 + bxy * bxy);
    s1.c[0] = (GComp){1.0, 23.5, 23.5, sqrt(tr / 2 + di), sqrt(tr / 2 - di), 0.5 * atan2(2 * bxy, bx / 4 - by / 4)};
    n = gauss_image(x, y, v, N, &s1, 0, 1);
    gfit_fit(x, y, v, n, 1, false, 0, &r);
    gfit_sky(&r, 0, &im, 0.01, 10, 8, 100, 1.0, 1.0, &g);
    CHECK(fabs(g.fwhm_maj - 10) < 0.01 && fabs(g.fwhm_min - 8) < 0.01 && fabs(g.pa - 100) < 0.05 && g.d_maj < 0.05,
          "beam-sized source: %.3f × %.3f PA %.2f, deconvolved %.3f", g.fwhm_maj, g.fwhm_min, g.pa, g.d_maj);
    /* integrated flux of a Jy/beam image: peak × (θM θm)/(bmaj bmin) */
    double ppb = M_PI * 10 * 8 / (4 * M_LN2) / 4;
    gfit_sky(&r, 0, &im, 0.01, 10, 8, 100, ppb, 1000, &g);
    CHECK(fabs(g.flux - 1000) < 0.5, "point-source flux %.3f mJy (want 1000)", g.flux);
    /* an image built from sky geometry alone (not from the fitter's model): 14″ × 9″ at PA 40° */
    for (int j = 0, k = 0; j < N; j++)
        for (int i = 0; i < N; i++, k++) {
            double e = -(i - 23.0) * 2, nn = (j - 24.0) * 2, pa = 40 * M_PI / 180;
            double u = e * sin(pa) + nn * cos(pa), q = e * cos(pa) - nn * sin(pa);
            x[k] = i; y[k] = j;
            v[k] = exp(-0.5 * (pow(u / (14 / F), 2) + pow(q / (9 / F), 2)));
        }
    gfit_fit(x, y, v, (long)N * N, 1, false, 0, &r);
    gfit_sky(&r, 0, &im, 0.01, 0, 0, 0, 1, 1, &g);
    CHECK(fabs(g.pa - 40) < 0.01 && fabs(g.fwhm_maj - 14) < 0.01 && fabs(g.fwhm_min - 9) < 0.01,
          "sky geometry: %.3f × %.3f PA %.3f (want 14 × 9, 40°)", g.fwhm_maj, g.fwhm_min, g.pa);
}

static void test_rgb_keywords(const char *dir) {
    char *p1 = g_build_filename(dir, "rgb_new.fits", NULL), *p2 = g_build_filename(dir, "rgb_old.fits", NULL), err[256];
    write_image(p1, "TAN", true, false);
    write_image(p2, "TAN", false, true);
    FITSImage a, b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    CHECK(read_fits_header(p1, &a, err, sizeof err), "%s", err);
    CHECK(read_fits_header(p2, &b, err, sizeof err), "%s", err);
    CHECK(a.is_rgb && !strcmp(a.rgb_name[0], "X-ray") && !strcmp(a.rgb_unit[2], "Jy/beam") && fabs(a.rgb_bmaj[2] - 10) < 1e-9,
          "RGB keywords (BRW…) not read back");
    CHECK(b.is_rgb && !strcmp(b.rgb_name[0], "old red") && fabs(b.rgb_bmaj[2] - 10) < 1e-9,
          "old RGB keywords (EMA…) not read");
    free(a.header_text); free(b.header_text);
    g_free(p1); g_free(p2);
}

static void test_healpix(void) {
    for (size_t i = 0; i < G_N_ELEMENTS(kRefHealpix); i++) {
        const double *r = kRefHealpix[i];
        int64_t n = hp_ang2nest((int)r[0], r[1], r[2]);
        CHECK(n == (int64_t)r[3], "HEALPix order %d (%g, %g): %lld, expected %lld", (int)r[0], r[1], r[2],
              (long long)n, (long long)r[3]);
    }
}

static void test_stats(void) {
    float v[G_N_ELEMENTS(kRefStatsIn)];
    memcpy(v, kRefStatsIn, sizeof v);
    PixStats ps;
    pix_stats(v, G_N_ELEMENTS(v), &ps);
    const double *e = kRefStatsOut;
    CHECK(ps.n == (long)G_N_ELEMENTS(v), "pix_stats n");
    CHECK(fabs(ps.mean - e[0]) < 1e-9 * fabs(e[0]) && fabs(ps.std - e[1]) < 1e-9 * e[1] && ps.median == e[2] &&
          ps.min == e[3] && ps.max == e[4], "pix_stats: mean %g std %g median %g", ps.mean, ps.std, ps.median);
}

static void test_line_sample(void) {
    /* 4 × 3 image, value = 10 x + y, with one NaN at (2, 1) */
    float data[12];
    for (int y = 0; y < 3; y++) for (int x = 0; x < 4; x++) data[y * 4 + x] = 10.0f * x + y;
    data[1 * 4 + 2] = NAN;
    Frame f;
    memset(&f, 0, sizeof f);
    f.img.width = 4; f.img.height = 3; f.data = data;
    CHECK(fabs(line_sample(&f, 0.5, 0.25, LI_BILINEAR) - 5.25) < 1e-12, "bilinear interior");
    CHECK(fabs(line_sample(&f, 0.4, 0.4, LI_NEAREST) - 0.0) < 1e-12, "nearest pixel");
    CHECK(isnan(line_sample(&f, 2.1, 0.9, LI_BILINEAR)), "NaN where the nearest pixel is NaN");
    /* next to the NaN: weights renormalised over the finite neighbours */
    double v = line_sample(&f, 1.6, 0.4, LI_BILINEAR);
    double w00 = 0.4 * 0.6, w10 = 0.6 * 0.6, w01 = 0.4 * 0.4;      /* (1,0) (2,0) (1,1); (2,1) is NaN */
    double expect = (w00 * 10 + w10 * 20 + w01 * 11) / (w00 + w10 + w01);
    CHECK(fabs(v - expect) < 1e-12, "bilinear next to NaN: %g vs %g", v, expect);
    CHECK(isnan(line_sample(&f, -0.6, 1.0, LI_BILINEAR)), "outside the image");
}

static void test_parsing(void) {
    double d;
    CHECK(parse_sky_value("10:00:28.6", true, &d) && fabs(d - 150.119166666667) < 1e-9, "h:m:s");
    CHECK(parse_sky_value("10h00m28.6s", true, &d) && fabs(d - 150.119166666667) < 1e-9, "hms letters");
    CHECK(parse_sky_value("-02 13 17", false, &d) && fabs(d + 2.221388888889) < 1e-9, "negative d m s");
    CHECK(parse_sky_value("150.1192", true, &d) && fabs(d - 150.1192) < 1e-12, "degrees");
    const char *p = ctr_tag("# Brewer sigma: 0.5 auto Jy/beam", "sigma:");
    CHECK(p && fabs(g_ascii_strtod(p, NULL) - 0.5) < 1e-12, "contour tag (Brewer)");
    p = ctr_tag("# EMAviewer neg_dash: 1", "neg_dash:");
    CHECK(p && atoi(p) == 1, "contour tag (EMAviewer files)");
    double r, g, b;
    CHECK(parse_ds9_color("#ff8000", &r, &g, &b) && r == 1.0 && fabs(g - 128 / 255.0) < 1e-12 && b == 0.0, "colour #rrggbb");
    CHECK(parse_ds9_color("cyan", &r, &g, &b) && r == 0.0 && g == 1.0 && b == 1.0, "colour name");
}

static void write_text(const char *path, const char *txt) { g_file_set_contents(path, txt, -1, NULL); }

static void test_catalogs(const char *dir) {
    char err[400];
    /* CSV with units in brackets, a quoted name with a comma, and sexagesimal positions */
    char *p = g_build_filename(dir, "c.csv", NULL);
    write_text(p, "Name,RA [h:m:s],Dec [d:m:s],S [mJy]\n\"A, north\",10:00:28.6,+02:13:17,5.5\nB,09 59 00.0,-01 30 00,1\n");
    Catalog *c = catalog_read(p, err, sizeof err);
    CHECK(c && c->nrow == 2 && c->ncol == 4, "CSV read: %s", c ? "" : err);
    if (c) {
        CHECK(fabs(c->ra[0] - 150.119166666667) < 1e-9 && fabs(c->dec[0] - 2.221388888889) < 1e-9, "CSV sexagesimal position");
        CHECK(fabs(c->ra[1] - 149.75) < 1e-9 && fabs(c->dec[1] + 1.5) < 1e-9, "CSV negative Dec");
        CHECK(!strcmp(catalog_cell(c, 0, 0), "A, north") && c->col_label == 0, "CSV quoted field and name column");
        CHECK(!strcmp(c->col_unit[3], "mJy"), "CSV unit in brackets");
        catalog_free(c);
    }
    g_free(p);
    /* VizieR-style VOTable: computed _RAJ2000/_DEJ2000 preferred over sexagesimal RAJ2000 */
    p = g_build_filename(dir, "v.xml", NULL);
    write_text(p, "<?xml version=\"1.0\"?>\n<VOTABLE version=\"1.4\"><RESOURCE><TABLE>"
                  "<FIELD name=\"_RAJ2000\" ucd=\"pos.eq.ra\" datatype=\"double\" unit=\"deg\"/>"
                  "<FIELD name=\"_DEJ2000\" ucd=\"pos.eq.dec\" datatype=\"double\" unit=\"deg\"/>"
                  "<FIELD name=\"NVSS\" ucd=\"meta.id;meta.main\" datatype=\"char\" arraysize=\"*\"/>"
                  "<FIELD name=\"RAJ2000\" ucd=\"pos.eq.ra;meta.main\" datatype=\"char\" arraysize=\"*\" unit=\"&quot;h:m:s&quot;\"/>"
                  "<DATA><TABLEDATA><TR><TD>150.0921250</TD><TD>+2.0055000</TD><TD>100022+020019</TD><TD>10 00 22.11</TD></TR>"
                  "</TABLEDATA></DATA></TABLE></RESOURCE></VOTABLE>\n");
    c = catalog_read(p, err, sizeof err);
    CHECK(c && c->nrow == 1 && !strcmp(c->col_name[c->col_ra], "_RAJ2000") && c->col_label == 2 &&
          fabs(c->ra[0] - 150.092125) < 1e-12 && fabs(c->dec[0] - 2.0055) < 1e-12, "VOTable read: %s", c ? "" : err);
    catalog_free(c);
    g_free(p);
    /* FITS binary table */
    p = g_build_filename(dir, "t.fits", NULL);
    remove(p);
    int st = 0;
    fitsfile *fp;
    char *ttype[] = {"ID", "RA", "DEC"}, *tform[] = {"8A", "1D", "1D"}, *tunit[] = {"", "deg", "deg"};
    fits_create_file(&fp, p, &st);
    fits_create_tbl(fp, BINARY_TBL, 2, 3, ttype, tform, tunit, "SRC", &st);
    char *ids[] = {"s1", "s2"};
    double ra[] = {10.123456789012, 359.5}, de[] = {-45.5, 89.9};
    fits_write_col(fp, TSTRING, 1, 1, 1, 2, ids, &st);
    fits_write_col(fp, TDOUBLE, 2, 1, 1, 2, ra, &st);
    fits_write_col(fp, TDOUBLE, 3, 1, 1, 2, de, &st);
    fits_close_file(fp, &st);
    c = catalog_read(p, err, sizeof err);
    CHECK(c && c->nrow == 2 && fabs(c->ra[0] - 10.123456789012) < 1e-12 && fabs(c->dec[1] - 89.9) < 1e-12 &&
          !strcmp(catalog_cell(c, 1, 0), "s2"), "FITS table read: %s", c ? "" : err);
    catalog_free(c);
    g_free(p);
    /* no position columns: a clear error */
    p = g_build_filename(dir, "n.csv", NULL);
    write_text(p, "a,b\nx,y\n");
    c = catalog_read(p, err, sizeof err);
    CHECK(!c && strstr(err, "position"), "table without positions rejected");
    g_free(p);
}

/* BINARY2 VOTable from astropy: variable-length unicodeChar, short with a null, float NaN */
static void test_votable_binary(const char *dir) {
    static const char vot[] = "<?xml version=\"1.0\" encoding=\"utf-8\"?><VOTABLE version=\"1.4\" xmlns=\"http://www.ivoa.net/xml/VOTable/v1.3\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" xsi:schemaLocation=\"http://www.ivoa.net/xml/VOTable/v1.3 http://www.ivoa.net/xml/VOTable/VOTable-1.4.xsd\"><RESOURCE type=\"results\"><TABLE><FIELD ID=\"Name\" arraysize=\"*\" datatype=\"unicodeChar\" name=\"Name\"/><FIELD ID=\"RAJ2000\" datatype=\"double\" name=\"RAJ2000\" unit=\"deg\"/><FIELD ID=\"DEJ2000\" datatype=\"double\" name=\"DEJ2000\" unit=\"deg\"/><FIELD ID=\"N\" datatype=\"short\" name=\"N\"><VALUES null=\"-32768\"/></FIELD><FIELD ID=\"S\" datatype=\"float\" name=\"S\"/><DATA><BINARY2><STREAM encoding=\"base64\">AAAAAAIAQQAxQGLEAAAAAABAAgAAAAAAAAAHP8AAAAAAAAAHAEIAZQBlACAAdAB3AG9AYtAAAAAAAL/4AAAAAAAA//1/wAAAEAAAAAEAQ0BiuAAAAAAAQAAAAAAAAAAAAEBQAAA=     </STREAM></BINARY2></DATA></TABLE></RESOURCE></VOTABLE>";
    char *path = g_build_filename(dir, "b2.xml", NULL), err[300];
    g_file_set_contents(path, vot, -1, NULL);
    Catalog *c = catalog_read(path, err, sizeof err);
    CHECK(c && c->nrow == 3 && c->ncol == 5, "BINARY2 VOTable: %s", c ? "wrong size" : err);
    if (c) {
        const char *n1 = catalog_cell(c, 1, 0), *k0 = catalog_cell(c, 0, 3), *k2 = catalog_cell(c, 2, 3);
        const char *s1 = catalog_cell(c, 1, 4), *s2 = catalog_cell(c, 2, 4);
        CHECK(n1 && !strcmp(n1, "Bee two"), "unicodeChar cell '%s'", n1 ? n1 : "");
        CHECK(fabs(c->ra[1] - 150.5) < 1e-12 && fabs(c->dec[1] + 1.5) < 1e-12, "positions %g %g", c->ra[1], c->dec[1]);
        CHECK(k0 && !strcmp(k0, "7") && !k2, "short with null: '%s' '%s'", k0 ? k0 : "", k2 ? k2 : "(null)");
        CHECK(!s1 && s2 && !strcmp(s2, "3.25"), "float NaN and 3.25");
        catalog_free(c);
    }
    g_free(path);
}

static void test_region_text(void) {
    char line[] = "circle(1,2,3) # color=red text={my background source} background";
    char nm[64] = "";
    CHECK(ds9_take_text(line, nm, sizeof nm) && !strcmp(nm, "my background source"), "text={…} read");
    CHECK(strstr(line, "my background") == NULL && strstr(line, " background"), "text blanked, role kept");
    DS9Region r;
    memset(&r, 0, sizeof r);
    r.type = REG_ANNULUS;
    char b[80], s[80];
    region_label(NULL, &r, b, sizeof b);
    CHECK(strstr(b, "annulus") != NULL, "label of an unnamed region: %s", b);
    region_file_stem("#3 circle", s, sizeof s);
    CHECK(!strcmp(s, "3_circle"), "file stem: %s", s);
}

int main(void) {
    char *dir = g_dir_make_tmp("brewer-test-XXXXXX", NULL);
    test_coords();
    test_wcs(dir);
    test_wcs_frames(dir);
    test_units_beams(dir);
    test_vectors();
    test_gfit();
    test_rgb_keywords(dir);
    test_healpix();
    test_stats();
    test_line_sample();
    test_parsing();
    test_catalogs(dir);
    test_region_text();
    test_votable_binary(dir);
    char *cmd = g_strdup_printf("rm -rf '%s'", dir);
    if (system(cmd)) {}
    g_free(cmd);
    g_free(dir);
    printf("%d checks passed, %d failed\n", n_ok, n_fail);
    return n_fail ? 1 : 0;
}
