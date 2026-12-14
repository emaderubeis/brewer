/* loader.c — Background plane loader, per-frame plane cache and display range. */
#include "brewer.h"

static gboolean on_slice_result(gpointer data);

/* -------------------------------------------------------------------------
 * Background plane loader (one worker, one persistent CFITSIO handle per frame)
 * ------------------------------------------------------------------------- */

gint cmp_requests(gconstpointer a, gconstpointer b, gpointer ud) {
    (void)ud;
    const SliceRequest *ra = a, *rb = b;
    if (ra->quit != rb->quit) return ra->quit ? -1 : 1;
    if (ra->primary != rb->primary) return ra->primary ? -1 : 1;
    if (ra->primary) return (ra->seq < rb->seq) - (ra->seq > rb->seq); /* newest first */
    return (ra->seq > rb->seq) - (ra->seq < rb->seq);                  /* oldest first */
}

gpointer slice_worker_main(gpointer user_data) {
    AppState *app = user_data;
    fitsfile *fptr[MAX_FRAMES] = {0};
    int open_gen[MAX_FRAMES];
    for (int i = 0; i < MAX_FRAMES; i++) open_gen[i] = -1;

    for (;;) {
        SliceRequest *req = g_async_queue_pop(app->req_queue);
        if (req->quit) { g_free(req); break; }
        Frame *f = &app->frames[req->slot];
        if (req->gen != g_atomic_int_get(&f->atomic_gen)) { g_free(req); continue; }

        long want = g_atomic_int_get(&f->atomic_want);
        SliceResult *res = g_new0(SliceResult, 1);
        res->app = app;
        res->slot = req->slot;
        res->gen = req->gen;
        res->primary = req->primary;
        res->slice = req->slice;
        res->stokes = req->stokes;

        bool stale = req->primary ? (req->slice != want)
                                  : (labs(req->slice - want) > 2L * req->keep_radius + 1);
        if (req->stokes != g_atomic_int_get(&f->atomic_stokes)) stale = true;
        if (!stale) {
            int status = 0;
            float *buf = NULL;
            size_t npix = (size_t)req->width * (size_t)req->height;
            int s = req->slot;

            g_mutex_lock(&g_fits_lock);
            if (open_gen[s] != req->gen) {
                if (fptr[s]) { int s2 = 0; fits_close_file(fptr[s], &s2); fptr[s] = NULL; }
                open_gen[s] = -1;
                if (fits_open_file(&fptr[s], req->path, READONLY, &status) == 0 &&
                    fits_movabs_hdu(fptr[s], req->hdu, NULL, &status) == 0) {
                    open_gen[s] = req->gen;
                } else if (fptr[s]) {
                    int s2 = 0; fits_close_file(fptr[s], &s2); fptr[s] = NULL;
                }
            }
            if (!status && fptr[s]) {
                buf = malloc(npix * sizeof(float));
                if (!buf) {
                    snprintf(res->err, sizeof(res->err),
                             "Out of memory allocating a %ld x %ld plane.", req->width, req->height);
                } else {
                    long fpixel[MAX_NAXIS];
                    for (int i = 0; i < MAX_NAXIS; i++) fpixel[i] = 1;
                    if (req->cube_axis >= 0) fpixel[req->cube_axis] = req->slice + 1;
                    if (req->stokes_axis >= 0 && req->stokes_axis != req->cube_axis) fpixel[req->stokes_axis] = req->stokes + 1;
                    float nulval = NAN;
                    int anynul = 0;
                    if (fits_read_pix(fptr[s], TFLOAT, fpixel, (LONGLONG)npix, &nulval, buf, &anynul, &status)) {
                        free(buf);
                        buf = NULL;
                    }
                }
            }
            if (status) {
                char tmp[FLEN_STATUS];
                fits_get_errstatus(status, tmp);
                snprintf(res->err, sizeof(res->err), "%s", tmp);
            }
            g_mutex_unlock(&g_fits_lock);

            if (buf) {
                compute_stats(buf, npix, &res->st);
                res->data = buf;
            }
        }
        g_free(req);
        g_idle_add(on_slice_result, res);
    }

    g_mutex_lock(&g_fits_lock);
    for (int i = 0; i < MAX_FRAMES; i++) {
        if (fptr[i]) { int s2 = 0; fits_close_file(fptr[i], &s2); }
    }
    g_mutex_unlock(&g_fits_lock);
    return NULL;
}

/* ---- per-frame plane cache (main thread only) ---- */
CacheEntry *cache_find(Frame *f, long slice) {
    for (int i = 0; i < f->cache_cap; i++)
        if (f->cache[i].data && f->cache[i].slice == slice && f->cache[i].stokes == f->stokes) return &f->cache[i];
    return NULL;
}

