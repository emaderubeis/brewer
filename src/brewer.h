/* brewer.h — shared types, constants and the module interfaces.
 *
 * Every .c file includes only this header. It holds the data structures used across
 * modules (FITSImage, Frame, DS9Region, AppState, …) and, at the end, the header of
 * each module, which lists the functions that module offers to the others. */
#pragma once

#include <ctype.h>
#include <curl/curl.h>
#include <glib/gstdio.h>
#include <time.h>
#include <fitsio.h>
#include <gtk/gtk.h>
#include <cairo-pdf.h>
#include <pango/pangocairo.h>
#include <locale.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_LN2
#define M_LN2 0.69314718055994530942
#endif
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define LUT_SIZE 16384
#define STATS_MAX_SAMPLES 300000
#define DEFAULT_CACHE_MB 1024
#define MAX_PREFETCH_RADIUS 6
#define PLAY_INTERVAL_MS 100
#define BLINK_INTERVAL_MS 500
#define MAX_NAXIS 10
#define MAX_FRAMES 8
#define MAX_CONTOUR_LEVELS 32
#define RMS_MASK_SUP 1e-7      /* findrms(): ignore |v| <= maskSup (blanked / zero padding) */
#define RMS_CLIP 3.0
#define RMS_TOL 0.1
#define RMS_MAX_ITER 10
#define COLOR_BG  0xFF141417u
#define COLOR_NAN 0xFF2A2A30u
#define C_LIGHT_KMS 299792.458
#define DEFAULT_CONTOUR_LEVELS "-3, 3, 5, 10, 20, 50, 100"

#define N_PCT_PRESETS 4
enum { IV_MINMAX = N_PCT_PRESETS, IV_CUSTOM = N_PCT_PRESETS + 1 };
#define IV_DEFAULT IV_MINMAX /* default display limits: image min/max */

typedef enum {
    MODE_NAVIGATE = 0,
    MODE_CIRCLE,
    MODE_ELLIPSE,
    MODE_RECT,
    MODE_POLYGON,
    MODE_ANNULUS,
    MODE_LINE,
    N_MODES
} DrawMode;

typedef enum { REG_CIRCLE = 0, REG_ELLIPSE, REG_RECT, REG_POLYGON, REG_ANNULUS, REG_LINE } RegionType;
#define MAX_ANN_RADII 101    /* up to 100 rings per annulus */
typedef enum { ROLE_SOURCE = 0, ROLE_BACKGROUND } RegionRole;
typedef enum { LS_SOLID = 0, LS_DASHED, LS_DOTTED } LineDash;
/* Line style of a region or of contours. has_color false / width <= 0: defaults */
typedef struct { bool has_color; double r, g, b; double width; int dash; } LineStyle;

typedef struct {
    char name[64];
    RegionType type;
    RegionRole role;
    LineStyle style;
    double cx, cy;       /* 0-based FITS pixel center */
    double r1, r2;       /* circle: r1=radius; ellipse: semi-axes; rect: half-sizes */
    double angle_deg;    /* rotation angle in degrees */
    double ca, sa;       /* cached cos/sin of angle */
    double *poly_x;
    double *poly_y;
    int poly_n;
    /* annulus: ann_n radii (ascending), ann_n - 1 rings; r1 = inner, r2 = outer radius */
    double ann_r[MAX_ANN_RADII];
    int ann_n;
    /* Computed photometry */
    double flux_mjy;
    double flux_err_stat_mjy;  /* sigma * sqrt(N_beams) */
    double flux_err_cal_mjy;   /* f_cal * |S| */
    double flux_err_mjy;       /* quadrature sum */
    double peak_mjy_bm;
    double n_beams;
    bool valid;
    /* Pixel statistics (pixel centres inside the region, NaN excluded; raw image units) */
    long npix;
    double st_mean, st_std, st_var, st_median, st_min, st_max;
} DS9Region;

