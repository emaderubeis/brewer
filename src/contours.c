/* contours.c — Contours: levels, marching squares, .ctr/.lev files, drawing. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * Contours (levels in units of sigma)
 * ------------------------------------------------------------------------- */

/* Parse "-3, 3, 5 10;20" → sorted unique non-zero levels. Returns count. */
int parse_levels(const char *s, double *out, int max) {
    int n = 0;
    const char *p = s;
    while (*p && n < max) {
        while (*p && (isspace((unsigned char)*p) || *p == ',' || *p == ';')) p++;
        if (!*p) break;
        char *end = NULL;
        double v = g_ascii_strtod(p, &end);
        if (end == p) { p++; continue; }
        if (isfinite(v) && v != 0.0) out[n++] = v;
        p = end;
    }
    qsort(out, (size_t)n, sizeof(double), cmp_double);
    int u = 0;
    for (int i = 0; i < n; i++)
        if (u == 0 || out[i] != out[u - 1]) out[u++] = out[i];
    return u;
}

void format_levels(const double *lv, int n, char *buf, size_t len) {
    buf[0] = '\0';
    size_t pos = 0;
    for (int i = 0; i < n && pos + 2 < len; i++)
        pos += (size_t)snprintf(buf + pos, len - pos, "%s%g", i ? ", " : "", lv[i]);
}

Frame *contour_source(Frame *t) {
    if (t->cont_src < 0) return t;
    Frame *s = &t->app->frames[t->cont_src];
    return frame_loaded(s) ? s : NULL;
}

double contour_sigma(Frame *t, Frame *s) {
    if (t->cont_sigma_user > 0.0) return t->cont_sigma_user;
    return (s && s->stats) ? s->stats->clip_rms : 0.0;
}

static inline void seg_push(SegBuf *b, float x1, float y1, float x2, float y2) {
    if (b->n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 4096;
        float *nx = realloc(b->xy, nc * 4 * sizeof(float));
        if (!nx) return;
        b->xy = nx;
        b->cap = nc;
    }
    float *q = b->xy + b->n * 4;
    q[0] = x1; q[1] = y1; q[2] = x2; q[3] = y2;
    b->n++;
}

/* Marching squares on a regular sub-grid (stride `step`) of the source plane.
 * Output segments are in the displaying frame's pixel coords (cross-frame via ICRS). */
void march_level(const float *d, long w, long x0, long y0, long nx, long ny, long step,
                 double L, SegBuf *out, const FITSImage *src, const FITSImage *tgt) {
    out->n = 0;
    for (long j = 0; j + 1 < ny; j++) {
        long ya = y0 + j * step, yb = ya + step;
        const float *ra = d + (size_t)ya * w, *rb = d + (size_t)yb * w;
        for (long i = 0; i + 1 < nx; i++) {
            long xa = x0 + i * step, xb = xa + step;
            double v0 = ra[xa], v1 = ra[xb], v2 = rb[xb], v3 = rb[xa];
            if (isnan(v0) || isnan(v1) || isnan(v2) || isnan(v3)) continue;
            int c = (v0 > L) | ((v1 > L) << 1) | ((v2 > L) << 2) | ((v3 > L) << 3);
            if (c == 0 || c == 15) continue;

            /* edges: 0 bottom (v0-v1), 1 right (v1-v2), 2 top (v3-v2), 3 left (v0-v3) */
            int e[4];
            int ne = 0;
            switch (c) {
            case 1: case 14: e[0] = 3; e[1] = 0; ne = 2; break;
            case 2: case 13: e[0] = 0; e[1] = 1; ne = 2; break;
            case 3: case 12: e[0] = 3; e[1] = 1; ne = 2; break;
            case 4: case 11: e[0] = 1; e[1] = 2; ne = 2; break;
            case 6: case 9:  e[0] = 0; e[1] = 2; ne = 2; break;
            case 7: case 8:  e[0] = 3; e[1] = 2; ne = 2; break;
            case 5: case 10: {
                bool center_hi = 0.25 * (v0 + v1 + v2 + v3) > L;
                bool cut_c1_c3 = (c == 5) == center_hi; /* separate corners 1 and 3 */
                if (cut_c1_c3) { e[0] = 0; e[1] = 1; e[2] = 2; e[3] = 3; }
                else           { e[0] = 3; e[1] = 0; e[2] = 1; e[3] = 2; }
                ne = 4;
                break;
            }
            default: break;
            }
            for (int k = 0; k < ne; k += 2) {
                double px[2], py[2];
                for (int m = 0; m < 2; m++) {
                    switch (e[k + m]) {
                    case 0: px[m] = xa + (L - v0) / (v1 - v0) * step; py[m] = ya; break;
                    case 1: px[m] = xb; py[m] = ya + (L - v1) / (v2 - v1) * step; break;
                    case 2: px[m] = xa + (L - v3) / (v2 - v3) * step; py[m] = yb; break;
                    default: px[m] = xa; py[m] = ya + (L - v0) / (v3 - v0) * step; break;
                    }
                }
                if (tgt) {
                    double ra_, de_;
                    bool ok = true;
                    for (int m = 0; m < 2 && ok; m++)
                        ok = pix_to_icrs(src, px[m], py[m], &ra_, &de_) &&
                             icrs_to_pix(tgt, ra_, de_, &px[m], &py[m]);
                    if (!ok) continue;
                }
                seg_push(out, (float)px[0], (float)py[0], (float)px[1], (float)py[1]);
            }
        }
    }
}

