/* beam.c — Flux-density units (BUNIT) and the restoring beam of each plane:
 * CASA per-plane BEAMS table, header BMAJ/BMIN (or AIPS HISTORY), or a beam set by hand. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * BUNIT. Case matters: "MJy/sr" is mega-, "mJy/beam" milli-Jansky.
 * ------------------------------------------------------------------------- */
static int jy_index(const char *u) {
    for (int i = 0; u[i] && u[i + 1]; i++)
        if ((u[i] == 'J' || u[i] == 'j') && (u[i + 1] == 'y' || u[i + 1] == 'Y')) return i;
    return -1;
}

/* SI prefix before "Jy" → factor to mJy; 0 if the letter before is not a prefix */
static double prefix_to_mjy(const char *u, int i) {
    if (i == 0 || u[i - 1] == ' ' || u[i - 1] == '(') return 1e3;
    if (i >= 2 && ((unsigned char)u[i - 2] == 0xC2 && (unsigned char)u[i - 1] == 0xB5)) return 1e-3;   /* µ */
    if (i >= 2 && ((unsigned char)u[i - 2] == 0xCE && (unsigned char)u[i - 1] == 0xBC)) return 1e-3;   /* μ */
    switch (u[i - 1]) {
    case 'm': return 1.0;
    case 'u': case 'U': return 1e-3;
    case 'n': return 1e-6;
    case 'k': case 'K': return 1e6;
    case 'M': return 1e9;
    case 'G': return 1e12;
    default: return 0.0;
    }
}

/* Skip a "-1", "^-1", "**-1", "**(-1)" exponent */
static const char *skip_inverse(const char *p) {
    static const char *const ex[] = {"**(-1)", "**-1", "^(-1)", "^-1", "-1", NULL};
    for (int i = 0; ex[i]; i++)
        if (!strncmp(p, ex[i], strlen(ex[i]))) return p + strlen(ex[i]);
    return p;
}

bool unit_parse(const char *bunit, double *to_mjy, int *per, char *suffix, size_t ns) {
    *per = PER_NONE;
    *to_mjy = 1.0;
    if (suffix && ns) suffix[0] = 0;
    int i = bunit ? jy_index(bunit) : -1;
    if (i < 0) return false;
    double f = prefix_to_mjy(bunit, i);
    if (f == 0.0) return false;
    *to_mjy = f;
    const char *p = bunit + i + 2;
    while (*p == ' ' || *p == '/' || *p == '.' || *p == '*') p++;
    char low[64];
    str_lower(p, low, sizeof low);
    static const struct { const char *w; int per; } kw[] = {
        {"beam", PER_BEAM}, {"bm", PER_BEAM}, {"pixel", PER_PIXEL}, {"pix", PER_PIXEL}, {"steradian", PER_SR},
        {"sr", PER_SR}, {"arcsec**2", PER_ARCSEC2}, {"arcsec^2", PER_ARCSEC2}, {"arcsec2", PER_ARCSEC2},
        {"sq.arcsec", PER_ARCSEC2}, {NULL, 0}};
    for (int k = 0; kw[k].w; k++) {
        size_t n = strlen(kw[k].w);
        if (strncmp(low, kw[k].w, n) || isalpha((unsigned char)low[n])) continue;
        *per = kw[k].per;
        p = skip_inverse(p + n);
        break;
    }
    if (suffix && ns) {                  /* what follows, e.g. ".km/s" → " km/s", "/RMSF" */
        while (*p == ' ') p++;
        if (*p == '.' || *p == '*') snprintf(suffix, ns, " %s", p + 1);
        else if (*p) snprintf(suffix, ns, "%s%s", *p == '/' ? "" : " ", p);
    }
    return true;
}

double unit_to_mjy_factor(const FITSImage *img) {
    double f;
    int per;
    return unit_parse(img->bunit, &f, &per, NULL, 0) ? f : 1.0;
}

/* Radio-style units (up to Jy) are shown in mJy; MJy/sr and the like keep their own unit */
bool unit_in_mjy(const FITSImage *img) {
    double f;
    int per;
    return unit_parse(img->bunit, &f, &per, NULL, 0) && f <= 1e3;
}

/* -------------------------------------------------------------------------
 * Beams
 * ------------------------------------------------------------------------- */
const char *beam_source_name(int src) {
    switch (src) {
    case BEAM_HEADER: return "header";
    case BEAM_HISTORY: return "AIPS";
    case BEAM_TABLE: return "per channel";
    case BEAM_MANUAL: return "by hand";
    case BEAM_RGB: return "plane";
    default: return "none";
    }
}

