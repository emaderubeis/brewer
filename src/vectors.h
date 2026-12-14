/* vectors.h — Vector overlay from an angle map (e.g. polarization angles), with optional
 * lengths from a second map (polarized intensity, fractional polarization).
 * Convention as in CARTA and casaviewer: position angles in degrees, 0° = north, increasing
 * counter-clockwise (towards east), plus a rotation offset (CARTA "rotation offset",
 * casaviewer "Extra rotation"). */
#pragma once

enum { VU_AUTO = 0, VU_DEG, VU_RAD };

typedef struct {
    int unit;          /* VU_*: VU_AUTO = radians if BUNIT says rad, else degrees */
    double rot;        /* rotation offset (deg) added to every angle; 90 = B field from E-vectors */
    int step;          /* one vector every step pixels of the angle map */
    double length;     /* angle-map pixels (for the reference value with a length map) */
    double ref;        /* length-map value drawn with 'length' */
    double len_min;    /* hide where the length map is below this (NAN: no cut) */
    double sigma_cut;  /* hide where the displayed image is below this × σ (≤ 0: no cut) */
} VecParams;

typedef struct VecOverlay {
    bool on;
    FITSImage aimg, limg;      /* angle map, length map (limg.width = 0: none) */
    float *ang, *len;
    double len_auto_ref;       /* a round value near the 95th percentile of the length map */
    VecParams p;
    double ref_user;           /* ≤ 0: automatic */
    LineStyle style;
    float *seg;                /* cached endpoints (x0, y0, x1, y1) in displayed-image pixels */
    size_t nseg;
    bool dirty;
    const float *seg_data;     /* displayed plane the σ cut was computed on */
    char status[200];
} VecOverlay;

/* Endpoints of the vectors on the displayed image's pixel grid (x0, y0, x1, y1 per vector).
 * ddata/dsigma: displayed plane and σ for the image cut (may be NULL). Returns the count;
 * -1 with err when the two grids cannot be matched. */
long vectors_geometry(const FITSImage *aimg, const float *ang, const float *len, const FITSImage *disp,
                      const float *ddata, double dsigma, const VecParams *p, float **out, char *err, size_t n);
double nice_round(double v);                         /* 1, 2, 2.5, 5 × 10^n */

bool vectors_load_angles(Frame *f, const char *path, char *err, size_t n);
bool vectors_load_lengths(Frame *f, const char *path, char *err, size_t n);
void vectors_free(Frame *f);
void vectors_changed(Frame *f);                      /* settings changed: recompute and redraw */
const float *vectors_segments(Frame *f, size_t *n);  /* up to date for the shown plane */
/* Scale bar: length in displayed-image pixels for the reference value, and its label */
bool vectors_legend(Frame *f, double *len_px, char *label, size_t n);

void draw_vectors(cairo_t *cr, Frame *f, int W, int H);
void vectors_ui_sync(AppState *app);

void on_vec_toggled(GtkCheckButton *b, gpointer app);
void on_vec_open_clicked(GtkButton *b, gpointer app);
void on_vec_len_open_clicked(GtkButton *b, gpointer app);
void on_vec_clear_clicked(GtkButton *b, gpointer app);
void on_vec_len_clear_clicked(GtkButton *b, gpointer app);
void on_vec_param_changed(GtkWidget *w, gpointer app);
void on_vec_param_notify(GObject *o, GParamSpec *ps, gpointer app);
