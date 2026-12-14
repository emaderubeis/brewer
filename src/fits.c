/* fits.c — FITS header parsing (no pixel I/O). */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * FITS header parsing (main thread; fast, no pixel I/O)
 * ------------------------------------------------------------------------- */
static bool key_dbl(fitsfile *f, const char *key, double *out) {
    int st = 0;
    double v = 0.0;
    if (fits_read_key(f, TDOUBLE, key, &v, NULL, &st) == 0) { *out = v; return true; }
    return false;
}

static bool key_str(fitsfile *f, const char *key, char *out) {
    int st = 0;
    char v[FLEN_VALUE] = {0};
    if (fits_read_key(f, TSTRING, key, v, NULL, &st) == 0) {
        g_strstrip(v);
        snprintf(out, FLEN_VALUE, "%s", v);
        return true;
    }
    return false;
}

/* AIPS writes the restoring beam only in HISTORY cards */
static void parse_aips_beam(const char *hdr80, size_t ncards, FITSImage *img) {
    for (size_t i = 0; i < ncards; i++) {
        char card[81];
        memcpy(card, hdr80 + i * 80, 80);
        card[80] = '\0';
        if (strncmp(card, "HISTORY", 7) != 0) continue;
        char *p = strstr(card, "BMAJ=");
        if (!p) continue;
        double bmaj = 0, bmin = 0, bpa = 0;
        char *q = strstr(card, "BMIN=");
        char *r = strstr(card, "BPA=");
        if (sscanf(p + 5, "%lf", &bmaj) == 1 && q && sscanf(q + 5, "%lf", &bmin) == 1) {
            img->bmaj_arcsec = bmaj * 3600.0;
            img->bmin_arcsec = bmin * 3600.0;
            if (r && sscanf(r + 4, "%lf", &bpa) == 1) img->bpa_deg = bpa;
        }
    }
}

/* Per-plane RGB keywords: BRW<stem><n> (Brewer), else EMA<stem><n> (files written by EMAviewer) */
static bool rgb_key_str(fitsfile *fptr, const char *stem, int c, char *v) {
    char key[24];
    for (int pre = 0; pre < 2; pre++) {
        snprintf(key, sizeof(key), "%s%s%d", pre ? "EMA" : "BRW", stem, c + 1);
        if (key_str(fptr, key, v)) return true;
    }
    return false;
}
static bool rgb_key_dbl(fitsfile *fptr, const char *stem, int c, double *v) {
    char key[24];
    for (int pre = 0; pre < 2; pre++) {
        snprintf(key, sizeof(key), "%s%s%d", pre ? "EMA" : "BRW", stem, c + 1);
        if (key_dbl(fptr, key, v)) return true;
    }
    return false;
}

/* The first plane of an image HDU (blanks as NaN; malloc'd, NULL on failure) */
float *fits_read_first_plane(const FITSImage *img, char *err, size_t n) {
    size_t npix = (size_t)img->width * (size_t)img->height;
    float *buf = malloc(npix * sizeof(float));
    if (!buf) { snprintf(err, n, "Not enough memory for %ld × %ld pixels.", img->width, img->height); return NULL; }
    fitsfile *fp = NULL;
    int st = 0, type = 0, anynul = 0;
    long fpixel[MAX_NAXIS];
    for (int a = 0; a < MAX_NAXIS; a++) fpixel[a] = 1;
    float nanv = NAN;
    g_mutex_lock(&g_fits_lock);
    if (!fits_open_file(&fp, img->filepath, READONLY, &st)) {
        fits_movabs_hdu(fp, img->image_hdu > 0 ? img->image_hdu : 1, &type, &st);
        fits_read_pix(fp, TFLOAT, fpixel, (LONGLONG)npix, &nanv, buf, &anynul, &st);
    }
    char msg[FLEN_STATUS] = "";
    if (st) fits_get_errstatus(st, msg);
    int s2 = 0;
    if (fp) fits_close_file(fp, &s2);
    g_mutex_unlock(&g_fits_lock);
    if (st) { snprintf(err, n, "Cannot read the image: %s", msg); free(buf); return NULL; }
    return buf;
}