bool beam_of_plane(const Frame *f, long slice, double *bmaj, double *bmin, double *bpa, int *src) {
    const FITSImage *im = &f->img;
    double a = 0, b = 0, p = 0;
    int s = BEAM_NONE;
    if (f->man_bmaj > 0 && f->man_bmin > 0) {
        a = f->man_bmaj; b = f->man_bmin; p = f->man_bpa; s = BEAM_MANUAL;
    } else if (im->is_rgb && slice >= 0 && slice < 3) {
        a = im->rgb_bmaj[slice]; b = im->rgb_bmin[slice]; p = im->rgb_bpa[slice]; s = a > 0 ? BEAM_RGB : BEAM_NONE;
    } else if (im->beam_tab && im->beam_nchan > 0) {
        bool stokes_cube = im->stokes_axis >= 0 && im->stokes_axis == im->cube_axis;   /* planes are I, Q, … */
        long c = im->beam_nchan == 1 || stokes_cube ? 0 : slice;
        int pol = im->beam_npol == 1 ? 0 : CLAMP(stokes_cube ? (int)slice : f->stokes, 0, im->beam_npol - 1);
        if (c >= 0 && c < im->beam_nchan) {
            const float *t = im->beam_tab + 3 * ((size_t)c * im->beam_npol + pol);
            a = t[0]; b = t[1]; p = t[2]; s = BEAM_TABLE;
        }
    } else if (im->hdr_bmaj > 0 && im->hdr_bmin > 0) {
        a = im->hdr_bmaj; b = im->hdr_bmin; p = im->hdr_bpa; s = im->hdr_beam_src;
    }
    if (!(a > 0 && b > 0)) { a = b = p = 0; s = BEAM_NONE; }
    if (bmaj) *bmaj = a;
    if (bmin) *bmin = b;
    if (bpa) *bpa = p;
    if (src) *src = s;
    return s != BEAM_NONE;
}

void beam_select(Frame *f, long slice) {
    double a, b, p;
    int s;
    beam_of_plane(f, slice, &a, &b, &p, &s);
    f->img.bmaj_arcsec = a;
    f->img.bmin_arcsec = b;
    f->img.bpa_deg = p;
    f->img.beam_src = s;
}

double beam_area_px(const FITSImage *im, double bmaj, double bmin) {
    if (!(bmaj > 0 && bmin > 0) || !im->has_wcs) return NAN;
    double ps = pixel_scale_arcsec(im);
    return ps > 0 ? (M_PI * bmaj * bmin) / (4.0 * M_LN2) / (ps * ps) : NAN;
}

/* Beam area of the shown plane in pixels (NAN without a beam or celestial WCS) */
double get_pixels_per_beam(const Frame *f) { return beam_area_px(&f->img, f->img.bmaj_arcsec, f->img.bmin_arcsec); }

/* -------------------------------------------------------------------------
 * Flux densities: S = Σ I / ppb × to_mjy
 * ------------------------------------------------------------------------- */
void flux_units_for(const Frame *f, double bmaj, double bmin, FluxUnits *u) {
    const FITSImage *im = &f->img;
    char suffix[48];
    memset(u, 0, sizeof *u);
    u->npb = beam_area_px(im, bmaj, bmin);
    u->ppb = NAN;
    if (!unit_parse(im->bunit, &u->to_mjy, &u->per, suffix, sizeof suffix)) {
        u->to_mjy = 1.0;
        if (!im->bunit[0]) snprintf(u->why, sizeof u->why, "No flux densities: the header has no BUNIT.");
        else snprintf(u->why, sizeof u->why, "No flux densities: the unit (%.40s) is not a Jansky unit.", im->bunit);
        return;
    }
    snprintf(u->flux_unit, sizeof u->flux_unit, "mJy%.24s", suffix);
    double ps = im->has_wcs ? pixel_scale_arcsec(im) : NAN;
    switch (u->per) {
    case PER_BEAM:
        if (!isfinite(u->npb)) {
            snprintf(u->why, sizeof u->why, im->has_wcs ? "No flux densities: the image is in %.30s but has no beam (Set… on the Beam row)."
                                                        : "No flux densities: %.30s needs a celestial WCS for the pixel size.", im->bunit);
            return;
        }
        u->ppb = u->npb;
        break;
    case PER_PIXEL:
        u->ppb = 1.0;
        break;
    case PER_SR:
    case PER_ARCSEC2:
        if (!(ps > 0)) {
            snprintf(u->why, sizeof u->why, "No flux densities: %.30s needs a celestial WCS for the pixel size.", im->bunit);
            return;
        }
        u->ppb = u->per == PER_SR ? 1.0 / (ps * ps * pow(M_PI / 648000.0, 2)) : 1.0 / (ps * ps);
        break;
    default:
        snprintf(u->why, sizeof u->why, "No flux densities: %.30s is not per beam, pixel or solid angle.", im->bunit);
        return;
    }
    u->ok = true;
}

void flux_units(const Frame *f, FluxUnits *u) { flux_units_for(f, f->img.bmaj_arcsec, f->img.bmin_arcsec, u); }

/* -------------------------------------------------------------------------
 * CASA per-plane beams: binary table EXTNAME = 'BEAMS' with BMAJ, BMIN, BPA, CHAN, POL
 * ------------------------------------------------------------------------- */
