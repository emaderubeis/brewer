/* fits.h — FITS header parsing (no pixel I/O). */
#pragma once

bool read_fits_header(const char *filepath, FITSImage *img, char *err_buf, size_t err_len);