/* Region of the source plane needed for the target's current view, and grid stride */
static bool contour_needed(Frame *t, Frame *s, long *x0, long *x1, long *y0, long *y1, long *step) {
    int W, H;
    frame_dims(t, &W, &H);
    double scale = view_scale(t);
    double sx[9] = {0, W * 0.5, (double)W, 0, (double)W, 0, W * 0.5, (double)W, W * 0.5};
    double sy[9] = {0, 0, 0, H * 0.5, H * 0.5, (double)H, (double)H, (double)H, H * 0.5};
    double mnx = INFINITY, mxx = -INFINITY, mny = INFINITY, mxy = -INFINITY;
    int good = 0;
    for (int k = 0; k < 9; k++) {
        double px, py;
        screen_to_image(t, sx[k], sy[k], &px, &py);
        if (s != t) {
            double ra, dec;
            if (!pix_to_icrs(&t->img, px, py, &ra, &dec) || !icrs_to_pix(&s->img, ra, dec, &px, &py)) continue;
        }
        mnx = fmin(mnx, px); mxx = fmax(mxx, px);
        mny = fmin(mny, py); mxy = fmax(mxy, py);
        good++;
    }
    if (good < 2) return false;

    double src_px_per_screen = 1.0 / scale;
    if (s != t) src_px_per_screen *= pixel_scale_arcsec(&t->img) / pixel_scale_arcsec(&s->img);
    /* at most ~one grid cell per screen pixel: contours stay screen-sharp, cost ~ viewport */
    long st = (long)ceil(src_px_per_screen - 0.25);
    if (st < 1) st = 1;

    double mx = 2.0 * st, my = 2.0 * st;
    long a0 = (long)floor(fmax(0, mnx - mx)), a1 = (long)ceil(fmin(s->img.width - 1, mxx + mx));
    long b0 = (long)floor(fmax(0, mny - my)), b1 = (long)ceil(fmin(s->img.height - 1, mxy + my));
    if (a1 - a0 < st || b1 - b0 < st) return false;
    a0 = (a0 / st) * st;
    b0 = (b0 / st) * st;
    *x0 = a0; *x1 = a1; *y0 = b0; *y1 = b1; *step = st;
    return true;
}

void contour_cache_free(ContourCache *cc) {
    for (int k = 0; k < MAX_CONTOUR_LEVELS; k++) {
        free(cc->seg[k].xy);
        cc->seg[k].xy = NULL;
        cc->seg[k].n = cc->seg[k].cap = 0;
        if (cc->lines[k]) { g_ptr_array_unref(cc->lines[k]); cc->lines[k] = NULL; }
    }
    cc->valid = false;
}

