/* test_core.c — checks of the numerical core against reference values (astropy) and of file compatibility.
 * Built by "make test"; includes the whole program (src/unity.c) so internal functions can be called. */
#define main brewer_main
#include "../src/unity.c"
#undef main
#include "reference.h"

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

int main(void) {
    char *dir = g_dir_make_tmp("brewer-test-XXXXXX", NULL);
    test_coords();
    test_wcs(dir);
    test_rgb_keywords(dir);
    test_healpix();
    test_stats();
    test_line_sample();
    test_parsing();
    char *cmd = g_strdup_printf("rm -rf '%s'", dir);
    if (system(cmd)) {}
    g_free(cmd);
    g_free(dir);
    printf("%d checks passed, %d failed\n", n_ok, n_fail);
    return n_fail ? 1 : 0;
}