/* "file.fits", or "file.fits [SCI]" / "file.fits [HDU 3]" for an extension (g_free it) */
char *image_display_name(const FITSImage *im) {
    char *bn = g_path_get_basename(im->filepath);
    if (im->image_hdu <= 1) return bn;
    char *s = im->extname[0] ? g_strdup_printf("%s [%s]", bn, im->extname) : g_strdup_printf("%s [HDU %d]", bn, im->image_hdu);
    g_free(bn);
    return s;
}

/* Image HDUs with at least two axes (compressed images count as images) */
int fits_image_hdus(const char *path, FitsHduInfo *out, int max) {
    fitsfile *fp = NULL;
    int st = 0, nh = 0, n = 0;
    g_mutex_lock(&g_fits_lock);
    if (!fits_open_file(&fp, path, READONLY, &st)) {
        fits_get_num_hdus(fp, &nh, &st);
        for (int h = 1; h <= nh && n < max; h++) {
            int type = 0, naxis = 0, bitpix = 0, s2 = 0;
            long ax[MAX_NAXIS] = {0};
            if (fits_movabs_hdu(fp, h, &type, &s2) || type != IMAGE_HDU) continue;
            fits_get_img_dim(fp, &naxis, &s2);
            if (naxis < 2 || naxis > MAX_NAXIS) continue;
            fits_get_img_size(fp, MAX_NAXIS, ax, &s2);
            fits_get_img_type(fp, &bitpix, &s2);
            if (s2 || ax[0] <= 0 || ax[1] <= 0) continue;
            FitsHduInfo *o = &out[n++];
            memset(o, 0, sizeof *o);
            o->hdu = h;
            o->naxis = naxis;
            o->bitpix = bitpix;
            for (int a = 0; a < naxis && a < 4; a++) o->naxes[a] = ax[a];
            s2 = 0;
            if (fits_read_key_str(fp, "EXTNAME", o->extname, NULL, &s2)) o->extname[0] = 0;
            s2 = 0;
            if (fits_read_key(fp, TINT, "EXTVER", &o->extver, NULL, &s2)) o->extver = 0;
            s2 = 0;
            o->compressed = fits_is_compressed_image(fp, &s2) == 1;
        }
        int s3 = 0;
        fits_close_file(fp, &s3);
    }
    g_mutex_unlock(&g_fits_lock);
    return n;
}

bool read_fits_header(const char *filepath, FITSImage *img, char *err_buf, size_t err_len) {
    return read_fits_header_hdu(filepath, 0, img, err_buf, err_len);
}