static ContourCache *contours_for(Frame *t) {
    Frame *s = contour_source(t);
    ContourCache *cc = &t->cc;
    if (!s || !s->data || t->cont_nlev == 0) return NULL;
    double sigma = contour_sigma(t, s);
    if (!(sigma > 0.0)) return NULL;
    if (s != t && (!s->img.has_wcs || !t->img.has_wcs)) return NULL;

    long x0, x1, y0, y1, step;
    if (!contour_needed(t, s, &x0, &x1, &y0, &y1, &step)) return NULL;

    bool hit = cc->valid && cc->src_slot == s->slot && cc->src_gen == s->file_gen &&
               cc->tgt_gen == t->file_gen && cc->src_data == s->data && cc->src_slice == s->shown_slice &&
               cc->sigma == sigma && cc->levels_gen == t->cont_levels_gen && cc->step == step &&
               cc->x0 <= x0 && cc->x1 >= x1 && cc->y0 <= y0 && cc->y1 >= y1;
    if (hit) return cc;

    /* recompute with a margin so small pans reuse the cache */
    long mxm = (x1 - x0) / 4, mym = (y1 - y0) / 4;
    x0 = (long)fmax(0, x0 - mxm); x1 = (long)fmin(s->img.width - 1, x1 + mxm);
    y0 = (long)fmax(0, y0 - mym); y1 = (long)fmin(s->img.height - 1, y1 + mym);
    x0 = (x0 / step) * step; y0 = (y0 / step) * step;
    long nx = (x1 - x0) / step + 1, ny = (y1 - y0) / step + 1;

    cc->nlev = t->cont_nlev;
    for (int k = 0; k < cc->nlev; k++) cc->levels[k] = t->cont_levels[k] * sigma;
    const FITSImage *tgt = (s == t) ? NULL : &t->img;
    const FITSImage *src = &s->img;
    const float *d = s->data;
    long w = s->img.width;

    for (int k = 0; k < MAX_CONTOUR_LEVELS; k++)
        if (cc->lines[k]) { g_ptr_array_unref(cc->lines[k]); cc->lines[k] = NULL; }
#pragma omp parallel for schedule(dynamic, 1)
    for (int k = 0; k < cc->nlev; k++)
        march_level(d, w, x0, y0, nx, ny, step, cc->levels[k], &cc->seg[k], src, tgt);

    cc->valid = true;
    cc->src_slot = s->slot;
    cc->src_gen = s->file_gen;
    cc->tgt_gen = t->file_gen;
    cc->src_data = s->data;
    cc->src_slice = s->shown_slice;
    cc->sigma = sigma;
    cc->levels_gen = t->cont_levels_gen;
    cc->step = step;
    cc->x0 = x0; cc->x1 = x1; cc->y0 = y0; cc->y1 = y1;
    return cc;
}

/* ---------------------------------------------------------- contour files */

/* Join marching-squares segments into polylines (shared edge points are bitwise
 * identical, so endpoints are matched on a fine grid). Returns GArrays of doubles (x,y,...). */
static inline gint64 pt_key(float x, float y) {
    return ((gint64)llroundf(x * 4096.0f) << 32) ^ (gint64)(guint32)(gint32)llroundf(y * 4096.0f);
}

