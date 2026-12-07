/* hips.c — HiPS: HEALPix, tile download and cache, cutouts on the frame grid. */
#include "brewer.h"

/* =========================================================================
 * HiPS surveys: cut out the current frame's sky area from a HiPS (FITS or
 * PNG/JPEG tiles) on the same WCS grid, and open it in a new tiled frame.
 * ========================================================================= */
#define HIPS_MAX_SIDE   3072     /* output pixels per side (larger views are binned) */
#define HIPS_MAX_TILES  1200     /* tile budget; coarser HiPS order beyond that */
#define HIPS_PARALLEL   8        /* concurrent tile downloads */

/* Restoring-beam FWHM (arcsec) of common radio surveys, so that fluxes work on cutouts.
 * Matched case-insensitively against the HiPS ID. */
static const struct { const char *pat; double bmaj, bmin, bpa; } kHipsBeams[] = {
    {"lotss_dr2_high", 6, 6, 0},  {"lotss_dr2_low", 20, 20, 0}, {"lotss", 6, 6, 0},
    {"lolss", 15, 15, 0},          {"nvss", 45, 45, 0},          {"vlssr", 75, 75, 0},
    {"tgss", 25, 25, 0},           {"sumss", 45, 45, 0},         {"racs/low", 25, 25, 0},
    {"racs-low", 25, 25, 0},       {"first", 5.4, 5.4, 0},       {"wenss", 54, 54, 0},
};

/* Fallback list when no list server is reachable and nothing is cached.
 * Mirrors are tried in order; the properties file decides formats and orders. */
static const struct { const char *id, *title, *regime, *urls; } kHipsBuiltin[] = {
    {"CDS/P/NVSS", "NVSS 1.4 GHz (intensity)", "Radio",
     "https://alasky.cds.unistra.fr/NVSS/intensity\nhttps://alaskybis.cds.unistra.fr/NVSS/intensity\nhttps://casda.csiro.au/hips/NVSS"},
    {"ASTRON/P/lotss_dr2_high", "LoTSS-DR2 144 MHz, 6\"", "Radio",
     "https://hips.astron.nl/ASTRON/P/lotss_dr2_high\nhttps://alasky.cds.unistra.fr/ASTRON/astron.nl_P_lotss_dr2_high"},
    {"ASTRON/P/lotss_dr2_low", "LoTSS-DR2 144 MHz, 20\"", "Radio",
     "https://hips.astron.nl/ASTRON/P/lotss_dr2_low\nhttps://www.lofar-surveys.org/public_hips/LoTSS_DR2_low_hips"},
    {"CDS/P/VLSSr", "VLSSr 74 MHz", "Radio",
     "https://alasky.cds.unistra.fr/VLSSr\nhttps://alaskybis.cds.unistra.fr/VLSSr"},
    {"CDS/P/SUMSS", "SUMSS 843 MHz", "Radio",
     "https://alasky.cds.unistra.fr/SUMSS\nhttps://alaskybis.cds.unistra.fr/SUMSS"},
    {"CDS/P/TGSSADR", "TGSS ADR1 150 MHz", "Radio",
     "https://alasky.cds.unistra.fr/TGSSADR\nhttps://alaskybis.cds.unistra.fr/TGSSADR"},
    {"CDS/P/DSS2/red", "DSS2 red", "Optical",
     "https://alasky.cds.unistra.fr/DSS/DSS2Merged\nhttps://alaskybis.cds.unistra.fr/DSS/DSS2Merged"},
    {"CDS/P/DSS2/color", "DSS2 colour", "Optical",
     "https://alasky.cds.unistra.fr/DSS/DSSColor\nhttps://alaskybis.cds.unistra.fr/DSS/DSSColor"},
    {"CDS/P/2MASS/K", "2MASS Ks", "Infrared",
     "https://alasky.cds.unistra.fr/2MASS/K\nhttps://alaskybis.cds.unistra.fr/2MASS/K"},
    {"CDS/P/allWISE/W1", "AllWISE W1 3.4 µm", "Infrared",
     "https://alasky.cds.unistra.fr/AllWISE/W1\nhttps://alaskybis.cds.unistra.fr/AllWISE/W1"},
};

/* Default list sources: the CDS MocServer (all registered HiPS servers), its
 * mirror, and, if both fail, the individual servers' hipslist files merged. */
#define HIPS_MOC_EXPR "?expr=(hips_frame%3Dequatorial%2Cgalactic%2Cecliptic+||+hips_frame%3D!*)" \
                      "+%26%26+dataproduct_type%3Dimage+%26%26+hips_service_url%3D*&get=record"
static const char *const kHipsListPrimary[] = {
    "https://alasky.cds.unistra.fr/MocServer/query" HIPS_MOC_EXPR,
    "https://alaskybis.cds.unistra.fr/MocServer/query" HIPS_MOC_EXPR,
};
static const char *const kHipsListServers[] = {
    "https://alasky.cds.unistra.fr/hipslist",   "https://alaskybis.cds.unistra.fr/hipslist",
    "https://hips.astron.nl/hipslist",           "https://casda.csiro.au/hips/hipslist",
    "https://irsa.ipac.caltech.edu/data/hips/list", "https://cdaftp.cfa.harvard.edu/hipslist",
    "https://erosita.mpe.mpg.de/dr1/vo/hipslist",
};

static void hips_entry_free(gpointer p) {
    HipsEntry *e = p;
    if (!e) return;
    g_free(e->id); g_free(e->title); g_free(e->regime); g_free(e->formats); g_free(e->frame); g_free(e->urls);
    g_free(e);
}

bool hips_beam_for(const char *id, double *bmaj, double *bmin, double *bpa) {
    if (!id) return false;
    char *low = g_ascii_strdown(id, -1);
    bool ok = false;
    for (size_t i = 0; i < G_N_ELEMENTS(kHipsBeams) && !ok; i++)
        if (strstr(low, kHipsBeams[i].pat)) {
            *bmaj = kHipsBeams[i].bmaj; *bmin = kHipsBeams[i].bmin; *bpa = kHipsBeams[i].bpa;
            ok = true;
        }
    g_free(low);
    return ok;
}

char *hips_cache_dir(const char *sub) {
    char *d = g_build_filename(g_get_user_cache_dir(), "brewer", sub, NULL);
    g_mkdir_with_parents(d, 0755);
    return d;
}