bool read_fits_header_hdu(const char *filepath, int want_hdu, FITSImage *img, char *err_buf, size_t err_len) {
    memset(img, 0, sizeof(*img));
    img->cube_axis = -1;
    fitsfile *fptr = NULL;
    int status = 0;
    bool ok = false;

    g_mutex_lock(&g_fits_lock);
    if (fits_open_file(&fptr, filepath, READONLY, &status)) {
        char tmp[FLEN_STATUS];
        fits_get_errstatus(status, tmp);
        snprintf(err_buf, err_len, "%s", tmp);
        goto done;
    }

    int num_hdus = 0, first = 1;
    fits_get_num_hdus(fptr, &num_hdus, &status);
    fits_get_hdu_num(fptr, &first);      /* "file.fits[2]" opens at HDU 2 */
    if (want_hdu > 0) first = want_hdu;
    int target_hdu = -1, naxis = 0, bitpix = 0;
    long naxes[MAX_NAXIS] = {0};

    for (int h = first; h <= (want_hdu > 0 ? want_hdu : num_hdus); h++) {
        int hdutype = 0;
        status = 0;
        if (fits_movabs_hdu(fptr, h, &hdutype, &status)) continue;
        if (hdutype != IMAGE_HDU) continue;
        fits_get_img_dim(fptr, &naxis, &status);
        if (naxis < 2 || naxis > MAX_NAXIS) continue;
        fits_get_img_size(fptr, MAX_NAXIS, naxes, &status);
        fits_get_img_type(fptr, &bitpix, &status);
        if (!status && naxes[0] > 0 && naxes[1] > 0) { target_hdu = h; break; }
    }
    status = 0;
    if (target_hdu < 0) {
        if (want_hdu > 0) snprintf(err_buf, err_len, "HDU %d is not an image with two or more axes.", want_hdu);
        else snprintf(err_buf, err_len, "No 2D+ image HDU found in FITS file.");
        goto done;
    }
    {
        int s2 = 0;
        if (fits_read_key_str(fptr, "EXTNAME", img->extname, NULL, &s2)) img->extname[0] = 0;
    }

    img->width = naxes[0];
    img->height = naxes[1];
    img->naxis = naxis;
    img->image_hdu = target_hdu;
    img->bitpix = bitpix;
    snprintf(img->filepath, sizeof(img->filepath), "%s", filepath);

    /* Header text (80-char cards → newline separated) */
    char *hdr_str = NULL, *hdr_cards = NULL;
    int hdr_ncards = 0;
    int nkeys = 0;
    fits_hdr2str(fptr, 0, NULL, 0, &hdr_str, &nkeys, &status);
    status = 0;
    if (hdr_str) {
        size_t ncards = strlen(hdr_str) / 80;
        img->header_text = malloc(ncards * 81 + 1);
        if (img->header_text) {
            for (size_t i = 0; i < ncards; i++) {
                memcpy(img->header_text + i * 81, hdr_str + i * 80, 80);
                img->header_text[i * 81 + 80] = '\n';
            }
            img->header_text[ncards * 81] = '\0';
        }
        parse_aips_beam(hdr_str, ncards, img);
        hdr_cards = g_strndup(hdr_str, ncards * 80);
        hdr_ncards = (int)ncards;
        fits_free_memory(hdr_str, &status);
        status = 0;
    }

    /* Radio calibration keywords */
    char sval[FLEN_VALUE];
    if (key_str(fptr, "BUNIT", sval) && sval[0]) snprintf(img->bunit, sizeof(img->bunit), "%.63s", sval);
    else img->bunit[0] = 0;              /* no unit: no flux densities (nothing is assumed) */
    if (img->bmaj_arcsec > 0) img->hdr_beam_src = BEAM_HISTORY;

    double bmaj = 0, bmin = 0, bpa = 0;
    if (key_dbl(fptr, "BMAJ", &bmaj) && key_dbl(fptr, "BMIN", &bmin) && bmaj > 0 && bmin > 0) {
        img->bmaj_arcsec = bmaj * 3600.0;
        img->bmin_arcsec = bmin * 3600.0;
        img->bpa_deg = key_dbl(fptr, "BPA", &bpa) ? bpa : 0.0;
        img->hdr_beam_src = BEAM_HEADER;
    }
    img->hdr_bmaj = img->bmaj_arcsec;
    img->hdr_bmin = img->bmin_arcsec;
    img->hdr_bpa = img->bpa_deg;
    img->beam_src = img->hdr_beam_src;

    /* Celestial WCS: built-in TAN/SIN, or WCSLIB for other projections and distortions */
    if (hdr_cards) wcs_from_header(img, hdr_cards, hdr_ncards, naxes, naxis);

    /* Cube axis: first axis >= 3 with length > 1 that is not STOKES
     * (handles both FREQ/STOKES and STOKES/FREQ orderings). */
    int stokes_axis = -1;
    img->stokes_axis = -1;
    for (int a = 2; a < naxis; a++) {
        char key[24], ct[FLEN_VALUE] = {0};
        snprintf(key, sizeof(key), "CTYPE%d", a + 1);
        key_str(fptr, key, ct);
        if (strncmp(ct, "STOKES", 6) == 0) {
            if (stokes_axis < 0) stokes_axis = a;
            continue;
        }
        if (naxes[a] <= 1 || img->cube_axis >= 0) continue;
        img->cube_axis = a;
    }
    if (stokes_axis >= 0) {              /* Stokes parameter of each plane along the axis */
        double crval = 1, cdelt = 1, crpix = 1;
        char key[24];
        snprintf(key, sizeof key, "CRVAL%d", stokes_axis + 1);
        key_dbl(fptr, key, &crval);
        snprintf(key, sizeof key, "CDELT%d", stokes_axis + 1);
        key_dbl(fptr, key, &cdelt);
        snprintf(key, sizeof key, "CRPIX%d", stokes_axis + 1);
        key_dbl(fptr, key, &crpix);
        img->stokes_axis = stokes_axis;
        img->nstokes = (int)MIN(naxes[stokes_axis], 16);
        for (int i = 0; i < img->nstokes; i++) img->stokes_code[i] = (int)lround(crval + (i + 1 - crpix) * cdelt);
    }
    if (img->cube_axis < 0 && stokes_axis >= 0 && naxes[stokes_axis] > 1) img->cube_axis = stokes_axis;
    img->nslices = img->cube_axis >= 0 ? naxes[img->cube_axis] : 1;

    if (img->cube_axis >= 0) {
        int a = img->cube_axis + 1;
        char key[24];
        snprintf(key, sizeof(key), "CTYPE%d", a);
        img->has_spec = key_str(fptr, key, img->spec_ctype) && img->spec_ctype[0];
        snprintf(key, sizeof(key), "CUNIT%d", a);
        key_str(fptr, key, img->spec_cunit);
        snprintf(key, sizeof(key), "CRVAL%d", a);
        key_dbl(fptr, key, &img->spec_crval);
        img->spec_crpix = 1.0;
        snprintf(key, sizeof(key), "CRPIX%d", a);
        key_dbl(fptr, key, &img->spec_crpix);
        snprintf(key, sizeof(key), "CDELT%d", a);
        if (!key_dbl(fptr, key, &img->spec_cdelt)) {
            snprintf(key, sizeof(key), "CD%d_%d", a & 0xF, a & 0xF);
            key_dbl(fptr, key, &img->spec_cdelt);
        }
        if (!key_dbl(fptr, "RESTFRQ", &img->restfreq)) key_dbl(fptr, "RESTFREQ", &img->restfreq);
    }
    if (img->nslices == 3) {            /* possible RGB cube: per-plane metadata */
        static const char *const nm[3] = {"red", "green", "blue"};
        char v[FLEN_VALUE];
        img->is_rgb = ((key_str(fptr, "BRWRGB", v) || key_str(fptr, "EMARGB", v)) && (v[0] == 'T' || v[0] == '1'));
        for (int c = 0; c < 3; c++) {
            char key[24];
            snprintf(img->rgb_unit[c], sizeof(img->rgb_unit[c]), "%s", img->bunit);
            snprintf(img->rgb_name[c], sizeof(img->rgb_name[c]), "%s plane", nm[c]);
            img->rgb_bmaj[c] = img->bmaj_arcsec; img->rgb_bmin[c] = img->bmin_arcsec; img->rgb_bpa[c] = img->bpa_deg;
            if (rgb_key_str(fptr, "UNIT", c, v)) snprintf(img->rgb_unit[c], sizeof(img->rgb_unit[c]), "%.63s", v);
            for (int pre = 0; pre < 2; pre++) {          /* BRWNAMEn, or EMANAMEn from EMAviewer */
                char *ls = NULL;
                int s2 = 0;
                snprintf(key, sizeof(key), "%sNAME%d", pre ? "EMA" : "BRW", c + 1);
                bool got = !fits_read_key_longstr(fptr, key, &ls, NULL, &s2) && ls && ls[0];
                if (got) snprintf(img->rgb_name[c], sizeof(img->rgb_name[c]), "%s", ls);
                if (ls) fits_free_memory(ls, &s2);
                if (got) break;
            }
            double b1 = 0, b2 = 0, b3 = 0;
            if (rgb_key_dbl(fptr, "BMAJ", c, &b1)) {
                img->rgb_bmaj[c] = b1 * 3600.0;
                img->rgb_bmin[c] = rgb_key_dbl(fptr, "BMIN", c, &b2) ? b2 * 3600.0 : b1 * 3600.0;
                img->rgb_bpa[c] = rgb_key_dbl(fptr, "BPA", c, &b3) ? b3 : 0.0;
            } else if (img->is_rgb && strcmp(img->rgb_unit[c], img->bunit)) {
                img->rgb_bmaj[c] = img->rgb_bmin[c] = img->rgb_bpa[c] = 0;     /* other unit: header beam is not its own */
            }
        }
    }
    read_beams_table(fptr, img);         /* CASA per-channel beams */
    if (img->beam_tab && !img->is_rgb) {
        const float *t = img->beam_tab;   /* until a plane is shown: channel 0 */
        img->bmaj_arcsec = t[0]; img->bmin_arcsec = t[1]; img->bpa_deg = t[2];
        img->beam_src = BEAM_TABLE;
    }
    ok = true;
    g_free(hdr_cards);

done:
    status = 0;
    if (fptr) fits_close_file(fptr, &status);
    g_mutex_unlock(&g_fits_lock);
    return ok;
}