GPtrArray *chain_segments(const SegBuf *b) {
    GPtrArray *lines = g_ptr_array_new_with_free_func((GDestroyNotify)g_array_unref);
    size_t n = b->n;
    if (!n) return lines;
    /* endpoint index: key -> first node; nodes linked by next[] */
    gint64 *keys = malloc(2 * n * sizeof(gint64));
    long *next = malloc(2 * n * sizeof(long));
    bool *used = calloc(n, sizeof(bool));
    GHashTable *head = g_hash_table_new(g_int64_hash, g_int64_equal);
    for (size_t i = 0; i < 2 * n; i++) {
        const float *q = b->xy + (i / 2) * 4 + (i % 2) * 2;
        keys[i] = pt_key(q[0], q[1]);
        gpointer old = g_hash_table_lookup(head, &keys[i]);
        next[i] = old ? (long)GPOINTER_TO_SIZE(old) - 1 : -1;
        g_hash_table_insert(head, &keys[i], GSIZE_TO_POINTER(i + 1));
    }
    for (size_t s0 = 0; s0 < n; s0++) {
        if (used[s0]) continue;
        used[s0] = true;
        GArray *fwd = g_array_new(FALSE, FALSE, sizeof(double));
        GArray *bwd = g_array_new(FALSE, FALSE, sizeof(double));
        const float *q = b->xy + s0 * 4;
        double p[2] = {q[0], q[1]};
        g_array_append_vals(fwd, p, 2);
        p[0] = q[2]; p[1] = q[3];
        g_array_append_vals(fwd, p, 2);
        for (int dir = 0; dir < 2; dir++) {            /* extend from the end, then from the start */
            GArray *arr = dir == 0 ? fwd : bwd;
            size_t node = s0 * 2 + (dir == 0 ? 1 : 0);
            for (;;) {
                gpointer hp = g_hash_table_lookup(head, &keys[node]);
                long k = hp ? (long)GPOINTER_TO_SIZE(hp) - 1 : -1;
                long found = -1;
                for (; k >= 0; k = next[k])
                    if (!used[k / 2]) { found = k; break; }
                if (found < 0) break;
                size_t seg = (size_t)found / 2;
                used[seg] = true;
                size_t other = (found % 2) ? (size_t)found - 1 : (size_t)found + 1;
                const float *o = b->xy + seg * 4 + (other % 2) * 2;
                double op[2] = {o[0], o[1]};
                g_array_append_vals(arr, op, 2);
                node = other;
            }
        }
        /* line = reverse(bwd) + fwd */
        GArray *line = g_array_sized_new(FALSE, FALSE, sizeof(double), bwd->len + fwd->len);
        for (long i = (long)bwd->len / 2 - 1; i >= 0; i--) g_array_append_vals(line, &g_array_index(bwd, double, 2 * i), 2);
        g_array_append_vals(line, fwd->data, fwd->len);
        g_array_unref(fwd);
        g_array_unref(bwd);
        g_ptr_array_add(lines, line);
    }
    g_hash_table_destroy(head);
    free(keys); free(next); free(used);
    return lines;
}

/* Save the current frame's contours as a DS9 contour file: full-resolution
 * contours of the contour source over the whole image, levels in image units. */
/* Value after "Brewer <key>" (or "EMAviewer <key>", older files) in a .ctr comment line */
static const char *ctr_tag(const char *line, const char *key) {
    static const char *const prog[] = {"Brewer ", "EMAviewer "};
    for (int k = 0; k < 2; k++) {
        const char *p = strstr(line, prog[k]);
        if (p && !strncmp(p + strlen(prog[k]), key, strlen(key))) return p + strlen(prog[k]) + strlen(key);
    }
    return NULL;
}

static bool contour_save_ctr(Frame *t, const char *path, char *err, size_t nerr) {
    Frame *s = contour_source(t);
    if (!s || !s->data) { snprintf(err, nerr, "No contour data (load an image first)."); return false; }
    double sigma = contour_sigma(t, s);
    if (!(sigma > 0) || t->cont_nlev == 0) { snprintf(err, nerr, "No contour levels or σ."); return false; }
    FILE *fp = g_fopen(path, "w");
    if (!fp) { snprintf(err, nerr, "Cannot write %s", path); return false; }
    const FITSImage *im = &s->img;
    bool sky = im->has_wcs;
    char props[160], *base = g_path_get_basename(im->filepath);
    ds9_style_props(&t->cont_style, t->cont_style.r, t->cont_style.g, t->cont_style.b, t->cont_style.width,
                    props, sizeof(props));
    fprintf(fp, "# Contour file format: DS9 version 7.5\n");
    fprintf(fp, "# Filename: %s\n", base);
    fprintf(fp, "# Brewer levels_sigma: %s\n", t->cont_levels_str);
    fprintf(fp, "# Brewer sigma: %.9g %s %s\n", sigma, t->cont_sigma_user > 0 ? "manual" : "auto", im->bunit);
    fprintf(fp, "# Brewer neg_dash: %d\n", t->cont_neg_dash ? 1 : 0);
    fprintf(fp, "# Brewer width: %.3g\n", t->cont_style.width);
    if (im->nslices > 1) fprintf(fp, "# Brewer channel: %ld\n", s->shown_slice + 1);
    fprintf(fp, "global %s\n", props);
    fprintf(fp, "%s\n", sky ? (im->is_galactic ? "galactic" : "fk5") : "image");
    g_free(base);

    SegBuf sb = {0};
    for (int k = 0; k < t->cont_nlev; k++) {
        double L = t->cont_levels[k] * sigma;
        march_level(s->data, im->width, 0, 0, im->width, im->height, 1, L, &sb, im, NULL);
        int d = contour_level_dash(t, L);
        if (d != t->cont_style.dash)
            fprintf(fp, "level=%.9g dash=1 dashlist=%s\n", L, d == LS_DOTTED ? "1 3" : "8 3");
        else fprintf(fp, "level=%.9g\n", L);
        GPtrArray *lines = chain_segments(&sb);
        for (guint i = 0; i < lines->len; i++) {
            GArray *ln = g_ptr_array_index(lines, i);
            long np = ln->len / 2;
            for (long p = 0; p < np; p++) {
                double x = g_array_index(ln, double, 2 * p), y = g_array_index(ln, double, 2 * p + 1);
                const char *pre = p == 0 ? "(" : "";
                const char *post = p == np - 1 ? ")" : "";
                if (sky) {
                    double a, b;
                    pix_to_world(im, x, y, &a, &b);
                    fprintf(fp, "%s%.8f %.8f%s\n", pre, a, b, post);
                } else {
                    fprintf(fp, "%s%.4f %.4f%s\n", pre, x + 1.0, y + 1.0, post);
                }
            }
        }
        g_ptr_array_unref(lines);
    }
    free(sb.xy);
    bool ok = !ferror(fp);
    fclose(fp);
    if (!ok) snprintf(err, nerr, "Error writing %s", path);
    return ok;
}