char *hips_sanitize(const char *s) {
    char *o = g_strdup(s ? s : "hips");
    for (char *p = o; *p; p++)
        if (!g_ascii_isalnum(*p) && *p != '-' && *p != '.') *p = '_';
    return o;
}

/* ---------------------------------------------------------------- HEALPix */

static inline uint64_t hp_spread(uint64_t x) {          /* bits → even positions */
    x &= 0xFFFFFFFFULL;
    x = (x | (x << 16)) & 0x0000FFFF0000FFFFULL;
    x = (x | (x << 8))  & 0x00FF00FF00FF00FFULL;
    x = (x | (x << 4))  & 0x0F0F0F0F0F0F0F0FULL;
    x = (x | (x << 2))  & 0x3333333333333333ULL;
    x = (x | (x << 1))  & 0x5555555555555555ULL;
    return x;
}
static inline uint32_t hp_compress(uint64_t x) {         /* even bits → packed */
    x &= 0x5555555555555555ULL;
    x = (x | (x >> 1))  & 0x3333333333333333ULL;
    x = (x | (x >> 2))  & 0x0F0F0F0F0F0F0F0FULL;
    x = (x | (x >> 4))  & 0x00FF00FF00FF00FFULL;
    x = (x | (x >> 8))  & 0x0000FFFF0000FFFFULL;
    x = (x | (x >> 16)) & 0x00000000FFFFFFFFULL;
    return (uint32_t)x;
}

/* Nested HEALPix index at `order` of (lon, lat) in degrees (Górski et al. 2005). */
static int64_t hp_ang2nest(int order, double lon, double lat) {
    int64_t ns = (int64_t)1 << order, ix, iy;
    int face;
    double z = sin(lat * M_PI / 180.0), za = fabs(z);
    double tt = fmod(lon, 360.0);
    if (tt < 0) tt += 360.0;
    tt /= 90.0;
    if (tt >= 4.0) tt = 0.0;
    if (za <= 2.0 / 3.0) {
        double t1 = ns * (0.5 + tt), t2 = ns * z * 0.75;
        int64_t jp = (int64_t)(t1 - t2), jm = (int64_t)(t1 + t2);
        int64_t ifp = jp >> order, ifm = jm >> order;
        face = (ifp == ifm) ? (int)(ifp | 4) : (ifp < ifm ? (int)ifp : (int)(ifm + 8));
        ix = jm & (ns - 1);
        iy = ns - (jp & (ns - 1)) - 1;
    } else {
        int ntt = (int)tt;
        if (ntt >= 4) ntt = 3;
        double tp = tt - ntt;
        /* nside*sqrt(3(1-|z|)) written with the colatitude for precision near the poles */
        double tmp = ns * sqrt(6.0) * sin((90.0 - fabs(lat)) * M_PI / 360.0);
        int64_t jp = (int64_t)(tp * tmp), jm = (int64_t)((1.0 - tp) * tmp);
        if (jp >= ns) jp = ns - 1;
        if (jm >= ns) jm = ns - 1;
        if (z >= 0) { face = ntt;     ix = ns - jm - 1; iy = ns - jp - 1; }
        else        { face = ntt + 8; ix = jp;          iy = jm; }
    }
    return ((int64_t)face << (2 * order)) | (int64_t)(hp_spread((uint64_t)ix) | (hp_spread((uint64_t)iy) << 1));
}

/* Array index inside a w×w tile (FITS row order: first row = bottom) of the
 * HEALPix sub-pixel (x = ix bits, y = iy bits), as in the HiPS 1.0 standard. */
static inline long hips_tile_index(uint32_t x, uint32_t y, int w, bool png) {
    long row = png ? (long)x : (long)(w - 1 - (int)x);
    return row * w + (long)y;
}

/* ICRS → ecliptic (J2000 mean obliquity) */
static void eq_to_ecl(double ra, double dec, double *l, double *b) {
    const double e = 23.4392911 * M_PI / 180.0;
    double a = ra * M_PI / 180.0, d = dec * M_PI / 180.0;
    double x = cos(d) * cos(a), y = cos(d) * sin(a), z = sin(d);
    double y2 = cos(e) * y + sin(e) * z, z2 = -sin(e) * y + cos(e) * z;
    *l = atan2(y2, x) * 180.0 / M_PI;
    if (*l < 0) *l += 360.0;
    *b = asin(fmax(-1.0, fmin(1.0, z2))) * 180.0 / M_PI;
}

/* ------------------------------------------------------------- transfers */

typedef struct { GByteArray *buf; const gint *cancel; } HipsSink;

static size_t hips_write_cb(char *p, size_t s, size_t n, void *u) {
    HipsSink *k = u;
    g_byte_array_append(k->buf, (const guint8 *)p, (guint)(s * n));
    return s * n;
}
static int hips_xfer_cb(void *u, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)a; (void)b; (void)c; (void)d;
    HipsSink *k = u;
    return (k->cancel && g_atomic_int_get(k->cancel)) ? 1 : 0;
}

static CURL *hips_easy(const char *url, HipsSink *k, long timeout_s) {
    CURL *c = curl_easy_init();
    if (!c) return NULL;
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, hips_write_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, k);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, hips_xfer_cb);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, k);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Brewer-HiPS/1.0");
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, timeout_s);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    return c;
}

static bool hips_is_remote(const char *u) { return strstr(u, "://") != NULL; }

/* GET a URL (or read a local file). Returns NULL on failure; *http gets the HTTP status (0 if none). */
static GByteArray *hips_get(const char *url, const gint *cancel, long timeout_s, long *http,
                            char *err, size_t nerr) {
    if (http) *http = 0;
    if (!hips_is_remote(url)) {
        gchar *data = NULL; gsize len = 0; GError *ge = NULL;
        if (!g_file_get_contents(url, &data, &len, &ge)) {
            if (http) *http = 404;
            snprintf(err, nerr, "%s", ge ? ge->message : "cannot read file");
            g_clear_error(&ge);
            return NULL;
        }
        GByteArray *b = g_byte_array_new_take((guint8 *)data, len);
        return b;
    }
    HipsSink k = {g_byte_array_new(), cancel};
    CURL *c = hips_easy(url, &k, timeout_s);
    if (!c) { g_byte_array_unref(k.buf); snprintf(err, nerr, "curl init failed"); return NULL; }
    CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    if (http) *http = code;
    if (rc != CURLE_OK || (code != 0 && code != 200)) {
        if (rc != CURLE_OK) snprintf(err, nerr, "%s", curl_easy_strerror(rc));
        else snprintf(err, nerr, "HTTP %ld", code);
        g_byte_array_unref(k.buf);
        return NULL;
    }
    return k.buf;
}