typedef struct {
    bool valid;
    double min, max;
    double lo[N_PCT_PRESETS], hi[N_PCT_PRESETS];
    double median, mad_sigma;
    double clip_rms;          /* findrms()-style iterative 3-sigma clipped rms */
    long long nvalid;
} SliceStats;

typedef struct {
    long slice;
    float *data;   /* NULL = free slot */
    SliceStats st;
} CacheEntry;

typedef struct {
    long width, height;
    long nslices;
    int naxis;
    int cube_axis;          /* 0-based FITS axis stepped by the channel control; -1 if none */
    int image_hdu;
    int bitpix;
    char filepath[PATH_MAX];
    char *header_text;
    char bunit[64];
    double bmaj_arcsec, bmin_arcsec, bpa_deg;
    bool has_wcs, is_sin_proj, is_galactic;
    double crval1, crval2; /* deg */
    double crpix1, crpix2; /* 1-based FITS pixel */
    double cd11, cd12, cd21, cd22; /* deg/pixel */
    bool has_spec;
    char spec_ctype[FLEN_VALUE];
    char spec_cunit[FLEN_VALUE];
    double spec_crval, spec_cdelt, spec_crpix, restfreq;
    /* RGB cube (3 planes = red, green, blue) */
    bool is_rgb;
    char rgb_unit[3][64];
    char rgb_name[3][160];
    double rgb_bmaj[3], rgb_bmin[3], rgb_bpa[3];   /* arcsec, arcsec, deg */
} FITSImage;

typedef struct AppState AppState;
typedef struct SpecJob SpecJob;
struct HipsWin;
struct RgbWin;
struct ProfWin;
struct RegDlg;
struct LineWin;

typedef struct {
    bool quit;
    bool primary;
    int slot;              /* frame slot */
    int gen;
    int keep_radius;
    guint64 seq;
    long slice;
    int hdu, naxis, cube_axis;
    long width, height;
    char path[PATH_MAX];
} SliceRequest;

typedef struct {
    AppState *app;
    int slot;
    int gen;
    bool primary;
    long slice;
    float *data;           /* NULL: skipped or failed */
    SliceStats st;
    char err[160];
} SliceResult;

typedef struct {
    const float *data;
    double zoom, pan_x, pan_y, vmin, vmax;
    int w, h, sf;
    guint lut_gen;
    const float *rd[3];          /* RGB frames: planes and their mapping */
    double rlo[3], rhi[3];
    int rst[3];
} RenderKey;

typedef struct {
    double vmin, vmax;
    guint interval;
    int stretch;
    bool range_init, visual_override, on;
} RgbChan;

typedef struct {
    float *xy;   /* x1,y1,x2,y2 per segment, in the *displaying* frame's pixel coords */
    size_t n, cap;
} SegBuf;

/* Publication export options */
enum { XO_PDF = 0, XO_PNG = 1 };
enum { XC_CBAR = 0, XC_BEAM, XC_REGIONS, XC_LABELS, XC_CONTOURS, XC_GRID, XC_CHANNEL, N_XCHECKS };
typedef struct {
    int format, font_family;
    double width_cm, dpi, font_pt;
    bool checks[N_XCHECKS];
    char title[256];
} ExportOpts;

typedef struct {
    bool valid;
    int src_slot, src_gen, tgt_gen;
    long src_slice;
    const float *src_data;
    double sigma;
    guint levels_gen;
    long step, x0, x1, y0, y1;          /* region in source pixels */
    int nlev;
    double levels[MAX_CONTOUR_LEVELS];  /* absolute data values */
    SegBuf seg[MAX_CONTOUR_LEVELS];
    GPtrArray *lines[MAX_CONTOUR_LEVELS];  /* joined polylines, built on demand for dashed styles */
} ContourCache;