static void cache_insert(Frame *f, long slice, float *data, const SliceStats *st) {
    if (cache_find(f, slice)) { free(data); return; }
    CacheEntry *slot = NULL;
    for (int i = 0; i < f->cache_cap && !slot; i++)
        if (!f->cache[i].data) slot = &f->cache[i];
    if (!slot) {
        /* Evict a plane of another Stokes parameter, else the plane farthest from the requested
         * one (never the shown or the wanted one) */
        long best_d = -1;
        for (int i = 0; i < f->cache_cap; i++) {
            CacheEntry *e = &f->cache[i];
            if (e->data == f->data) continue;
            if (e->stokes != f->stokes) { best_d = LONG_MAX; slot = e; break; }
            if (e->slice == f->shown_slice || e->slice == f->want_slice) continue;
            long d = labs(e->slice - f->want_slice);
            if (d > best_d) { best_d = d; slot = e; }
        }
        if (!slot || (slice != f->want_slice && best_d < labs(slice - f->want_slice))) {
            free(data);
            return;
        }
        free(slot->data);
    }
    slot->slice = slice;
    slot->data = data;
    slot->st = *st;
    slot->stokes = f->stokes;
}

void cache_clear(Frame *f) {
    for (int i = 0; i < f->cache_cap; i++) free(f->cache[i].data);
    free(f->cache);
    f->cache = NULL;
    f->cache_cap = 0;
}

void push_request(Frame *f, long slice, bool primary) {
    AppState *app = f->app;
    SliceRequest *r = g_new0(SliceRequest, 1);
    r->primary = primary;
    r->slot = f->slot;
    r->gen = f->file_gen;
    r->keep_radius = f->prefetch_radius;
    r->seq = ++app->req_seq;
    r->slice = slice;
    r->hdu = f->img.image_hdu;
    r->naxis = f->img.naxis;
    r->cube_axis = f->img.cube_axis;
    r->stokes_axis = f->img.stokes_axis;
    r->stokes = f->stokes;
    r->width = f->img.width;
    r->height = f->img.height;
    snprintf(r->path, sizeof(r->path), "%s", f->img.filepath);
    f->pending[slice] = 1;
    g_async_queue_push_sorted(app->req_queue, r, cmp_requests, NULL);
}

static void prefetch_around(Frame *f, long center) {
    long n = f->img.nslices;
    int R = f->prefetch_radius;
    bool playing = f->app->play_source != 0 && f == f->app->cur;
    for (int d = 1; d <= R; d++) {
        long cand[2] = {center + d, center - d};
        for (int k = 0; k < 2; k++) {
            long s = cand[k];
            if (playing) {
                if (k == 1) continue;        /* only look ahead while playing */
                s = s % n;
            }
            if (s < 0 || s >= n || s == center) continue;
            if (!f->pending[s] && !cache_find(f, s)) push_request(f, s, false);
        }
    }
}

/* ---- display range ---- */
/* Match scale: copy the display limits of `src` to every other frame */
void match_range_from(Frame *src) {
    AppState *app = src->app;
    if (!app->match_scale || !src->range_initialized || src->img.is_rgb) return;
    for (int i = 0; i < app->nframes; i++) {
        Frame *g = &app->frames[app->order[i]];
        if (g == src || !g->in_use || g->img.is_rgb) continue;
        g->vmin = src->vmin;
        g->vmax = src->vmax;
        g->range_initialized = true;
        g->visual_range_override = false;
        g->interval = IV_CUSTOM;          /* fixed: follows the source frame, not its own data */
        gtk_widget_queue_draw(g->area);
    }
}

void apply_interval(Frame *f) {
    if (!f->stats) return;
    const SliceStats *st = f->stats;
    guint iv = f->interval;
    double lo, hi;
    if (iv < N_PCT_PRESETS) { lo = st->lo[iv]; hi = st->hi[iv]; }
    else if (iv == IV_MINMAX) { lo = st->min; hi = st->max; }
    else if (!f->range_initialized) { lo = st->min; hi = st->max; }   /* = IV_DEFAULT */
    else return; /* Custom: keep the user's range across channels */
    if (!(hi > lo)) hi = lo + fmax(fabs(lo) * 1e-6, 1e-20);
    f->vmin = lo;
    f->vmax = hi;
    f->range_initialized = true;
    AppState *app = f->app;
    if (app->match_scale && !f->img.is_rgb) {
        if (f == app->cur) match_range_from(f);
        else if (app->cur && app->cur->data && app->cur->range_initialized && !app->cur->img.is_rgb) {
            f->vmin = app->cur->vmin;                 /* newly shown frame joins the matched range */
            f->vmax = app->cur->vmax;
            f->interval = IV_CUSTOM;
        }
    }
    sync_range_entries(f);
}

void update_cube_labels(Frame *f) {
    AppState *app = f->app;
    if (f == app->cur && f->img.is_rgb) { rgb_ui_sync(app); return; }
    if (f != app->cur || f->img.nslices <= 1) return;
    char buf[160];
    snprintf(buf, sizeof(buf), "/ %ld", f->img.nslices);
    gtk_label_set_text(GTK_LABEL(app->slice_total_label), buf);
    long s = f->want_slice >= 0 ? f->want_slice : 0;
    format_spectral(&f->img, s, buf, sizeof(buf));
    gtk_label_set_text(GTK_LABEL(app->spec_label), buf);
}