/* --------------------------------------------------------- properties/list */

/* Parse "key = value" lines; records separated by blank lines. Calls cb for each record. */
typedef void (*HipsRecordCb)(GHashTable *rec, gpointer u);
static void hips_parse_records(const char *txt, size_t len, HipsRecordCb cb, gpointer u) {
    GHashTable *rec = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    const char *p = txt, *end = txt + len;
    while (p <= end) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *le = nl ? nl : end;
        char *line = g_strndup(p, (gsize)(le - p));
        g_strstrip(line);
        if (!*line) {
            if (g_hash_table_size(rec)) { cb(rec, u); g_hash_table_remove_all(rec); }
        } else if (line[0] != '#') {
            char *eq = strchr(line, '=');
            if (eq) {
                *eq = 0;
                char *k = g_strstrip(g_strdup(line)), *v = g_strstrip(g_strdup(eq + 1));
                if (*k && !g_hash_table_contains(rec, k)) g_hash_table_insert(rec, k, v);
                else { g_free(k); g_free(v); }
            }
        }
        g_free(line);
        if (!nl) break;
        p = nl + 1;
    }
    if (g_hash_table_size(rec)) cb(rec, u);
    g_hash_table_destroy(rec);
}

/* A properties file is one record even if it contains blank lines: merge them (first value wins) */
static void hips_copy_first(GHashTable *rec, gpointer u) {
    GHashTable **out = u;
    if (!*out) *out = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    GHashTableIter it; gpointer k, v;
    g_hash_table_iter_init(&it, rec);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (!g_hash_table_contains(*out, k)) g_hash_table_insert(*out, g_strdup(k), g_strdup(v));
}

static const char *hp_get(GHashTable *h, const char *k) { return h ? g_hash_table_lookup(h, k) : NULL; }

/* Service URLs of a record: hips_service_url, then hips_service_url_1..9 */
static char *hips_rec_urls(GHashTable *rec) {
    GString *s = g_string_new(NULL);
    const char *u = hp_get(rec, "hips_service_url");
    if (u && *u) g_string_append(s, u);
    for (int i = 1; i <= 9; i++) {
        char key[40];
        snprintf(key, sizeof(key), "hips_service_url_%d", i);
        const char *m = hp_get(rec, key);
        if (m && *m) { if (s->len) g_string_append_c(s, '\n'); g_string_append(s, m); }
    }
    return g_string_free(s, FALSE);
}

typedef struct { GPtrArray *list; GHashTable *by_id; } HipsListAcc;

static void hips_list_add_rec(GHashTable *rec, gpointer u) {
    HipsListAcc *acc = u;
    const char *dp = hp_get(rec, "dataproduct_type");
    if (dp && strcmp(dp, "image") != 0) return;
    const char *fr = hp_get(rec, "hips_frame");
    if (fr && *fr && strcmp(fr, "equatorial") && strcmp(fr, "galactic") && strcmp(fr, "ecliptic")) return;
    const char *id = hp_get(rec, "ID");
    if (!id) id = hp_get(rec, "creator_did");
    if (id && g_str_has_prefix(id, "ivo://")) id += 6;
    char *urls = hips_rec_urls(rec);
    if (!id || !*urls) { g_free(urls); return; }
    HipsEntry *old = g_hash_table_lookup(acc->by_id, id);
    if (old) {   /* same HiPS from another server list: keep it as a mirror */
        char **parts = g_strsplit(urls, "\n", -1);
        for (char **q = parts; *q; q++)
            if (!strstr(old->urls, *q)) { char *n = g_strconcat(old->urls, "\n", *q, NULL); g_free(old->urls); old->urls = n; }
        g_strfreev(parts);
        g_free(urls);
        return;
    }
    HipsEntry *e = g_new0(HipsEntry, 1);
    e->id = g_strdup(id);
    const char *t = hp_get(rec, "obs_title");
    e->title = g_strdup(t && *t ? t : id);
    e->regime = g_strdup(hp_get(rec, "obs_regime") ? hp_get(rec, "obs_regime") : "");
    e->formats = g_strdup(hp_get(rec, "hips_tile_format") ? hp_get(rec, "hips_tile_format") : "");
    e->frame = g_strdup(fr ? fr : "equatorial");
    e->order = hp_get(rec, "hips_order") ? atoi(hp_get(rec, "hips_order")) : -1;
    e->urls = urls;
    g_ptr_array_add(acc->list, e);
    g_hash_table_insert(acc->by_id, e->id, e);
}

GPtrArray *hips_parse_list(const char *txt, size_t len) {
    HipsListAcc acc = {g_ptr_array_new_with_free_func(hips_entry_free), g_hash_table_new(g_str_hash, g_str_equal)};
    hips_parse_records(txt, len, hips_list_add_rec, &acc);
    g_hash_table_destroy(acc.by_id);
    return acc.list;
}

GPtrArray *hips_builtin_list(void) {
    GPtrArray *a = g_ptr_array_new_with_free_func(hips_entry_free);
    for (size_t i = 0; i < G_N_ELEMENTS(kHipsBuiltin); i++) {
        HipsEntry *e = g_new0(HipsEntry, 1);
        e->id = g_strdup(kHipsBuiltin[i].id);
        e->title = g_strdup(kHipsBuiltin[i].title);
        e->regime = g_strdup(kHipsBuiltin[i].regime);
        e->formats = g_strdup("");
        e->frame = g_strdup("equatorial");
        e->order = -1;
        e->urls = g_strdup(kHipsBuiltin[i].urls);
        e->builtin = true;
        g_ptr_array_add(a, e);
    }
    return a;
}

static bool hips_looks_html(const GByteArray *b) {
    size_t n = MIN(b->len, 512u);
    char *s = g_ascii_strdown((const char *)b->data, (gssize)n);
    bool h = strstr(s, "<html") || strstr(s, "<!doctype");
    g_free(s);
    return h;
}

/* ------------------------------------------------------------ list thread */