typedef struct {
    AppState *app;
    int slot;
    bool in_use;
    GtkWidget *area;

    FITSImage img;

    /* Plane cache / async loading (main-thread owned) */
    CacheEntry *cache;
    int cache_cap;
    int prefetch_radius;
    guint8 *pending;
    int file_gen;
    long want_slice;
    long shown_slice;
    const float *data;          /* currently displayed plane (owned by cache) */
    const SliceStats *stats;
    gint atomic_gen;            /* shared with worker */
    gint atomic_want;

    /* Display: range, colormap, stretch (shared between frames when matched) */
    int cmap, stretch;
    bool inv;
    uint32_t lut[LUT_SIZE];
    guint lut_gen;
    guint interval;
    double vmin, vmax;
    bool range_initialized;
    bool visual_range_override;

    /* Viewport render cache */
    cairo_surface_t *view_surface;
    int vs_w, vs_h;
    long *col_idx;
    RenderKey render_key;

    /* Viewport */
    double view_zoom, view_pan_x, view_pan_y;

    /* RGB frames: display settings of each channel (the active one lives in the fields above) */
    RgbChan rgb[3];

    /* Regions */
    DS9Region *regions;
    int num_regions, cap_regions, selected_region;
    bool batch_regions;

    /* Contours */
    bool cont_on;
    int cont_src;               /* frame slot providing the contour data; -1 = this frame */
    char cont_levels_str[256];
    double cont_levels[MAX_CONTOUR_LEVELS];   /* in units of sigma */
    int cont_nlev;
    guint cont_levels_gen;
    double cont_sigma_user;     /* <= 0: automatic (clipped rms of the source plane) */
    LineStyle cont_style;       /* colour, width, dash of the contours */
    bool cont_neg_dash;         /* negative levels drawn with a different dash */
    ContourCache cc;
} Frame;

struct AppState {
    GtkApplication *gtk_app;
    GtkWidget *window;
    GtkWidget *frames_grid;
    GtkWidget *colorbar;

    /* toolbar & frame bar */
    GtkWidget *mode_btns[N_MODES];
    GtkWidget *zoom_label;
    GtkWidget *frame_btn_box;
    GtkWidget *tile_btn, *blink_btn, *lock_check, *match_scale_check, *match_cmap_check;
    guint blink_source;

    /* status bar */
    GtkWidget *st_pixel, *st_value, *st_sky, *st_hint;

    /* cube bar */
    GtkWidget *cube_bar;
    GtkAdjustment *slice_adj;
    GtkWidget *slice_total_label;
    GtkWidget *spec_label;
    GtkWidget *play_btn;
    guint play_source;

    /* sidebar: display */
    GtkWidget *cmap_dd, *stretch_dd, *interval_dd;
    GtkWidget *invert_check, *beam_check;
    GtkWidget *min_entry, *max_entry;

    /* sidebar: contours */
    GtkWidget *cont_check, *cont_src_dd, *cont_levels_entry, *cont_sigma_entry;
    GtkWidget *cont_color_btn, *cont_width_spin, *cont_dash_dd, *cont_negdash_check, *cont_file_label;
    GtkWidget *reg_color_btn, *reg_width_spin, *reg_dash_dd;
    LineStyle reg_new_style;     /* style for newly drawn regions */
    GtkWidget *cont_sigma_label;
    GtkStringList *cont_src_model;

    /* sidebar: image info */
    GtkWidget *inf_file, *inf_size, *inf_unit, *inf_beam, *inf_pix, *inf_ppb, *inf_rms;

    /* sidebar: regions */
    GtkWidget *bg_sub_check;
    GtkWidget *cal_spin;
    GtkWidget *reg_listbox;
    GtkWidget *reg_foot;
    gulong reg_sel_handler;
    double cal_frac;

    /* Frames */
    Frame frames[MAX_FRAMES];
    int order[MAX_FRAMES];
    int nframes;
    Frame *cur;
    Frame *hover;
    double mouse_x, mouse_y;
    bool tile, lock_wcs, ui_syncing;
    bool match_scale, match_cmap;   /* share stretch+limits / colormap+invert between frames */
    int fallback_w, fallback_h;
    int gen_counter;

    /* cross-frame cursor */
    bool cross_valid;
    double cross_ra, cross_dec;   /* ICRS degrees */