static Frame *first_other_loaded(AppState *app, Frame *f) {
    if (app->cur != f && app->cur && app->cur->data) return app->cur;
    for (int i = 0; i < app->nframes; i++) {
        Frame *g = &app->frames[app->order[i]];
        if (g != f && g->data) return g;
    }
    return NULL;
}

static void show_slice(Frame *f, long slice) {
    AppState *app = f->app;
    CacheEntry *e = cache_find(f, slice);
    if (!e) return;
    bool first = (f->data == NULL);
    rgb_switch(f, slice);
    beam_select(f, slice);
    f->data = e->data;
    f->stats = &e->st;
    f->shown_slice = slice;
    apply_interval(f);
    update_cube_labels(f);
    recalc_fluxes(f);
    if (f == app->cur && f->img.beam_tab) update_beam_info(app);

    if (first && app->lock_wcs) {
        Frame *ref = first_other_loaded(app, f);
        if (ref) sync_frame_from(f, ref);
    }
    if (first && f->restore_view) session_apply_view(f);
    gtk_widget_queue_draw(f->area);
    if (f == app->cur) gtk_widget_queue_draw(app->colorbar);
    /* frames drawing contours of this one must refresh */
    for (int i = 0; i < app->nframes; i++) {
        Frame *g = &app->frames[app->order[i]];
        if (g != f && g->cont_on && g->cont_src == f->slot) gtk_widget_queue_draw(g->area);
    }
    update_contour_label(app);
    update_status(app);
    spec_frame_changed(f);
    prefetch_around(f, slice);
}

static void ensure_want_requested(Frame *f) {
    long w = f->want_slice;
    if (w < 0 || w >= f->img.nslices || w == f->shown_slice) return;
    if (!f->pending[w] && !cache_find(f, w)) push_request(f, w, true);
}

static gboolean on_slice_result(gpointer data) {
    SliceResult *res = data;
    AppState *app = res->app;
    Frame *f = &app->frames[res->slot];
    if (!f->in_use || res->gen != f->file_gen || !f->pending || res->stokes != f->stokes) {
        free(res->data);                 /* another file, or another Stokes parameter */
        g_free(res);
        return G_SOURCE_REMOVE;
    }
    if (res->slice >= 0 && res->slice < f->img.nslices) f->pending[res->slice] = 0;

    if (res->data) {
        cache_insert(f, res->slice, res->data, &res->st);
        if (res->slice == f->want_slice) show_slice(f, res->slice);
    } else if (res->err[0] && res->primary && res->slice == f->want_slice) {
        if (f == app->cur) set_playing(app, false);
        f->want_slice = f->shown_slice;
        g_atomic_int_set(&f->atomic_want, (gint)f->want_slice);
        show_alert(GTK_WINDOW(app->window), "Unable to read FITS data", res->err);
    }
    ensure_want_requested(f);
    gtk_widget_queue_draw(f->area);
    g_free(res);
    return G_SOURCE_REMOVE;
}

/* Show Stokes plane s (index along the Stokes axis) of the current channel */
void frame_set_stokes(Frame *f, int s) {
    if (!f->pending || f->img.stokes_axis < 0 || f->img.stokes_axis == f->img.cube_axis) return;
    s = CLAMP(s, 0, f->img.nstokes - 1);
    if (s == f->stokes) return;
    f->stokes = s;
    g_atomic_int_set(&f->atomic_stokes, s);
    memset(f->pending, 0, (size_t)f->img.nslices);   /* requests in flight are for the other parameter */
    long w = f->want_slice >= 0 ? f->want_slice : 0;
    f->want_slice = -1;
    request_slice(f, w);                             /* the shown plane stays until the new one arrives */
}

const char *stokes_name(int code, char *buf, size_t n) {
    static const char *pos[] = {"I", "Q", "U", "V"};
    static const char *neg[] = {"RR", "LL", "RL", "LR", "XX", "YY", "XY", "YX"};
    if (code >= 1 && code <= 4) snprintf(buf, n, "%s", pos[code - 1]);
    else if (code <= -1 && code >= -8) snprintf(buf, n, "%s", neg[-code - 1]);
    else snprintf(buf, n, "Stokes %d", code);
    return buf;
}

void request_slice(Frame *f, long slice) {
    if (f->img.nslices <= 0 || !f->pending) return;
    if (slice < 0) slice = 0;
    if (slice >= f->img.nslices) slice = f->img.nslices - 1;
    f->want_slice = slice;
    g_atomic_int_set(&f->atomic_want, (gint)slice);
    update_cube_labels(f);
    if (cache_find(f, slice)) {
        show_slice(f, slice);
        return;
    }
    if (!f->pending[slice]) push_request(f, slice, true);
    gtk_widget_queue_draw(f->area);
}