gpointer hips_list_thread(gpointer u) {
    HipsListJob *j = u;
    char err[256] = {0};
    long http;
    GString *raw = g_string_new(NULL);
    char src[300] = {0};
    if (j->custom_url) {
        GByteArray *b = hips_get(j->custom_url, &j->cancel, 60, &http, err, sizeof(err));
        if (b && hips_looks_html(b)) {
            snprintf(j->msg, sizeof(j->msg), "%s is an HTML page; give a hipslist or MocServer URL "
                     "(e.g. https://alasky.cds.unistra.fr/hipslist)", j->custom_url);
            g_byte_array_unref(b);
        } else if (b) {
            g_string_append_len(raw, (const char *)b->data, (gssize)b->len);
            g_byte_array_unref(b);
            snprintf(src, sizeof(src), "%s", j->custom_url);
        } else snprintf(j->msg, sizeof(j->msg), "%s: %s", j->custom_url, err);
    } else {
        for (size_t i = 0; i < G_N_ELEMENTS(kHipsListPrimary) && !raw->len && !g_atomic_int_get(&j->cancel); i++) {
            GByteArray *b = hips_get(kHipsListPrimary[i], &j->cancel, 60, &http, err, sizeof(err));
            if (b && !hips_looks_html(b) && b->len > 100) {
                g_string_append_len(raw, (const char *)b->data, (gssize)b->len);
                snprintf(src, sizeof(src), "CDS MocServer (%s)", i == 0 ? "alasky" : "alaskybis");
            }
            if (b) g_byte_array_unref(b);
        }
        if (!raw->len) {           /* MocServers down: merge the individual server lists */
            int nok = 0;
            for (size_t i = 0; i < G_N_ELEMENTS(kHipsListServers) && !g_atomic_int_get(&j->cancel); i++) {
                GByteArray *b = hips_get(kHipsListServers[i], &j->cancel, 30, &http, err, sizeof(err));
                if (b && !hips_looks_html(b)) {
                    g_string_append_len(raw, (const char *)b->data, (gssize)b->len);
                    g_string_append(raw, "\n\n");
                    nok++;
                }
                if (b) g_byte_array_unref(b);
            }
            if (nok) snprintf(src, sizeof(src), "%d of %d HiPS servers", nok, (int)G_N_ELEMENTS(kHipsListServers));
            else snprintf(j->msg, sizeof(j->msg), "no list server reachable (%s)", err);
        }
    }
    if (raw->len) {
        j->list = hips_parse_list(raw->str, raw->len);
        if (j->list->len == 0) {
            g_ptr_array_unref(j->list);
            j->list = NULL;
            snprintf(j->msg, sizeof(j->msg), "the list from %s contains no image HiPS", src);
        } else {
            GDateTime *now = g_date_time_new_now_local();
            char *ts = g_date_time_format(now, "%Y-%m-%d %H:%M");
            g_date_time_unref(now);
            j->raw = g_strdup_printf("# Brewer HiPS list | %s | %s\n%s", ts, src, raw->str);
            snprintf(j->msg, sizeof(j->msg), "%u image HiPS · %s · %s", j->list->len, src, ts);
            g_free(ts);
        }
    }
    g_string_free(raw, TRUE);
    g_atomic_int_set(&j->done, 1);
    return NULL;
}

/* ---------------------------------------------------------- cutout thread */

typedef struct {
    int64_t tile;
    long first, count;                /* range in the pixel order array */
} HipsTileRef;

static int cmp_i64(const void *a, const void *b) {
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

/* Decode a tile into floats (FITS: physical values; PNG/JPEG: luminance 0-255). */
static float *hips_decode_tile(HipsJob *j, GByteArray *b, int *tw, int *th, bool *png) {
    *png = false;
    if (b->len >= 6 && memcmp(b->data, "SIMPLE", 6) == 0) {
        float *out = NULL;
        g_mutex_lock(&g_fits_lock);
        fitsfile *fp = NULL;
        int st = 0;
        void *mem = b->data;
        size_t sz = b->len;
        if (!fits_open_memfile(&fp, "tile.fits", READONLY, &mem, &sz, 0, NULL, &st)) {
            int naxis = 0; long nax[3] = {0, 0, 0};
            fits_get_img_dim(fp, &naxis, &st);
            fits_get_img_size(fp, 3, nax, &st);
            if (!st && naxis >= 2 && nax[0] > 0 && nax[1] > 0) {
                long n = nax[0] * nax[1];
                out = malloc((size_t)n * sizeof(float));
                float nul = NAN; int anynul = 0;
                long fp1[3] = {1, 1, 1};
                if (fits_read_pix(fp, TFLOAT, fp1, n, &nul, out, &anynul, &st)) { free(out); out = NULL; }
                *tw = (int)nax[0]; *th = (int)nax[1];
                if (!j->tile_unit[0]) {
                    char bu[FLEN_VALUE] = {0}; int s2 = 0;
                    if (!fits_read_key(fp, TSTRING, "BUNIT", bu, NULL, &s2) && bu[0])
                        snprintf(j->tile_unit, sizeof(j->tile_unit), "%s", bu);
                }
            }
            int s3 = 0;
            fits_close_file(fp, &s3);
        }
        g_mutex_unlock(&g_fits_lock);
        return out;
    }
    GdkPixbufLoader *ld = gdk_pixbuf_loader_new();
    GError *ge = NULL;
    float *out = NULL;
    if (gdk_pixbuf_loader_write(ld, b->data, b->len, &ge) && gdk_pixbuf_loader_close(ld, &ge)) {
        GdkPixbuf *pb = gdk_pixbuf_loader_get_pixbuf(ld);
        if (pb) {
            int w = gdk_pixbuf_get_width(pb), h = gdk_pixbuf_get_height(pb);
            int nc = gdk_pixbuf_get_n_channels(pb), rs = gdk_pixbuf_get_rowstride(pb);
            bool alpha = gdk_pixbuf_get_has_alpha(pb);
            const guint8 *px = gdk_pixbuf_read_pixels(pb);
            int np = j->rgb ? 3 : 1;                 /* planar output: R, G, B */
            size_t n = (size_t)w * h;
            out = malloc(np * n * sizeof(float));
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    const guint8 *q = px + (size_t)y * rs + (size_t)x * nc;
                    bool blank = alpha && q[nc - 1] == 0;
                    size_t i = (size_t)y * w + x;
                    if (np == 3) {
                        for (int c = 0; c < 3; c++) out[c * n + i] = blank ? NAN : (float)q[nc >= 3 ? c : 0];
                    } else {
                        float v = nc >= 3 ? 0.299f * q[0] + 0.587f * q[1] + 0.114f * q[2] : q[0];
                        out[i] = blank ? NAN : v;
                    }
                }
            *tw = w; *th = h; *png = true;
        }
    } else {
        g_clear_error(&ge);
        gdk_pixbuf_loader_close(ld, NULL);
    }
    g_clear_error(&ge);
    g_object_unref(ld);
    return out;
}