    /* worker */
    guint64 req_seq;
    GAsyncQueue *req_queue;
    GThread *worker;

    /* Colour mapping (global) */
    guint lut_gen;               /* generation counter for frame LUTs */

    /* Selected-region details, statistics table, spectra */
    GtkWidget *rd_title, *rd_centre, *rd_centre_deg, *rd_size, *rd_area, *rd_npix, *rd_flux;
    GtkWidget *rd_range, *rd_mean, *rd_median, *rd_std, *rd_var, *spec_btn;
    GtkWidget *stats_win, *stats_grid, *stats_note;
    GList *spec_jobs;
    struct HipsWin *hips;          /* HiPS cutout window (NULL if closed) */
    struct RgbWin *rgb_win;        /* RGB composition window */
    struct ProfWin *prof;          /* radial profile window */
    struct RegDlg *regdlg;         /* region centre/size dialog */
    struct LineWin *lprof;         /* profile along a line region */
    int move_end;                  /* dragging a line end (0/1) or the whole region (-1) */
    bool lp_mark;                  /* hovered position of the line profile, shown on the image */
    double lp_mx, lp_my;
    int regdlg_cs, regdlg_fmt, regdlg_unit;   /* last choices in that dialog */
    GtkWidget *ann_row, *ann_in_spin, *ann_out_spin, *ann_n_spin, *ann_unit, *prof_btn;
    int ann_new_n;                 /* rings of newly drawn annuli */
    bool force_rgb;                /* next open: treat a 3-plane cube as RGB */
    GtkWidget *rgb_row, *rgb_btn[3], *rgb_show_check, *rgb_name_label;

    /* Figure export */
    ExportOpts xo;
    bool xo_init;
    GtkWidget *xo_win, *xo_fmt, *xo_width, *xo_dpi, *xo_font, *xo_fsize, *xo_title;
    GtkWidget *xo_checks[N_XCHECKS];

    /* Interaction (one gesture at a time, always on app->cur) */
    bool is_panning;
    double pan_start_x, pan_start_y, pan_orig_x, pan_orig_y;
    bool is_scaling;
    double scale_start_x, scale_start_y, scale_orig_min, scale_orig_max;
    double zoom_sens, contrast_sens;       /* mouse sensitivity multipliers (1 = default) */
    double pinch_zoom0;                    /* zoom at the start of a trackpad pinch */
    GtkWidget *zoom_sens_scale, *contrast_sens_scale;
    bool is_moving, move_dirty;
    double move_last_x, move_last_y;
    DrawMode draw_mode;
    bool is_drawing;
    double draw_x0, draw_y0, draw_x1, draw_y1;
    double *temp_poly_x, *temp_poly_y;
    int temp_poly_n, temp_poly_cap;
};

/* ---- types and constants shared between modules ---- */

/* colormap.c */
typedef struct { const char *name; const uint32_t *stops; int n; } Colormap;
#define N_COLORMAPS kNumColormaps
enum { STRETCH_LINEAR = 0, STRETCH_SQRT, STRETCH_ASINH, STRETCH_LOG, STRETCH_SQUARED };

/* rgb.c */
#define RGB_RAMP 1024
typedef struct {
    const float *d[3];
    double lo[3], hi[3], k[3];
    int st[3];
    uint8_t ramp[3][RGB_RAMP];
} RgbPrep;

/* regions.c */
typedef struct {
    long n;
    double mean, std, var, median, min, max;
} PixStats;

/* coords.c */
enum { CS_ICRS = 0, CS_FK5, CS_FK4, CS_GAL, CS_IMAGE, N_CS };

/* style.c */
#define REG_DEFAULT_WIDTH  1.5     /* screen px; selected regions get +1 */
#define CONT_DEFAULT_WIDTH 1.0

/* panel.c */
#define N_REG_COLS 6
typedef struct { const char *title; int width; float xalign; } RegCol;

