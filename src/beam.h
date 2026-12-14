/* beam.h — Flux-density units (BUNIT) and the restoring beam of each plane. */
#pragma once

enum { PER_NONE = 0, PER_BEAM, PER_PIXEL, PER_SR, PER_ARCSEC2 };
enum { BEAM_NONE = 0, BEAM_HEADER, BEAM_HISTORY, BEAM_TABLE, BEAM_MANUAL, BEAM_RGB };

/* Jansky-based BUNIT → factor to mJy, what it is per (PER_*), and what follows ("/RMSF", " km/s").
 * false if not a Jansky unit. */
bool unit_parse(const char *bunit, double *to_mjy, int *per, char *suffix, size_t ns);
double unit_to_mjy_factor(const FITSImage *img);   /* 1 if not a Jansky unit */
bool unit_in_mjy(const FITSImage *img);            /* Jy, mJy, µJy… (shown in mJy); not MJy/sr */

/* Beam of a plane: set by hand, RGB plane, CASA per-channel table, or header. false if none. */
bool beam_of_plane(const Frame *f, long slice, double *bmaj, double *bmin, double *bpa, int *src);
void beam_select(Frame *f, long slice);            /* img.bmaj_arcsec… = the beam of this plane */
const char *beam_source_name(int src);
double beam_area_px(const FITSImage *im, double bmaj, double bmin);   /* NAN without beam or WCS */
double get_pixels_per_beam(const Frame *f);        /* beam area of the shown plane, NAN if none */

/* How to turn a pixel sum into a flux density: S [mJy] = Σ I / ppb × to_mjy */
typedef struct {
    bool ok;               /* false: why says what is missing */
    double ppb;            /* pixels per beam (Jy/beam), 1 (Jy/pixel), 1/Ω_pix (Jy/sr, Jy/arcsec²) */
    double to_mjy;
    double npb;            /* beam area in pixels; NAN without a beam */
    int per;
    char flux_unit[32];    /* "mJy", "mJy km/s" */
    char why[160];
} FluxUnits;
void flux_units(const Frame *f, FluxUnits *u);                                   /* shown plane */
void flux_units_for(const Frame *f, double bmaj, double bmin, FluxUnits *u);     /* given beam */

void read_beams_table(fitsfile *fp, FITSImage *img);   /* CASA BEAMS extension, if any */
void image_free(FITSImage *img);                       /* header text, beam table, WCS */