typedef struct {
    HipsJob *j;
    float *img;
    const int64_t *P;            /* nested index at pixel order per output pixel */
    const long *ord;             /* output pixel indices grouped by tile */
    int L;                       /* log2(tile width) */
    long npx;                    /* pixels per output plane */
} HipsFill;

static void hips_fill_tile(HipsFill *F, const HipsTileRef *t, GByteArray *b) {
    int tw = 0, th = 0;
    bool png;
    float *tile = hips_decode_tile(F->j, b, &tw, &th, &png);
    if (!tile) { g_atomic_int_inc(&F->j->tiles_failed); return; }
    int w = 1 << F->L;
    if (tw != w || th != w) { free(tile); g_atomic_int_inc(&F->j->tiles_failed); return; }
    uint64_t mask = ((uint64_t)1 << (2 * F->L)) - 1;
    int np = (png && F->j->rgb) ? 3 : 1;
    size_t tn = (size_t)w * w;
    for (long k = t->first; k < t->first + t->count; k++) {
        long i = F->ord[k];
        uint64_t s = (uint64_t)F->P[i] & mask;
        long ti = hips_tile_index(hp_compress(s), hp_compress(s >> 1), w, png);
        for (int c = 0; c < np; c++) F->img[c * F->npx + i] = tile[c * tn + ti];
    }
    free(tile);
}

static char *hips_tile_url(const char *base, int order, int64_t npix, const char *ext) {
    int64_t dir = (npix / 10000) * 10000;
    return g_strdup_printf("%s/Norder%d/Dir%" G_GINT64_FORMAT "/Npix%" G_GINT64_FORMAT ".%s",
                           base, order, (gint64)dir, (gint64)npix, ext);
}

/* Download (or read from the disk cache) all tiles, filling the image as they arrive. */
static void hips_fetch_tiles(HipsJob *j, HipsFill *F, const HipsTileRef *tiles, int nt) {
    bool remote = hips_is_remote(j->base);
    char *san = hips_sanitize(j->id && *j->id ? j->id : j->base);
    char *sub = g_build_filename("hips", san, NULL);
    char *cdir = remote ? hips_cache_dir(sub) : NULL;
    g_free(sub); g_free(san);

    typedef struct { CURL *c; HipsSink k; int ti; char *path; } Slot;
    Slot slots[HIPS_PARALLEL];
    memset(slots, 0, sizeof(slots));
    CURLM *m = remote ? curl_multi_init() : NULL;
    int next = 0, active = 0, consecutive_err = 0;

    while (!g_atomic_int_get(&j->cancel) && (next < nt || active > 0)) {
        /* serve cached / local tiles and start transfers */
        while (next < nt && (!remote || active < HIPS_PARALLEL) && !g_atomic_int_get(&j->cancel)) {
            const HipsTileRef *t = &tiles[next];
            char *url = hips_tile_url(j->base, j->order, t->tile, j->ext);
            if (!remote) {
                long http; char e[256];
                GByteArray *b = hips_get(url, &j->cancel, 0, &http, e, sizeof(e));
                if (b) { hips_fill_tile(F, t, b); g_byte_array_unref(b); }
                else g_atomic_int_inc(&j->tiles_missing);
                g_atomic_int_inc(&j->tiles_done);
                g_free(url);
                next++;
                continue;
            }
            char *rel = g_strdup_printf("Norder%d/Npix%" G_GINT64_FORMAT ".%s", j->order, (gint64)t->tile, j->ext);
            char *path = g_build_filename(cdir, rel, NULL);
            char *miss = g_strconcat(path, ".404", NULL);
            g_free(rel);
            gchar *data = NULL; gsize len = 0;
            if (g_file_test(miss, G_FILE_TEST_EXISTS)) {
                g_atomic_int_inc(&j->tiles_missing);
                g_atomic_int_inc(&j->tiles_done);
                g_free(url); g_free(path); g_free(miss);
                next++;
                continue;
            }
            g_free(miss);
            if (g_file_get_contents(path, &data, &len, NULL) && len > 0) {
                GByteArray *b = g_byte_array_new_take((guint8 *)data, len);
                hips_fill_tile(F, t, b);
                g_byte_array_unref(b);
                g_atomic_int_inc(&j->tiles_done);
                g_free(url); g_free(path);
                next++;
                continue;
            }
            g_free(data);
            int s = 0;
            while (slots[s].c) s++;
            slots[s].k.buf = g_byte_array_new();
            slots[s].k.cancel = &j->cancel;
            slots[s].c = hips_easy(url, &slots[s].k, 60);
            slots[s].ti = next;
            slots[s].path = path;
            curl_easy_setopt(slots[s].c, CURLOPT_PRIVATE, (void *)(intptr_t)s);
            curl_multi_add_handle(m, slots[s].c);
            active++;
            g_free(url);
            next++;
        }
        if (!remote || active == 0) continue;
        int running = 0;
        curl_multi_perform(m, &running);
        curl_multi_poll(m, NULL, 0, 100, NULL);
        CURLMsg *msg;
        int left;
        while ((msg = curl_multi_info_read(m, &left))) {
            if (msg->msg != CURLMSG_DONE) continue;
            void *pv = NULL;
            curl_easy_getinfo(msg->easy_handle, CURLINFO_PRIVATE, &pv);
            int s = (int)(intptr_t)pv;
            long code = 0;
            curl_easy_getinfo(msg->easy_handle, CURLINFO_RESPONSE_CODE, &code);
            CURLcode rc = msg->data.result;
            Slot *sl = &slots[s];
            if (rc == CURLE_OK && code == 200 && sl->k.buf->len > 0) {
                char *dn = g_path_get_dirname(sl->path);
                g_mkdir_with_parents(dn, 0755);
                g_free(dn);
                g_file_set_contents(sl->path, (const gchar *)sl->k.buf->data, sl->k.buf->len, NULL);
                hips_fill_tile(F, &tiles[sl->ti], sl->k.buf);
                consecutive_err = 0;
            } else if (rc == CURLE_OK && (code == 404 || code == 403)) {
                if (code == 404) {           /* outside the survey: remember it */
                    char *miss = g_strconcat(sl->path, ".404", NULL);
                    char *dn = g_path_get_dirname(miss);
                    g_mkdir_with_parents(dn, 0755);
                    g_file_set_contents(miss, "", 0, NULL);
                    g_free(dn); g_free(miss);
                }
                g_atomic_int_inc(&j->tiles_missing);
                consecutive_err = 0;
            } else {
                g_atomic_int_inc(&j->tiles_failed);
                if (rc != CURLE_OK && rc != CURLE_ABORTED_BY_CALLBACK && ++consecutive_err >= 2 * HIPS_PARALLEL) {
                    snprintf(j->err, sizeof(j->err), "%s: %s", j->base, curl_easy_strerror(rc));
                    g_atomic_int_set(&j->cancel, 1);     /* server unreachable: stop */
                }
            }
            g_atomic_int_inc(&j->tiles_done);
            curl_multi_remove_handle(m, sl->c);
            curl_easy_cleanup(sl->c);
            g_byte_array_unref(sl->k.buf);
            g_free(sl->path);
            memset(sl, 0, sizeof(*sl));
            active--;
        }
    }
    for (int s = 0; s < HIPS_PARALLEL; s++)
        if (slots[s].c) {
            curl_multi_remove_handle(m, slots[s].c);
            curl_easy_cleanup(slots[s].c);
            g_byte_array_unref(slots[s].k.buf);
            g_free(slots[s].path);
        }
    if (m) curl_multi_cleanup(m);
    g_free(cdir);
}