/* plot.c */
#define PLOT_MAX_TICKS 64
typedef struct {
    cairo_t *cr;
    PangoLayout *L;
    bool print;                       /* white page, black ink, sizes in points */
    double fs, fr, fg, fb;            /* font size; foreground colour */
    double xmin, xmax, xstep;
    bool logy;
    double Y0, Y1, ystep;             /* y axis range (log10 units if logy) */
    double yt[PLOT_MAX_TICKS];
    int nyt;
    double px0, py0, pw, ph;          /* plot box */
    double tick, pad, ylw, lab_h;
    const char *xlab, *ylab, *title;  /* axis titles (markup) and figure title (print only) */
} Plot;
/* Figure file: 12 × 8 cm, PDF (vector) or PNG (300 dpi). draw() paints the plot with print = true. */
typedef void (*PlotDrawFn)(cairo_t *cr, void *data, double W, double H);
/* Save dialog for a plot window. The file name decides the format: .csv → write_csv,
 * .png → PNG, anything else → PDF (".pdf" is added when missing). */
typedef bool (*PlotCsvFn)(void *data, const char *path);

/* win_spectrum.c */
typedef struct {
    bool ok;
    long npix;
    double mean, median, std, minv, maxv, flux, err_stat, err_cal, sigma, bgmean, nbeams;
} SpecPoint;
struct SpecJob {
    AppState *app;
    int slot, gen;
    char path[PATH_MAX];
    FITSImage img;               /* copy; header_text not owned */
    DS9Region reg;               /* copy; polygon arrays owned */
    DS9Region *bkg;
    int nbkg;
    bool bg_sub;
    double ppb, to_mjy, cal_frac, ysc;
    char yunit[64];
    long nchan;
    SpecPoint *pts;
    gint done, failed, cancel;
    char err[200];
    char noise_src[64];
    GThread *thread;
    int kind;
    int xmodes[3], nxmodes;
    double fscale;               /* Hz → display unit for frequency axes */
    const char *funit;
    /* UI */
    GtkWidget *win, *area, *q_dd, *x_dd, *err_check, *info, *status;
    guint timer;
    long hover;
    double pl_x0, pl_w, pl_xmin, pl_xmax;  /* last screen plot mapping (for hover) */
};

/* hips.c */
#define HIPS_SHOW_MAX   400      /* rows shown in the survey list */
typedef struct {
    char *id, *title, *regime, *formats, *frame, *urls;   /* urls: '\n'-separated, mirrors after the first */
    int order;
    bool builtin;
} HipsEntry;
typedef struct {
    char *custom_url;          /* NULL: default sources */
    gint cancel, done;
    GThread *thread;
    GPtrArray *list;           /* result */
    char *raw;                 /* text saved to the cache */
    char msg[512];
} HipsListJob;
typedef struct {
    gint cancel, done, ok;
    gint tiles_total, tiles_done, tiles_missing, tiles_failed;
    gint phase;                       /* 0 properties, 1 geometry, 2 tiles, 3 writing */
    GThread *thread;
    char **urls;                      /* candidate service URLs (mirrors) */
    char *id, *title;
    int fmt_pref;                     /* 0 auto, 1 FITS, 2 PNG/JPEG grey, 3 PNG/JPEG colour */
    bool rgb;                         /* colour tiles → RGB cube */
    double bmaj, bmin, bpa;           /* arcsec; bmaj <= 0: none */
    char unit[64];
    FITSImage out;                    /* output grid (WCS only) */
    char out_path[PATH_MAX];
    /* filled by the thread */
    char base[1024], ext[8], tile_unit[72], frame[16];
    int order, tile_w;
    char err[PATH_MAX + 1600];
    char info[512];
} HipsJob;

/* win_hips.c */
struct HipsWin {
    AppState *app;
    GtkWidget *win, *search, *regime, *listbox, *list_status, *url, *area, *fmt, *beam, *unit;
    GtkWidget *grid_info, *tile_check, *progress, *status, *go_btn, *refresh_btn, *list_url;
    GPtrArray *entries;
    HipsEntry *sel;
    HipsListJob *lj;
    HipsJob *job;
    int src_slot, src_gen;
    guint timer;
    bool list_is_fallback;
};