static bool contour_save_lev(Frame *t, const char *path, char *err, size_t nerr) {
    Frame *s = contour_source(t);
    double sigma = contour_sigma(t, s);
    if (!(sigma > 0) || t->cont_nlev == 0) { snprintf(err, nerr, "No contour levels or σ."); return false; }
    FILE *fp = g_fopen(path, "w");
    if (!fp) { snprintf(err, nerr, "Cannot write %s", path); return false; }
    for (int k = 0; k < t->cont_nlev; k++) fprintf(fp, "%.9g\n", t->cont_levels[k] * sigma);
    fclose(fp);
    return true;
}

/* Load levels (and line style) from a .ctr or .lev file into the current frame. */
static bool contour_load_file(Frame *t, const char *path, char *msg, size_t nmsg) {
    gchar *txt = NULL;
    gsize len = 0;
    if (!g_file_get_contents(path, &txt, &len, NULL)) { snprintf(msg, nmsg, "Cannot read %s", path); return false; }
    double abs_lv[MAX_CONTOUR_LEVELS];
    int nabs = 0;
    char sig_levels[256] = "";
    double sig_val = -1;
    bool sig_manual = false, have_neg = false, neg_dash = true, have_style = false;
    double width_exact = -1;
    LineStyle st = t->cont_style;
    bool is_ctr = false;
    char **lines = g_strsplit(txt, "\n", -1);
    for (char **lp = lines; *lp; lp++) {
        char *l = g_strstrip(*lp);
        if (!*l) continue;
        if (l[0] == '#') {
            if (strstr(l, "Contour file format")) is_ctr = true;
            const char *p;
            if ((p = ctr_tag(l, "levels_sigma:"))) snprintf(sig_levels, sizeof(sig_levels), "%s", p);
            else if ((p = ctr_tag(l, "sigma:"))) {
                sig_val = g_ascii_strtod(p, NULL);
                sig_manual = strstr(p, "manual") != NULL;
            } else if ((p = ctr_tag(l, "neg_dash:"))) { have_neg = true; neg_dash = atoi(p) != 0; }
            else if ((p = ctr_tag(l, "width:"))) width_exact = g_ascii_strtod(p, NULL);
            continue;
        }
        if (!strncmp(l, "global", 6)) {
            LineStyle g = st;
            g.dash = LS_SOLID;
            if (ds9_parse_style(l + 6, &g)) { st = g; have_style = true; }
            is_ctr = true;
            continue;
        }
        if (!strncmp(l, "level=", 6)) {
            if (nabs < MAX_CONTOUR_LEVELS) {
                char *end = NULL;
                double v = g_ascii_strtod(l + 6, &end);
                if (end != l + 6 && isfinite(v) && v != 0) abs_lv[nabs++] = v;
            }
            is_ctr = true;
            continue;
        }
        if (!is_ctr) {                       /* .lev: one or more numbers per line */
            const char *p = l;
            while (*p && nabs < MAX_CONTOUR_LEVELS) {
                while (*p && (g_ascii_isspace(*p) || *p == ',' || *p == ';')) p++;
                if (!*p) break;
                char *end = NULL;
                double v = g_ascii_strtod(p, &end);
                if (end == p) break;
                if (isfinite(v) && v != 0) abs_lv[nabs++] = v;
                p = end;
            }
        }
    }
    g_strfreev(lines);
    g_free(txt);
    if (have_style) {
        st.has_color = true;
        if (width_exact > 0) st.width = width_exact;
        t->cont_style = st;
    }
    if (have_neg) t->cont_neg_dash = neg_dash;

    double lv[MAX_CONTOUR_LEVELS];
    int n = 0;
    if (sig_levels[0] && sig_val > 0) {        /* written by Brewer: restore σ levels exactly */
        n = parse_levels(sig_levels, lv, MAX_CONTOUR_LEVELS);
        t->cont_sigma_user = sig_manual ? sig_val : -1.0;
        snprintf(msg, nmsg, "Loaded %d levels × σ (σ %s%s)", n, sig_manual ? "manual " : "auto",
                 sig_manual ? "" : ", from this image");
    } else if (nabs > 0) {                     /* absolute levels: keep them exact via a fixed σ */
        Frame *s = contour_source(t);
        double sigma = contour_sigma(t, s);
        if (!(sigma > 0)) { snprintf(msg, nmsg, "Load an image first (σ is needed to express the levels)."); return false; }
        char str[256] = "";
        for (int i = 0; i < nabs; i++) {
            char one[32];
            snprintf(one, sizeof(one), "%s%.5g", i ? ", " : "", abs_lv[i] / sigma);
            g_strlcat(str, one, sizeof(str));
        }
        n = parse_levels(str, lv, MAX_CONTOUR_LEVELS);
        t->cont_sigma_user = sigma;
        snprintf(msg, nmsg, "Loaded %d absolute levels (σ fixed at %.4g %s)", nabs, sigma, s->img.bunit);
    }
    if (n == 0) { snprintf(msg, nmsg, "No contour levels found in %s", path); return false; }
    memcpy(t->cont_levels, lv, sizeof(double) * (size_t)n);
    t->cont_nlev = n;
    format_levels(lv, n, t->cont_levels_str, sizeof(t->cont_levels_str));
    t->cont_levels_gen++;
    t->cc.valid = false;
    t->cont_on = true;
    return true;
}