static bool hips_write_fits(HipsJob *j, const float *img) {
    const FITSImage *o = &j->out;
    fitsfile *fp = NULL;
    int st = 0;
    char fn[PATH_MAX + 2];
    snprintf(fn, sizeof(fn), "!%s", j->out_path);
    g_mutex_lock(&g_fits_lock);
    long ax[3] = {o->width, o->height, 3};
    fits_create_file(&fp, fn, &st);
    fits_create_img(fp, FLOAT_IMG, j->rgb ? 3 : 2, ax, &st);
    const char *proj = o->is_sin_proj ? "SIN" : "TAN";
    char c1[16], c2[16];
    snprintf(c1, sizeof(c1), "%s-%s", o->is_galactic ? "GLON" : "RA--", proj);
    snprintf(c2, sizeof(c2), "%s-%s", o->is_galactic ? "GLAT" : "DEC-", proj);
    double v;
    fits_update_key(fp, TSTRING, "CTYPE1", c1, NULL, &st);
    fits_update_key(fp, TSTRING, "CTYPE2", c2, NULL, &st);
    v = o->crval1; fits_update_key(fp, TDOUBLE, "CRVAL1", &v, NULL, &st);
    v = o->crval2; fits_update_key(fp, TDOUBLE, "CRVAL2", &v, NULL, &st);
    v = o->crpix1; fits_update_key(fp, TDOUBLE, "CRPIX1", &v, NULL, &st);
    v = o->crpix2; fits_update_key(fp, TDOUBLE, "CRPIX2", &v, NULL, &st);
    v = o->cd11; fits_update_key(fp, TDOUBLE, "CD1_1", &v, NULL, &st);
    v = o->cd12; fits_update_key(fp, TDOUBLE, "CD1_2", &v, NULL, &st);
    v = o->cd21; fits_update_key(fp, TDOUBLE, "CD2_1", &v, NULL, &st);
    v = o->cd22; fits_update_key(fp, TDOUBLE, "CD2_2", &v, NULL, &st);
    if (!o->is_galactic) {
        fits_update_key(fp, TSTRING, "RADESYS", "ICRS", NULL, &st);
        v = 2000.0; fits_update_key(fp, TDOUBLE, "EQUINOX", &v, NULL, &st);
    }
    const char *unit = j->unit[0] ? j->unit : j->tile_unit[0] ? j->tile_unit : strcmp(j->ext, "fits") ? "ADU" : "";
    if (unit[0]) fits_update_key(fp, TSTRING, "BUNIT", (char *)unit,
                                 strcmp(j->ext, "fits") ? "8-bit display value of PNG/JPEG tiles" : NULL, &st);
    else fits_write_comment(fp, "The HiPS tiles give no BUNIT (Brewer then assumes Jy/beam)", &st);
    if (j->bmaj > 0) {
        v = j->bmaj / 3600.0; fits_update_key(fp, TDOUBLE, "BMAJ", &v, "deg (Brewer HiPS beam)", &st);
        v = (j->bmin > 0 ? j->bmin : j->bmaj) / 3600.0; fits_update_key(fp, TDOUBLE, "BMIN", &v, "deg", &st);
        v = j->bpa; fits_update_key(fp, TDOUBLE, "BPA", &v, "deg", &st);
    }
    char obj[70];
    snprintf(obj, sizeof(obj), "%s", j->title ? j->title : "HiPS");
    fits_update_key(fp, TSTRING, "OBJECT", obj, NULL, &st);
    fits_update_key_longstr(fp, "HIPS_ID", j->id ? j->id : "", "HiPS identifier", &st);
    fits_update_key_longstr(fp, "HIPS_URL", j->base, "HiPS service used", &st);
    int ordr = j->order;
    fits_update_key(fp, TINT, "HIPSORDR", &ordr, "HiPS tile order used", &st);
    fits_update_key(fp, TSTRING, "HIPSFMT", j->ext, "HiPS tile format used", &st);
    fits_update_key(fp, TSTRING, "HIPSFRAM", j->frame, "HiPS coordinate frame", &st);
    fits_update_key(fp, TSTRING, "ORIGIN", "Brewer HiPS cutout", NULL, &st);
    fits_write_history(fp, "Nearest-neighbour resampling of HiPS tiles onto the grid of the source frame", &st);
    fits_write_date(fp, &st);
    if (j->rgb) {
        const char *nm[3] = {"HiPS red", "HiPS green", "HiPS blue"}, *un[3] = {"ADU", "ADU", "ADU"};
        fits_write_rgb_keys(fp, nm, un, NULL, NULL, NULL, &st);
    }
    fits_write_img(fp, TFLOAT, 1, (LONGLONG)o->width * o->height * (j->rgb ? 3 : 1), (void *)img, &st);
    int s2 = 0;
    fits_close_file(fp, &s2);
    g_mutex_unlock(&g_fits_lock);
    if (st || s2) {
        char e[FLEN_STATUS];
        fits_get_errstatus(st ? st : s2, e);
        snprintf(j->err, sizeof(j->err), "writing %s: %s", j->out_path, e);
        return false;
    }
    return true;
}

