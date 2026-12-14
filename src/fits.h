/* fits.h — FITS header parsing (no pixel I/O). */
#pragma once

typedef struct {
    int hdu;                 /* 1-based */
    char extname[FLEN_VALUE];
    int extver, naxis, bitpix;
    long naxes[4];
    bool compressed;
} FitsHduInfo;

/* The first plane of an image HDU (blanks as NaN; malloc'd, NULL on failure) */
float *fits_read_first_plane(const FITSImage *img, char *err, size_t n);

/* "file.fits", or "file.fits [SCI]" / "file.fits [HDU 3]" for an extension (g_free it) */
char *image_display_name(const FITSImage *im);

/* The image HDUs (two or more axes) of a file; returns how many (at most max) */
int fits_image_hdus(const char *path, FitsHduInfo *out, int max);

/* Header of image HDU want_hdu (1-based); 0: the first image HDU */
bool read_fits_header_hdu(const char *filepath, int want_hdu, FITSImage *img, char *err_buf, size_t err_len);

bool read_fits_header(const char *filepath, FITSImage *img, char *err_buf, size_t err_len);