/* ------------------------------------------------------------- dialogs */

static void on_cont_load_finish(GObject *src, GAsyncResult *res, gpointer user_data) {
    AppState *app = user_data;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path || !app->cur) { g_free(path); return; }
    char msg[400];
    bool ok = contour_load_file(app->cur, path, msg, sizeof(msg));
    if (ok) {
        contour_ui_sync(app);
        invalidate_contours(app);
        gtk_label_set_text(GTK_LABEL(app->cont_file_label), msg);
    } else {
        show_alert(GTK_WINDOW(app->window), "Cannot load contour levels", msg);
    }
    g_free(path);
}

void on_cont_load_clicked(GtkButton *b, gpointer user_data) {
    (void)b;
    AppState *app = user_data;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Load contour levels");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, "Contour files (*.ctr, *.lev)");
    gtk_file_filter_add_pattern(ff, "*.ctr");
    gtk_file_filter_add_pattern(ff, "*.lev");
    gtk_file_filter_add_pattern(ff, "*.con");
    g_list_store_append(filters, ff);
    GtkFileFilter *all = gtk_file_filter_new();
    gtk_file_filter_set_name(all, "All files");
    gtk_file_filter_add_pattern(all, "*");
    g_list_store_append(filters, all);
    gtk_file_dialog_set_filters(dlg, G_LIST_MODEL(filters));
    g_object_unref(ff); g_object_unref(all); g_object_unref(filters);
    gtk_file_dialog_open(dlg, GTK_WINDOW(app->window), NULL, on_cont_load_finish, app);
    g_object_unref(dlg);
}