/* win_rgb.c */
typedef struct RgbWin {
    AppState *app;
    GtkWidget *win, *dd[3], *ref_dd, *status;
    int map[MAX_FRAMES + 1];          /* dropdown index -> frame slot (index 0 = none) */
    int nmap;
} RgbWin;

/* win_profile.c */
typedef struct {
    double r0, r1;          /* ring radii (pixels) */
    long n;                 /* finite pixels in the ring */
    double nind;            /* independent samples: max(1, n / pixels-per-beam) */
    double mean, std, median, min, max;
} ProfBin;
typedef struct ProfWin {
    AppState *app;
    GtkWidget *win, *area, *q_dd, *err_check, *logy_check, *info, *status;
    ProfBin bins[MAX_ANN_RADII];
    int nb;
    bool have;
    char reg_name[64], file[PATH_MAX], unit[64], xunit[8], centre[96], chan[160];
    double ysc, xsc;        /* raw → display units (y), px → arcsec or px (x) */
    long npix_region;
    int hover;
    double pl_x0, pl_w, pl_xmin, pl_xmax;
} ProfWin;

/* win_lineprof.c */
typedef struct LineWin {
    AppState *app;
    GtkWidget *win, *area, *width_spin, *acc_dd, *interp_dd, *pts_check, *info, *status;
    int n;                         /* samples */
    double *d, *x, *y, *v;         /* distance (px), position (0-based px), value (raw) */
    int *cnt;                      /* finite samples across the width */
    int nnan;
    bool have;
    double len_px, step_px;
    char reg_name[64], file[PATH_MAX], unit[64], xunit[12], chan[160];
    double ysc, xsc;               /* raw → display; px → display distance */
    int hover;
    double pl_x0, pl_w, pl_xmin, pl_xmax;
} LineWin;

/* dlg_region.c */
typedef struct RegDlg {
    AppState *app;
    GtkWidget *win, *name_e, *role_dd, *sys_dd, *fmt_dd, *c1_l, *c2_l, *c1_e, *c2_e;
    GtkWidget *unit_dd, *s1_l, *s2_l, *s1_e, *s2_e, *ang_l, *ang_e, *n_l, *n_spin, *note, *status, *apply_btn;
    int slot, idx;              /* region being edited */
    char rname[64];
    double sig[8];              /* geometry signature when the fields were filled */
    bool loading;
} RegDlg;

/* ---- module interfaces ---- */
#include "util.h"
#include "wcs.h"
#include "fits.h"
#include "stats.h"
#include "loader.h"
#include "colormap.h"
#include "render.h"
#include "rgb.h"
#include "regions.h"
#include "regfile.h"
#include "coords.h"
#include "contours.h"
#include "style.h"
#include "canvas.h"
#include "panel.h"
#include "frames.h"
#include "callbacks.h"
#include "layout.h"
#include "export.h"
#include "plot.h"
#include "win_spectrum.h"
#include "hips.h"
#include "win_hips.h"
#include "settings.h"
#include "win_rgb.h"
#include "win_profile.h"
#include "win_lineprof.h"
#include "dlg_region.h"

/* ---- small inline helpers used by several modules ---- */

/* rgb.c */
/* Colour of one pixel from its three values; *valid = false if all are NaN/off */
static inline uint32_t rgb_color(const RgbPrep *p, const double v[3], bool *valid) {
    uint32_t out = 0;
    bool any = false;
    for (int c = 0; c < 3; c++) {
        if (!p->d[c] || !isfinite(v[c])) continue;
        any = true;
        double t = (v[c] - p->lo[c]) * p->k[c];
        int li = t <= 0.0 ? 0 : (t >= RGB_RAMP - 1 ? RGB_RAMP - 1 : (int)t);
        out |= (uint32_t)p->ramp[c][li] << (16 - 8 * c);
    }
    *valid = any;
    return 0xFF000000u | out;
}