gpointer hips_thread(gpointer u) {
    HipsJob *j = u;
    long http;
    char e[256] = {0};
    GHashTable *props = NULL;
    float *img = NULL;
    int64_t *P = NULL, *runs = NULL;
    long *ord = NULL;
    HipsTileRef *tiles = NULL;

    /* 1. properties, trying each mirror */
    g_atomic_int_set(&j->phase, 0);
    GString *errs = g_string_new(NULL);
    for (int i = 0; j->urls[i] && !props && !g_atomic_int_get(&j->cancel); i++) {
        char *base = g_strdup(j->urls[i]);
        size_t n = strlen(base);
        while (n && base[n - 1] == '/') base[--n] = 0;
        if (g_str_has_prefix(base, "file://")) { char *t = g_strdup(base + 7); g_free(base); base = t; }
        char *pu = g_strconcat(base, "/properties", NULL);
        GByteArray *b = hips_get(pu, &j->cancel, 30, &http, e, sizeof(e));
        g_free(pu);
        if (b && !hips_looks_html(b)) {
            hips_parse_records((const char *)b->data, b->len, hips_copy_first, &props);
            if (props) snprintf(j->base, sizeof(j->base), "%s", base);
        } else {
            g_string_append_printf(errs, "%s%s: %s", errs->len ? "; " : "", base, b ? "not a HiPS (HTML page)" : e);
        }
        if (b) g_byte_array_unref(b);
        g_free(base);
    }
    if (!props) {
        if (!g_atomic_int_get(&j->cancel)) snprintf(j->err, sizeof(j->err), "HiPS properties not reachable — %s", errs->str);
        g_string_free(errs, TRUE);
        goto out;
    }
    g_string_free(errs, TRUE);
    const char *s;
    int hips_order = (s = hp_get(props, "hips_order")) ? atoi(s) : ((s = hp_get(props, "hips_order_max")) ? atoi(s) : 3);
    int order_min = (s = hp_get(props, "hips_order_min")) ? atoi(s) : 0;
    int tw = (s = hp_get(props, "hips_tile_width")) ? atoi(s) : 512;
    const char *fmts = (s = hp_get(props, "hips_tile_format")) ? s : "jpeg";
    const char *fr = (s = hp_get(props, "hips_frame")) ? s : ((s = hp_get(props, "coordsys")) && s[0] == 'G' ? "galactic" : "equatorial");
    snprintf(j->frame, sizeof(j->frame), "%s", fr);
    if (!j->title || !*j->title) { g_free(j->title); j->title = g_strdup(hp_get(props, "obs_title") ? hp_get(props, "obs_title") : ""); }
    if ((!j->id || !*j->id) && hp_get(props, "creator_did")) {
        g_free(j->id);
        const char *d = hp_get(props, "creator_did");
        j->id = g_strdup(g_str_has_prefix(d, "ivo://") ? d + 6 : d);
    }
    if (tw <= 0 || (tw & (tw - 1))) { snprintf(j->err, sizeof(j->err), "unsupported tile width %d", tw); goto out; }
    bool has_fits = strstr(fmts, "fits") != NULL, has_png = strstr(fmts, "png") != NULL,
         has_jpg = strstr(fmts, "jpeg") || strstr(fmts, "jpg");
    if (j->fmt_pref == 1 && !has_fits) { snprintf(j->err, sizeof(j->err), "this HiPS has no FITS tiles (formats: %s)", fmts); goto out; }
    const char *sub = hp_get(props, "dataproduct_subtype");
    bool colour = sub && strstr(sub, "color");
    if (j->fmt_pref == 3 && !has_png && !has_jpg) { snprintf(j->err, sizeof(j->err), "this HiPS has no PNG/JPEG tiles (formats: %s)", fmts); goto out; }
    j->rgb = j->fmt_pref == 3 || (j->fmt_pref == 0 && !has_fits && colour);
    if (!j->rgb && (j->fmt_pref == 0 || j->fmt_pref == 1) && has_fits) snprintf(j->ext, sizeof(j->ext), "fits");
    else if (has_png) snprintf(j->ext, sizeof(j->ext), "png");
    else if (has_jpg) snprintf(j->ext, sizeof(j->ext), "jpg");
    else { snprintf(j->err, sizeof(j->err), "unknown tile format \"%s\"", fmts); goto out; }
    if (strcmp(fr, "equatorial") && strcmp(fr, "galactic") && strcmp(fr, "ecliptic")) {
        snprintf(j->err, sizeof(j->err), "HiPS frame \"%s\" is not a sky frame", fr);
        goto out;
    }
    int L = 0;
    while ((1 << L) < tw) L++;
    j->tile_w = tw;

    /* 2. geometry: nested index of each output pixel at the finest useful order */
    g_atomic_int_set(&j->phase, 1);
    const FITSImage *o = &j->out;
    long nx = o->width, ny = o->height, npx = nx * ny;
    double pix_rad = pixel_scale_arcsec(o) / 206264.806;
    int K = (int)ceil(log2(sqrt(M_PI / 3.0) / fmax(pix_rad, 1e-12)));   /* HiPS pixel ≤ output pixel */
    int kmin = MIN(hips_order, MAX(order_min, 3));
    int k = CLAMP(K - L, kmin, hips_order);
    int kmax = k;
    if (k + L > 29) { snprintf(j->err, sizeof(j->err), "HiPS order too deep"); goto out; }
    P = malloc((size_t)npx * sizeof(int64_t));
    if (!P) { snprintf(j->err, sizeof(j->err), "out of memory"); goto out; }
    bool gal_out = o->is_galactic;
    #pragma omp parallel for schedule(dynamic, 16)
    for (long y = 0; y < ny; y++) {
        for (long x = 0; x < nx; x++) {
            double a, b, lon, lat;
            int64_t v = -1;
            if (pix_to_world(o, (double)x, (double)y, &a, &b)) {
                double ra = a, dec = b;
                if (gal_out) sph_rotate(a, b, false, &ra, &dec);
                if (!strcmp(fr, "galactic")) sph_rotate(ra, dec, true, &lon, &lat);
                else if (!strcmp(fr, "ecliptic")) eq_to_ecl(ra, dec, &lon, &lat);
                else { lon = ra; lat = dec; }
                if (isfinite(lon) && isfinite(lat)) v = hp_ang2nest(kmax + L, lon, lat);
            }
            P[y * nx + x] = v;
        }
    }
    if (g_atomic_int_get(&j->cancel)) goto out;

    /* tiles needed; go to a coarser order while over budget */
    runs = malloc((size_t)npx * sizeof(int64_t));
    int nt = 0;
    for (;; k--) {
        int sh = 2 * L + 2 * (kmax - k);
        long nr = 0;
        for (long y = 0; y < ny; y++) {
            int64_t last = -2;
            for (long x = 0; x < nx; x++) {
                int64_t v = P[y * nx + x];
                if (v < 0) continue;
                int64_t t = v >> sh;
                if (t != last) { runs[nr++] = t; last = t; }
            }
        }
        qsort(runs, (size_t)nr, sizeof(int64_t), cmp_i64);
        nt = 0;
        for (long i = 0; i < nr; i++)
            if (i == 0 || runs[i] != runs[i - 1]) runs[nt++] = runs[i];
        if (nt <= HIPS_MAX_TILES || k <= kmin) break;
    }
    if (nt == 0) { snprintf(j->err, sizeof(j->err), "the view has no valid sky pixels"); goto out; }
    j->order = k;
    if (k < kmax) {                               /* re-express indices at the coarser pixel order */
        int dsh = 2 * (kmax - k);
        for (long i = 0; i < npx; i++) if (P[i] >= 0) P[i] >>= dsh;
    }
    g_atomic_int_set(&j->tiles_total, nt);

    /* group output pixels by tile (counting sort) */
    tiles = g_new0(HipsTileRef, nt);
    long *slot_of = malloc((size_t)npx * sizeof(long));
    for (int i = 0; i < nt; i++) tiles[i].tile = runs[i];
    for (long i = 0; i < npx; i++) {
        slot_of[i] = -1;
        if (P[i] < 0) continue;
        int64_t t = P[i] >> (2 * L);
        int64_t *hit = bsearch(&t, runs, (size_t)nt, sizeof(int64_t), cmp_i64);
        if (hit) { slot_of[i] = hit - runs; tiles[slot_of[i]].count++; }
    }
    long acc = 0;
    for (int i = 0; i < nt; i++) { tiles[i].first = acc; acc += tiles[i].count; tiles[i].count = 0; }
    ord = malloc((size_t)(acc > 0 ? acc : 1) * sizeof(long));
    for (long i = 0; i < npx; i++)
        if (slot_of[i] >= 0) { HipsTileRef *t = &tiles[slot_of[i]]; ord[t->first + t->count++] = i; }
    free(slot_of);

    /* 3. tiles */
    g_atomic_int_set(&j->phase, 2);
    long nimg = npx * (j->rgb ? 3 : 1);
    img = malloc((size_t)nimg * sizeof(float));
    if (!img) { snprintf(j->err, sizeof(j->err), "out of memory"); goto out; }
    for (long i = 0; i < nimg; i++) img[i] = NAN;
    HipsFill F = {j, img, P, ord, L, npx};
    hips_fetch_tiles(j, &F, tiles, nt);
    if (g_atomic_int_get(&j->cancel)) goto out;
    int got = nt - g_atomic_int_get(&j->tiles_missing) - g_atomic_int_get(&j->tiles_failed);
    if (got <= 0) {
        snprintf(j->err, sizeof(j->err), g_atomic_int_get(&j->tiles_failed)
                 ? "no tile could be downloaded or decoded from %s" : "the survey does not cover this area (%s)", j->base);
        goto out;
    }

    /* 4. output FITS */
    g_atomic_int_set(&j->phase, 3);
    if (!hips_write_fits(j, img)) goto out;
    snprintf(j->info, sizeof(j->info), "order %d, %d tiles (%s)%s%s", j->order, nt, j->ext,
             g_atomic_int_get(&j->tiles_missing) ? ", some outside the survey" : "",
             g_atomic_int_get(&j->tiles_failed) ? ", some failed" : "");
    g_atomic_int_set(&j->ok, 1);
out:
    if (props) g_hash_table_destroy(props);
    free(P); free(runs); free(ord); free(img);
    g_free(tiles);
    g_atomic_int_set(&j->done, 1);
    return NULL;
}