static double angle_unit_to_arcsec(const char *u) {
    char l[32];
    str_lower(u, l, sizeof l);
    if (!strncmp(l, "deg", 3)) return 3600.0;
    if (!strncmp(l, "arcmin", 6)) return 60.0;
    if (!strncmp(l, "rad", 3)) return 648000.0 / M_PI;
    if (!strncmp(l, "mas", 3) || !strncmp(l, "milliarcsec", 11)) return 1e-3;
    return 1.0;   /* arcsec, the CASA default */
}

static double angle_unit_to_deg(const char *u) {
    char l[32];
    str_lower(u, l, sizeof l);
    return !strncmp(l, "rad", 3) ? 180.0 / M_PI : 1.0;
}

void read_beams_table(fitsfile *fp, FITSImage *img) {
    int st = 0, hdutype = 0, cur = 0;
    fits_get_hdu_num(fp, &cur);
    if (fits_movnam_hdu(fp, BINARY_TBL, "BEAMS", 0, &st)) { st = 0; fits_movabs_hdu(fp, cur, &hdutype, &st); return; }
    long nrows = 0;
    int cmaj, cmin, cpa, cch = -1, cpol = -1;
    fits_get_num_rows(fp, &nrows, &st);
    fits_get_colnum(fp, CASEINSEN, "BMAJ", &cmaj, &st);
    fits_get_colnum(fp, CASEINSEN, "BMIN", &cmin, &st);
    fits_get_colnum(fp, CASEINSEN, "BPA", &cpa, &st);
    int s2 = 0;
    if (fits_get_colnum(fp, CASEINSEN, "CHAN", &cch, &s2)) cch = -1;
    s2 = 0;
    if (fits_get_colnum(fp, CASEINSEN, "POL", &cpol, &s2)) cpol = -1;
    long nchan = 0, npol = 0;
    s2 = 0;
    fits_read_key_lng(fp, "NCHAN", &nchan, NULL, &s2);
    s2 = 0;
    fits_read_key_lng(fp, "NPOL", &npol, NULL, &s2);
    if (st || nrows <= 0) goto out;
    double *maj = g_new(double, nrows), *mn = g_new(double, nrows), *pa = g_new(double, nrows);
    long *ch = g_new0(long, nrows), *pol = g_new0(long, nrows);
    fits_read_col(fp, TDOUBLE, cmaj, 1, 1, nrows, NULL, maj, NULL, &st);
    fits_read_col(fp, TDOUBLE, cmin, 1, 1, nrows, NULL, mn, NULL, &st);
    fits_read_col(fp, TDOUBLE, cpa, 1, 1, nrows, NULL, pa, NULL, &st);
    if (cch > 0) fits_read_col(fp, TLONG, cch, 1, 1, nrows, NULL, ch, NULL, &st);
    else for (long r = 0; r < nrows; r++) ch[r] = r;
    if (cpol > 0) fits_read_col(fp, TLONG, cpol, 1, 1, nrows, NULL, pol, NULL, &st);
    for (long r = 0; r < nrows; r++) {
        nchan = MAX(nchan, ch[r] + 1);
        npol = MAX(npol, pol[r] + 1);
    }
    if (!st && nchan > 0 && npol > 0 && nchan * npol <= 10000000) {
        char key[16], u[FLEN_VALUE] = "";
        double fmaj, fmin, fpa;
        snprintf(key, sizeof key, "TUNIT%d", cmaj);
        s2 = 0; u[0] = 0; fits_read_key_str(fp, key, u, NULL, &s2); fmaj = angle_unit_to_arcsec(u);
        snprintf(key, sizeof key, "TUNIT%d", cmin);
        s2 = 0; u[0] = 0; fits_read_key_str(fp, key, u, NULL, &s2); fmin = angle_unit_to_arcsec(u);
        snprintf(key, sizeof key, "TUNIT%d", cpa);
        s2 = 0; u[0] = 0; fits_read_key_str(fp, key, u, NULL, &s2); fpa = angle_unit_to_deg(u);
        img->beam_tab = g_new0(float, 3 * nchan * npol);
        img->beam_nchan = nchan;
        img->beam_npol = (int)npol;
        for (long r = 0; r < nrows; r++) {
            if (ch[r] < 0 || pol[r] < 0) continue;
            float *t = img->beam_tab + 3 * (ch[r] * npol + pol[r]);
            t[0] = (float)(maj[r] * fmaj);
            t[1] = (float)(mn[r] * fmin);
            t[2] = (float)(pa[r] * fpa);
        }
    }
    g_free(maj); g_free(mn); g_free(pa); g_free(ch); g_free(pol);
out:
    st = 0;
    fits_movabs_hdu(fp, cur, &hdutype, &st);
}

/* Free what a FITSImage owns */
void image_free(FITSImage *img) {
    free(img->header_text);
    img->header_text = NULL;
    g_free(img->beam_tab);
    img->beam_tab = NULL;
    img->beam_nchan = 0;
    wcs_unref(img);
}
