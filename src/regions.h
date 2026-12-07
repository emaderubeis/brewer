/* regions.h — Region geometry, sub-pixel photometry and pixel statistics. */
#pragma once

/* n equal rings between rin and rout */
void annulus_set_equal(DS9Region *r, double rin, double rout, int n);

void region_prepare(DS9Region *reg);

/* Line region: midpoint (cx, cy), half-length r1, angle_deg from the image x axis */
void line_ends(const DS9Region *r, double *x0, double *y0, double *x1, double *y1);

void line_set_ends(DS9Region *r, double x0, double y0, double x1, double y1);

/* Distance (pixels) from (x, y) to a segment; *t = position along it (0..1) */
double seg_dist(double x, double y, double x0, double y0, double x1, double y1, double *t);

bool point_in_region(const DS9Region *reg, double x, double y);

bool region_bbox(const DS9Region *reg, long w, long h,
        long *x0, long *x1, long *y0, long *y1);

double get_pixels_per_beam(const Frame *f);

double unit_to_mjy_factor(const FITSImage *img);

void fmt_noise(double value, const FITSImage *img, char *buf, size_t n);

/* Sample statistics (std/var with ddof = 1, like CASA imstat); reorders v[] */
void pix_stats(float *v, long n, PixStats *ps);

/* Geometric area in pixels² */
double region_area_pix(const DS9Region *r);

/* Centre in pixel coords (area centroid for polygons) */
void region_centre(const DS9Region *r, double *cx, double *cy);

/* Centre as text: lon/lat strings (sexagesimal or galactic degrees) and degrees. False without WCS. */
bool region_world(const FITSImage *im, const DS9Region *r, char *a, size_t na, char *b, size_t nb,
        double *lon_deg, double *lat_deg);

void fmt_region_size(const FITSImage *im, const DS9Region *r, char *buf, size_t n);

/* Unit for pixel statistics: Jy-based images in mJy (like the Peak column), others in BUNIT */
void stat_unit(const FITSImage *im, double *scale, char *label, size_t n);

void recalc_fluxes(Frame *f);

void recalc_all_frames(AppState *app);