static void on_cont_save_finish(GObject *src, GAsyncResult *res, gpointer user_data) {
    AppState *app = user_data;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path || !app->cur) { g_free(path); return; }
    char *full = (g_str_has_suffix(path, ".ctr") || g_str_has_suffix(path, ".lev") || g_str_has_suffix(path, ".con"))
                 ? g_strdup(path) : g_strconcat(path, ".ctr", NULL);
    char err[PATH_MAX + 64] = "";
    bool ok = g_str_has_suffix(full, ".lev") ? contour_save_lev(app->cur, full, err, sizeof(err))
                                             : contour_save_ctr(app->cur, full, err, sizeof(err));
    if (ok) {
        char *bn = g_path_get_basename(full), msg[PATH_MAX + 32];
        snprintf(msg, sizeof(msg), "Saved %s", bn);
        gtk_label_set_text(GTK_LABEL(app->cont_file_label), msg);
        g_free(bn);
    } else show_alert(GTK_WINDOW(app->window), "Cannot save contours", err);
    g_free(full);
    g_free(path);
}

void on_cont_save_clicked(GtkButton *b, gpointer user_data) {
    (void)b;
    AppState *app = user_data;
    if (!frame_loaded(app->cur)) return;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Save contours (.ctr: DS9 contour file, .lev: levels only)");
    char *base = g_path_get_basename(app->cur->img.filepath);
    char *dot = strrchr(base, '.');
    if (dot) *dot = 0;
    char name[300];
    snprintf(name, sizeof(name), "%s.ctr", base);
    g_free(base);
    gtk_file_dialog_set_initial_name(dlg, name);
    gtk_file_dialog_save(dlg, GTK_WINDOW(app->window), NULL, on_cont_save_finish, app);
    g_object_unref(dlg);
}

void draw_contours(cairo_t *cr, Frame *t, int W, int H) {
    if (!t->cont_on) return;
    ContourCache *cc = contours_for(t);
    if (!cc) return;
    double scale = base_scale_for(t, W, H) * t->view_zoom;
    double ox = W * 0.5 + t->view_pan_x - (t->img.width - 1) * 0.5 * scale;
    double oy = H * 0.5 + t->view_pan_y + (t->img.height - 1) * 0.5 * scale;
    double lw = t->cont_style.width > 0 ? t->cont_style.width : CONT_DEFAULT_WIDTH;

    cairo_save(cr);
    cairo_rectangle(cr, 0, 0, W, H);
    cairo_clip(cr);
    cairo_set_line_width(cr, lw);
    cairo_set_source_rgba(cr, t->cont_style.r, t->cont_style.g, t->cont_style.b, 0.95);
    for (int k = 0; k < cc->nlev; k++) {
        const SegBuf *b = &cc->seg[k];
        if (!b->n) continue;
        int dash = contour_level_dash(t, cc->levels[k]);
        apply_dash(cr, dash, lw, 1.0);
        if (dash != LS_SOLID) {        /* dash patterns need continuous paths */
            if (!cc->lines[k]) cc->lines[k] = chain_segments(b);
            cairo_new_path(cr);
            for (guint i = 0; i < cc->lines[k]->len; i++) {
                GArray *ln = g_ptr_array_index(cc->lines[k], i);
                for (guint p = 0; p < ln->len / 2; p++) {
                    double x = ox + g_array_index(ln, double, 2 * p) * scale;
                    double y = oy - g_array_index(ln, double, 2 * p + 1) * scale;
                    if (p == 0) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
                }
            }
            cairo_stroke(cr);
            continue;
        }
        cairo_new_path(cr);
        for (size_t i = 0; i < b->n; i++) {
            const float *q = b->xy + i * 4;
            double ax = ox + q[0] * scale, ay = oy - q[1] * scale;
            double bx = ox + q[2] * scale, by = oy - q[3] * scale;
            if ((ax < -2 && bx < -2) || (ax > W + 2 && bx > W + 2) ||
                (ay < -2 && by < -2) || (ay > H + 2 && by > H + 2)) continue;
            cairo_move_to(cr, ax, ay);
            cairo_line_to(cr, bx, by);
        }
        cairo_stroke(cr);
    }
    cairo_restore(cr);
}