void hips_job_free(HipsJob *j) {
    if (!j) return;
    g_strfreev(j->urls);
    g_free(j->id); g_free(j->title);
    g_free(j);
}

/* Output grid: the source frame's pixel grid over the current view (or the whole
 * image), binned by an integer factor if it exceeds HIPS_MAX_SIDE. */
bool hips_grid(const Frame *f, bool whole, FITSImage *o, int *bin) {
    if (!frame_loaded(f) || !f->img.has_wcs) return false;
    double x0, x1, y0, y1;
    if (whole) {
        x0 = 0; y0 = 0; x1 = f->img.width - 1; y1 = f->img.height - 1;
    } else {
        int W, H;
        frame_dims(f, &W, &H);
        double cx[4] = {0, W, 0, W}, cy[4] = {0, 0, H, H};
        x0 = y0 = INFINITY; x1 = y1 = -INFINITY;
        for (int i = 0; i < 4; i++) {
            double fx, fy;
            screen_to_image(f, cx[i], cy[i], &fx, &fy);
            x0 = fmin(x0, fx); x1 = fmax(x1, fx); y0 = fmin(y0, fy); y1 = fmax(y1, fy);
        }
        x0 = floor(x0 + 0.5); y0 = floor(y0 + 0.5); x1 = ceil(x1 - 0.5); y1 = ceil(y1 - 0.5);
    }
    double nx = x1 - x0 + 1, ny = y1 - y0 + 1;
    if (nx < 2 || ny < 2) return false;
    int d = (int)ceil(fmax(nx, ny) / HIPS_MAX_SIDE);
    if (d < 1) d = 1;
    memset(o, 0, sizeof(*o));
    o->has_wcs = true;
    o->is_sin_proj = f->img.is_sin_proj;
    o->is_galactic = f->img.is_galactic;
    o->crval1 = f->img.crval1;
    o->crval2 = f->img.crval2;
    o->cd11 = f->img.cd11 * d; o->cd12 = f->img.cd12 * d;
    o->cd21 = f->img.cd21 * d; o->cd22 = f->img.cd22 * d;
    /* output pixel i (0-based) is centred on source pixel x0 + d*i + (d-1)/2 */
    o->crpix1 = (f->img.crpix1 - 1.0 - x0 - (d - 1) * 0.5) / d + 1.0;
    o->crpix2 = (f->img.crpix2 - 1.0 - y0 - (d - 1) * 0.5) / d + 1.0;
    o->width = (long)ceil(nx / d);
    o->height = (long)ceil(ny / d);
    o->nslices = 1;
    o->naxis = 2;
    *bin = d;
    return true;
}

