/* rgb.c — RGB frames: three planes combined into one colour image. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * RGB frames: a 3-plane cube (red, green, blue) flagged with BRWRGB = T (EMARGB = T in files from EMAviewer).
 * The shown plane is the "active" channel: limits, stretch, statistics,
 * contours and regions work on it; the image combines all three planes.
 * ------------------------------------------------------------------------- */

static void rgb_init_range(Frame *f, int c, const SliceStats *st) {
    RgbChan *ch = &f->rgb[c];
    if (ch->range_init || !st || !st->valid) return;
    double lo, hi;
    if (ch->interval < N_PCT_PRESETS) { lo = st->lo[ch->interval]; hi = st->hi[ch->interval]; }
    else { lo = st->min; hi = st->max; }
    if (!(hi > lo)) hi = lo + fmax(fabs(lo) * 1e-6, 1e-20);
    ch->vmin = lo;
    ch->vmax = hi;
    ch->range_init = true;
}

/* Make channel `to` the active one: save the frame's display fields of the
 * previous channel, load those of the new one (also unit and beam). */
void rgb_switch(Frame *f, long to) {
    if (!f->img.is_rgb || to < 0 || to > 2) return;
    long from = f->data ? f->shown_slice : -1;
    if (from == to) return;
    if (from >= 0 && from <= 2) {
        RgbChan *o = &f->rgb[from];
        o->vmin = f->vmin; o->vmax = f->vmax;
        o->interval = f->interval; o->stretch = f->stretch;
        o->range_init = f->range_initialized;
        o->visual_override = f->visual_range_override;
    }
    RgbChan *n = &f->rgb[to];
    f->vmin = n->vmin; f->vmax = n->vmax;
    f->interval = n->interval; f->stretch = n->stretch;
    f->range_initialized = n->range_init;
    f->visual_range_override = n->visual_override;
    snprintf(f->img.bunit, sizeof(f->img.bunit), "%s", f->img.rgb_unit[to]);
    f->img.bmaj_arcsec = f->img.rgb_bmaj[to];
    f->img.bmin_arcsec = f->img.rgb_bmin[to];
    f->img.bpa_deg = f->img.rgb_bpa[to];
    frame_rebuild_lut(f);
}

/* Collect the three planes and their display mapping. Returns false while a
 * visible channel's plane is still loading (it is requested). */
bool rgb_prepare(Frame *f, RgbPrep *p) {
    bool ready = true;
    memset(p, 0, sizeof(*p));
    for (int c = 0; c < 3; c++) {
        if (!f->rgb[c].on) continue;
        CacheEntry *e = cache_find(f, c);
        if (!e) {
            if (f->pending && !f->pending[c]) push_request(f, c, false);
            ready = false;
            continue;
        }
        double lo, hi;
        int st;
        if (c == f->shown_slice) { lo = f->vmin; hi = f->vmax; st = f->stretch; }
        else {
            rgb_init_range(f, c, &e->st);
            lo = f->rgb[c].vmin; hi = f->rgb[c].vmax; st = f->rgb[c].stretch;
        }
        if (!(hi > lo)) hi = lo + 1e-20;
        p->d[c] = e->data;
        p->lo[c] = lo; p->hi[c] = hi; p->st[c] = st;
        p->k[c] = (RGB_RAMP - 1) / (hi - lo);
        for (int i = 0; i < RGB_RAMP; i++)
            p->ramp[c][i] = (uint8_t)lround(255.0 * fmin(1.0, fmax(0.0, apply_stretch(st, (double)i / (RGB_RAMP - 1)))));
    }
    return ready;
}

/* Colour of one pixel from its three values; *valid = false if all are NaN/off */

const char *const kRgbNames[3] = {"Red", "Green", "Blue"};

