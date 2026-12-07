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

bool read_fits_header(const char *filepath, FITSImage *img, char *err_buf, size_t err_len) {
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

    int num_hdus = 0;
    fits_get_num_hdus(fptr, &num_hdus, &status);
    int target_hdu = -1, naxis = 0, bitpix = 0;
    long naxes[MAX_NAXIS] = {0};

    for (int h = 1; h <= num_hdus; h++) {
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
        snprintf(err_buf, err_len, "No 2D+ image HDU found in FITS file.");
        goto done;
    }

    img->width = naxes[0];
    img->height = naxes[1];
    img->naxis = naxis;
    img->image_hdu = target_hdu;
    img->bitpix = bitpix;
    snprintf(img->filepath, sizeof(img->filepath), "%s", filepath);

    /* Header text (80-char cards → newline separated) */
    char *hdr_str = NULL;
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
        fits_free_memory(hdr_str, &status);
        status = 0;
    }

    /* Radio calibration keywords */
    char sval[FLEN_VALUE];
    if (key_str(fptr, "BUNIT", sval) && sval[0]) snprintf(img->bunit, sizeof(img->bunit), "%.63s", sval);
    else snprintf(img->bunit, sizeof(img->bunit), "Jy/beam");

    double bmaj = 0, bmin = 0, bpa = 0;
    if (key_dbl(fptr, "BMAJ", &bmaj) && key_dbl(fptr, "BMIN", &bmin)) {
        img->bmaj_arcsec = bmaj * 3600.0;
        img->bmin_arcsec = bmin * 3600.0;
        if (key_dbl(fptr, "BPA", &bpa)) img->bpa_deg = bpa;
    }

    /* Celestial WCS: CD matrix, or CDELT with PC matrix, or CDELT + CROTA2 */
    char ctype1[FLEN_VALUE] = {0}, ctype2[FLEN_VALUE] = {0};
    if (key_str(fptr, "CTYPE1", ctype1) && key_str(fptr, "CTYPE2", ctype2) &&
        (strncmp(ctype1, "RA", 2) == 0 || strncmp(ctype1, "GLON", 4) == 0)) {
        img->has_wcs = true;
        img->is_galactic = strncmp(ctype1, "GLON", 4) == 0;
        /* NCP is SIN with a tiny extra term; treated as SIN here */
        img->is_sin_proj = strstr(ctype1, "-SIN") || strstr(ctype1, "-NCP");
        img->crpix1 = img->crpix2 = 1.0;
        key_dbl(fptr, "CRVAL1", &img->crval1);
        key_dbl(fptr, "CRVAL2", &img->crval2);
        key_dbl(fptr, "CRPIX1", &img->crpix1);
        key_dbl(fptr, "CRPIX2", &img->crpix2);

        double cd11 = 0;
        if (key_dbl(fptr, "CD1_1", &cd11)) {
            img->cd11 = cd11;
            key_dbl(fptr, "CD1_2", &img->cd12);
            key_dbl(fptr, "CD2_1", &img->cd21);
            key_dbl(fptr, "CD2_2", &img->cd22);
        } else {
            double cdelt1 = 0, cdelt2 = 0, crota2 = 0;
            key_dbl(fptr, "CDELT1", &cdelt1);
            key_dbl(fptr, "CDELT2", &cdelt2);
            double pc11 = 1, pc12 = 0, pc21 = 0, pc22 = 1;
            if (key_dbl(fptr, "PC1_1", &pc11)) {
                key_dbl(fptr, "PC1_2", &pc12);
                key_dbl(fptr, "PC2_1", &pc21);
                key_dbl(fptr, "PC2_2", &pc22);
                img->cd11 = cdelt1 * pc11;
                img->cd12 = cdelt1 * pc12;
                img->cd21 = cdelt2 * pc21;
                img->cd22 = cdelt2 * pc22;
            } else {
                key_dbl(fptr, "CROTA2", &crota2);
                double rad = crota2 * (M_PI / 180.0);
                img->cd11 = cdelt1 * cos(rad);
                img->cd12 = -cdelt2 * sin(rad);
                img->cd21 = cdelt1 * sin(rad);
                img->cd22 = cdelt2 * cos(rad);
            }
        }
        if (fabs(img->cd11 * img->cd22 - img->cd12 * img->cd21) < 1e-30) img->has_wcs = false;
    }

    /* Cube axis: first axis >= 3 with length > 1 that is not STOKES
     * (handles both FREQ/STOKES and STOKES/FREQ orderings). */
    int stokes_axis = -1;
    for (int a = 2; a < naxis; a++) {
        if (naxes[a] <= 1) continue;
        char key[24], ct[FLEN_VALUE] = {0};
        snprintf(key, sizeof(key), "CTYPE%d", a + 1);
        key_str(fptr, key, ct);
        if (strncmp(ct, "STOKES", 6) == 0) {
            if (stokes_axis < 0) stokes_axis = a;
            continue;
        }
        img->cube_axis = a;
        break;
    }
    if (img->cube_axis < 0) img->cube_axis = stokes_axis;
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
    ok = true;

done:
    status = 0;
    if (fptr) fits_close_file(fptr, &status);
    g_mutex_unlock(&g_fits_lock);
    return ok;
}

