/* catalog.c — Source catalogs: reading CSV/TSV, VOTable and FITS tables, positions, markers. */
#include "brewer.h"
#include <fitsio.h>

/* -------------------------------------------------------------------------
 * Table builder: columns and rows of strings, filled by the readers
 * ------------------------------------------------------------------------- */
typedef struct {
    GPtrArray *names, *units, *ucds;   /* char* (owned) */
    GPtrArray *rows;                   /* each: char** of ncol entries in pool (or NULL) */
    GStringChunk *pool;
} TableB;

static void tb_init(TableB *t) {
    t->names = g_ptr_array_new_with_free_func(g_free);
    t->units = g_ptr_array_new_with_free_func(g_free);
    t->ucds = g_ptr_array_new_with_free_func(g_free);
    t->rows = g_ptr_array_new();
    t->pool = g_string_chunk_new(1 << 16);
}

static void tb_free(TableB *t) {
    for (guint i = 0; i < t->rows->len; i++) g_free(t->rows->pdata[i]);
    g_ptr_array_free(t->rows, TRUE);
    g_ptr_array_free(t->names, TRUE);
    g_ptr_array_free(t->units, TRUE);
    g_ptr_array_free(t->ucds, TRUE);
    if (t->pool) g_string_chunk_free(t->pool);
}

static void tb_add_col(TableB *t, const char *name, const char *unit, const char *ucd) {
    g_ptr_array_add(t->names, g_strdup(name && name[0] ? name : "col"));
    g_ptr_array_add(t->units, g_strdup(unit ? unit : ""));
    g_ptr_array_add(t->ucds, g_strdup(ucd ? ucd : ""));
}

/* cells: n strings (copied); missing ones are empty */
static void tb_add_row(TableB *t, char **cells, int n) {
    int nc = (int)t->names->len;
    char **r = g_new0(char *, nc > 0 ? nc : 1);
    for (int i = 0; i < nc && i < n; i++) {
        if (!cells[i]) continue;
        char *v = g_strstrip(g_strdup(cells[i]));
        if (v[0]) r[i] = g_string_chunk_insert(t->pool, v);
        g_free(v);
    }
    g_ptr_array_add(t->rows, r);
}

/* -------------------------------------------------------------------------
 * CSV / TSV / whitespace tables (VizieR TSV with units and dashes too)
 * ------------------------------------------------------------------------- */
static int split_line(const char *line, char sep, char **out, int max) {
    int n = 0;
    const char *p = line;
    if (sep == ' ') {                                  /* runs of blanks */
        while (*p && n < max) {
            while (*p == ' ' || *p == '\t') p++;
            if (!*p) break;
            const char *s = p;
            if (*p == '"') {
                s = ++p;
                while (*p && *p != '"') p++;
                out[n++] = g_strndup(s, (gsize)(p - s));
                if (*p) p++;
                continue;
            }
            while (*p && *p != ' ' && *p != '\t') p++;
            out[n++] = g_strndup(s, (gsize)(p - s));
        }
        return n;
    }
    for (;;) {
        if (n >= max) break;
        while (*p == ' ' && sep != ' ') p++;
        GString *f = g_string_new(NULL);
        if (*p == '"') {                                /* quoted field, "" = literal quote */
            p++;
            while (*p) {
                if (*p == '"' && p[1] == '"') { g_string_append_c(f, '"'); p += 2; continue; }
                if (*p == '"') { p++; break; }
                g_string_append_c(f, *p++);
            }
            while (*p && *p != sep) p++;
        } else {
            while (*p && *p != sep) g_string_append_c(f, *p++);
        }
        out[n++] = g_string_free(f, FALSE);
        if (*p != sep) break;
        p++;
    }
    return n;
}

static bool is_number(const char *s) {
    if (!s) return false;
    while (*s == ' ') s++;
    if (!*s) return false;
    char *end = NULL;
    g_ascii_strtod(s, &end);
    if (end == s) return false;
    while (*end == ' ') end++;
    return *end == 0;
}

static bool is_dash_line(const char *l) {
    bool any = false;
    for (; *l; l++) {
        if (*l == '-') any = true;
        else if (*l != ' ' && *l != '\t' && *l != '|' && *l != '+') return false;
    }
    return any;
}

#define MAX_COLS 1024

static bool read_text_table(const char *path, TableB *t, char *err, size_t n) {
    char *data = NULL;
    gsize len = 0;
    if (!g_file_get_contents(path, &data, &len, NULL)) { snprintf(err, n, "Cannot read the file."); return false; }
    if (!g_utf8_validate(data, (gssize)len, NULL)) {      /* Latin-1 files: convert */
        char *u = g_convert(data, (gssize)len, "UTF-8", "ISO-8859-1", NULL, NULL, NULL);
        if (u) { g_free(data); data = u; }
    }
    char **lines = g_strsplit(data, "\n", -1);
    g_free(data);
    int L = 0;
    while (lines[L]) { g_strchomp(lines[L]); L++; }
    char sep = 0;
    int hdr = -1;
    for (int i = 0; i < L; i++) {
        const char *s = lines[i];
        if (!s[0] || s[0] == '#' || is_dash_line(s)) continue;
        hdr = i;
        sep = strchr(s, '\t') ? '\t' : strchr(s, ',') ? ',' : strchr(s, ';') ? ';' : ' ';
        break;
    }
    if (hdr < 0) { g_strfreev(lines); snprintf(err, n, "The file has no table."); return false; }
    char **f = g_new0(char *, MAX_COLS);
    int nf = split_line(lines[hdr], sep, f, MAX_COLS);
    bool all_num = true;
    for (int i = 0; i < nf; i++) if (!is_number(f[i])) all_num = false;
    int first = hdr + 1;
    if (all_num) {                                     /* no header line: col1, col2, … */
        for (int i = 0; i < nf; i++) { char nm[16]; snprintf(nm, sizeof nm, "col%d", i + 1); tb_add_col(t, nm, "", ""); }
        first = hdr;
    } else {
        for (int i = 0; i < nf; i++) {                 /* "name [unit]" or "name (unit)" */
            char *nm = g_strstrip(f[i]), unit[64] = "";
            char *b = strchr(nm, '[');
            if (!b) b = strchr(nm, '(');
            if (b && b != nm) {
                char close = *b == '[' ? ']' : ')';
                char *e = strchr(b, close);
                if (e) { snprintf(unit, sizeof unit, "%.*s", (int)(e - b - 1), b + 1); *b = 0; g_strstrip(nm); }
            }
            tb_add_col(t, nm, unit, "");
        }
        /* VizieR TSV: a units line, then a dashes line */
        int k = first;
        while (k < L && (!lines[k][0] || lines[k][0] == '#')) k++;
        if (k + 1 < L && is_dash_line(lines[k + 1]) && !is_dash_line(lines[k])) {
            char **u = g_new0(char *, MAX_COLS);
            int nu = split_line(lines[k], sep, u, MAX_COLS);
            for (int i = 0; i < nu && i < (int)t->units->len; i++) {
                g_free(t->units->pdata[i]);
                t->units->pdata[i] = g_strdup(g_strstrip(u[i]));
            }
            for (int i = 0; i < nu; i++) g_free(u[i]);
            g_free(u);
            first = k + 2;
        }
    }
    for (int i = 0; i < nf; i++) g_free(f[i]);
    for (int i = first; i < L; i++) {
        const char *s = lines[i];
        if (!s[0] || s[0] == '#' || is_dash_line(s)) continue;
        int m = split_line(s, sep, f, MAX_COLS);
        tb_add_row(t, f, m);
        for (int k = 0; k < m; k++) g_free(f[k]);
    }
    g_free(f);
    g_strfreev(lines);
    return true;
}

/* -------------------------------------------------------------------------
 * VOTable (TABLEDATA, BINARY and BINARY2 serialisations; the first table with rows)
 * ------------------------------------------------------------------------- */
enum { VT_BOOL, VT_BIT, VT_UBYTE, VT_SHORT, VT_INT, VT_LONG, VT_CHAR, VT_UCHAR, VT_FLOAT, VT_DOUBLE, VT_FCOMPLEX,
       VT_DCOMPLEX, VT_UNKNOWN };

typedef struct {
    int type;
    long count;          /* elements (fixed part of arraysize) */
    bool variable;       /* arraysize ends with "*": a 4-byte count precedes the cell */
    bool has_null;
    long long null_int;  /* <VALUES null="…"> of integer fields */
} VotField;

typedef struct {
    TableB *t;
    bool in_table, done, in_td, binary, binary2, in_stream, unsupported;
    GPtrArray *row;      /* current row cells (char*) */
    GString *text;
    GArray *fields;      /* VotField per FIELD of the current table */
    int ntables;
} VotCtx;

static int vot_type(const char *s) {
    static const char *const names[] = {"boolean", "bit", "unsignedByte", "short", "int", "long", "char",
                                        "unicodeChar", "float", "double", "floatComplex", "doubleComplex"};
    for (int i = 0; s && i < (int)G_N_ELEMENTS(names); i++)
        if (!strcmp(s, names[i])) return i;
    return VT_UNKNOWN;
}

/* "8", "*", "10*", "3x4", "2x*" → fixed element count and whether a count prefix follows */
static void vot_arraysize(const char *s, VotField *f) {
    f->count = 1;
    f->variable = false;
    if (!s || !*s) return;
    while (*s) {
        if (*s == '*') { f->variable = true; s++; }
        else {
            char *e;
            long n = strtol(s, &e, 10);
            if (e == s) break;
            s = e;
            if (*s == '*') { f->variable = true; s++; }    /* "10*": at most 10, variable */
            else f->count *= MAX(n, 0);
        }
        if (*s == 'x' || *s == 'X') s++;
        else break;
    }
}

static uint64_t be_uint(const guchar *p, int n) {
    uint64_t v = 0;
    for (int i = 0; i < n; i++) v = (v << 8) | p[i];
    return v;
}

/* One cell of a binary stream as text; false if the stream ends first */
static bool vot_cell(const VotField *f, const guchar *d, gsize len, gsize *pos, bool null_bit, GString *out) {
    long n = f->count;
    if (f->variable) {
        if (*pos + 4 > len) return false;
        long m = (long)be_uint(d + *pos, 4);
        *pos += 4;
        n = f->count > 1 && f->type != VT_CHAR && f->type != VT_UCHAR ? f->count * m : m;
    }
    static const int size[] = {1, 0, 1, 2, 4, 8, 1, 2, 4, 8, 8, 16};
    if (f->type == VT_UNKNOWN || n < 0) return false;
    gsize bytes = f->type == VT_BIT ? (gsize)(n + 7) / 8 : (gsize)n * (gsize)size[f->type];
    if (*pos + bytes > len) return false;
    const guchar *p = d + *pos;
    *pos += bytes;
    g_string_truncate(out, 0);
    if (null_bit) return true;
    if (f->type == VT_CHAR) {
        long k = 0;
        while (k < n && p[k]) k++;
        while (k > 0 && p[k - 1] == ' ') k--;
        g_string_append_len(out, (const char *)p, k);
        return true;
    }
    if (f->type == VT_UCHAR) {
        gunichar2 *w = g_new0(gunichar2, n + 1);
        long k;
        for (k = 0; k < n && (p[2 * k] || p[2 * k + 1]); k++) w[k] = (gunichar2)be_uint(p + 2 * k, 2);
        char *s = g_utf16_to_utf8(w, k, NULL, NULL, NULL);
        if (s) { g_string_append(out, g_strstrip(s)); g_free(s); }
        g_free(w);
        return true;
    }
    if (f->type == VT_BIT) {
        if (n == 1 && !f->variable) {    /* one bit: any set bit (astropy writes 0x08, the standard 0x80) */
            g_string_append_c(out, p[0] ? '1' : '0');
            return true;
        }
        for (long k = 0; k < n; k++) g_string_append_c(out, (p[k / 8] >> (7 - k % 8)) & 1 ? '1' : '0');
        return true;
    }
    for (long k = 0; k < n; k++) {
        const guchar *q = p + (gsize)k * size[f->type];
        char buf[64] = "";
        switch (f->type) {
        case VT_BOOL:
            snprintf(buf, sizeof buf, "%s", strchr("Tt1", *q) && *q ? "T" : strchr("Ff0", *q) && *q ? "F" : "");
            break;
        case VT_UBYTE: case VT_SHORT: case VT_INT: case VT_LONG: {
            int sz = size[f->type];
            uint64_t u = be_uint(q, sz);
            long long v = f->type == VT_UBYTE ? (long long)u : sz == 8 ? (long long)u
                        : (long long)(u & (1ULL << (sz * 8 - 1)) ? (long long)u - (1LL << (sz * 8)) : (long long)u);
            if (!(f->has_null && v == f->null_int)) snprintf(buf, sizeof buf, "%lld", v);
            break;
        }
        case VT_FLOAT: case VT_FCOMPLEX: {
            for (int c = 0; c < (f->type == VT_FCOMPLEX ? 2 : 1); c++) {
                uint32_t u = (uint32_t)be_uint(q + 4 * c, 4);
                float x;
                memcpy(&x, &u, 4);
                size_t l = strlen(buf);
                if (isfinite(x)) snprintf(buf + l, sizeof buf - l, "%s%.9g", c ? " " : "", x);
            }
            break;
        }
        case VT_DOUBLE: case VT_DCOMPLEX: {
            for (int c = 0; c < (f->type == VT_DCOMPLEX ? 2 : 1); c++) {
                uint64_t u = be_uint(q + 8 * c, 8);
                double x;
                memcpy(&x, &u, 8);
                size_t l = strlen(buf);
                if (isfinite(x)) snprintf(buf + l, sizeof buf - l, "%s%.17g", c ? " " : "", x);
            }
            break;
        }
        }
        if (k > 0) g_string_append_c(out, ' ');
        g_string_append(out, buf);
    }
    return true;
}

/* Rows of a base64 BINARY / BINARY2 stream */
static void vot_binary_rows(VotCtx *v) {
    gsize len = 0;
    guchar *d = g_base64_decode(v->text->str, &len);
    int nf = (int)v->fields->len;
    gsize pos = 0, nmask = v->binary2 ? (gsize)(nf + 7) / 8 : 0;
    GString **cells = g_new0(GString *, nf);
    char **ptrs = g_new0(char *, nf);
    for (int i = 0; i < nf; i++) cells[i] = g_string_new(NULL);
    while (nf > 0 && pos < len && pos + nmask <= len) {
        const guchar *mask = d + pos;
        pos += nmask;
        bool ok = true;
        for (int i = 0; ok && i < nf; i++) {
            bool nul = nmask && (mask[i / 8] >> (7 - i % 8)) & 1;
            ok = vot_cell(&g_array_index(v->fields, VotField, i), d, len, &pos, nul, cells[i]);
        }
        if (!ok) break;                  /* truncated stream: keep the complete rows */
        for (int i = 0; i < nf; i++) ptrs[i] = cells[i]->str;
        tb_add_row(v->t, ptrs, nf);
    }
    for (int i = 0; i < nf; i++) g_string_free(cells[i], TRUE);
    g_free(cells);
    g_free(ptrs);
    g_free(d);
}

static const char *attr(const char **names, const char **vals, const char *key) {
    for (int i = 0; names[i]; i++) if (!g_ascii_strcasecmp(names[i], key)) return vals[i];
    return NULL;
}

static void vot_start(GMarkupParseContext *c, const char *el, const char **an, const char **av, gpointer u, GError **e) {
    (void)c; (void)e;
    VotCtx *v = u;
    if (v->done) return;
    if (!g_ascii_strcasecmp(el, "TABLE")) {
        if (v->t->rows->len == 0) {                    /* restart: an earlier table had no rows */
            g_ptr_array_set_size(v->t->names, 0);
            g_ptr_array_set_size(v->t->units, 0);
            g_ptr_array_set_size(v->t->ucds, 0);
            g_array_set_size(v->fields, 0);
        }
        v->in_table = true;
        v->ntables++;
    } else if (v->in_table && !g_ascii_strcasecmp(el, "FIELD")) {
        const char *nm = attr(an, av, "name");
        tb_add_col(v->t, nm ? nm : attr(an, av, "ID"), attr(an, av, "unit"), attr(an, av, "ucd"));
        VotField fd = {.type = vot_type(attr(an, av, "datatype"))};
        vot_arraysize(attr(an, av, "arraysize"), &fd);
        g_array_append_val(v->fields, fd);
    } else if (v->in_table && !g_ascii_strcasecmp(el, "VALUES") && v->fields->len > 0) {
        const char *nul = attr(an, av, "null");          /* (inside the last FIELD) */
        VotField *fd = &g_array_index(v->fields, VotField, v->fields->len - 1);
        if (nul && *nul) { fd->has_null = true; fd->null_int = g_ascii_strtoll(nul, NULL, 0); }
    } else if (v->in_table && !g_ascii_strcasecmp(el, "TR")) {
        g_ptr_array_set_size(v->row, 0);
    } else if (v->in_table && !g_ascii_strcasecmp(el, "TD")) {
        v->in_td = true;
        g_string_truncate(v->text, 0);
    } else if (v->in_table && (!g_ascii_strcasecmp(el, "BINARY") || !g_ascii_strcasecmp(el, "BINARY2") ||
                               !g_ascii_strcasecmp(el, "FITS"))) {
        v->binary = true;
        v->binary2 = !g_ascii_strcasecmp(el, "BINARY2");
        if (!g_ascii_strcasecmp(el, "FITS")) v->unsupported = true;
    } else if (v->in_table && v->binary && !g_ascii_strcasecmp(el, "STREAM")) {
        const char *enc = attr(an, av, "encoding");
        if (attr(an, av, "href") || (enc && g_ascii_strcasecmp(enc, "base64"))) v->unsupported = true;
        else { v->in_stream = true; g_string_truncate(v->text, 0); }
    }
}

static void vot_end(GMarkupParseContext *c, const char *el, gpointer u, GError **e) {
    (void)c; (void)e;
    VotCtx *v = u;
    if (v->done) return;
    if (!g_ascii_strcasecmp(el, "TD") && v->in_td) {
        g_ptr_array_add(v->row, g_strdup(v->text->str));
        v->in_td = false;
    } else if (!g_ascii_strcasecmp(el, "STREAM") && v->in_stream) {
        v->in_stream = false;
        if (!v->unsupported) vot_binary_rows(v);
    } else if (!g_ascii_strcasecmp(el, "TR") && v->in_table) {
        tb_add_row(v->t, (char **)v->row->pdata, (int)v->row->len);
        for (guint i = 0; i < v->row->len; i++) g_free(v->row->pdata[i]);
        g_ptr_array_set_size(v->row, 0);
    } else if (!g_ascii_strcasecmp(el, "TABLE")) {
        v->in_table = false;
        if (v->t->rows->len > 0) v->done = true;
    }
}

static void vot_text(GMarkupParseContext *c, const char *txt, gsize len, gpointer u, GError **e) {
    (void)c; (void)e;
    VotCtx *v = u;
    if (v->in_td || v->in_stream) g_string_append_len(v->text, txt, (gssize)len);
}

static bool read_votable(const char *path, TableB *t, char *err, size_t n) {
    char *data = NULL;
    gsize len = 0;
    if (!g_file_get_contents(path, &data, &len, NULL)) { snprintf(err, n, "Cannot read the file."); return false; }
    VotCtx v = {.t = t, .row = g_ptr_array_new(), .text = g_string_new(NULL), .fields = g_array_new(FALSE, TRUE, sizeof(VotField))};
    GMarkupParser p = {vot_start, vot_end, vot_text, NULL, NULL};
    GMarkupParseContext *ctx = g_markup_parse_context_new(&p, G_MARKUP_TREAT_CDATA_AS_TEXT, &v, NULL);
    /* skip a DOCTYPE, which GMarkup does not accept */
    char *start = data;
    char *dt = strstr(data, "<!DOCTYPE");
    if (dt) {
        char *e = strchr(dt, '>');
        if (e) memset(dt, ' ', (size_t)(e - dt + 1));
    }
    GError *ge = NULL;
    bool ok = g_markup_parse_context_parse(ctx, start, (gssize)len, &ge) && g_markup_parse_context_end_parse(ctx, &ge);
    if (!ok && v.done) ok = true;                      /* error after the table we need */
    if (!ok) snprintf(err, n, "Not a valid VOTable: %s", ge ? ge->message : "parse error");
    else if (v.unsupported && t->rows->len == 0) {
        snprintf(err, n, "This VOTable keeps its rows in a FITS file or an external stream, which Brewer does not "
                         "read; save it with TABLEDATA or BINARY, or as CSV/FITS.");
        ok = false;
    }
    if (ge) g_error_free(ge);
    g_markup_parse_context_free(ctx);
    for (guint i = 0; i < v.row->len; i++) g_free(v.row->pdata[i]);
    g_ptr_array_free(v.row, TRUE);
    g_string_free(v.text, TRUE);
    g_array_free(v.fields, TRUE);
    g_free(data);
    return ok;
}

/* -------------------------------------------------------------------------
 * FITS tables (first ASCII or binary table extension)
 * ------------------------------------------------------------------------- */
static bool read_fits_table(const char *path, TableB *t, char *err, size_t n) {
    fitsfile *fp = NULL;
    int st = 0;
    g_mutex_lock(&g_fits_lock);
    if (fits_open_table(&fp, path, READONLY, &st)) {
        g_mutex_unlock(&g_fits_lock);
        char m[80];
        fits_get_errstatus(st, m);
        snprintf(err, n, "No table in this FITS file (%s).", m);
        return false;
    }
    long nrows = 0;
    int ncols = 0;
    fits_get_num_rows(fp, &nrows, &st);
    fits_get_num_cols(fp, &ncols, &st);
    if (ncols > MAX_COLS) ncols = MAX_COLS;
    int *use = g_new0(int, ncols + 1);                /* FITS column number of each kept column */
    int *typ = g_new0(int, ncols + 1);
    int nuse = 0;
    for (int c = 1; c <= ncols; c++) {
        char key[16], name[FLEN_VALUE] = "", unit[FLEN_VALUE] = "", ucd[FLEN_VALUE] = "";
        int tc = 0, s2 = 0;
        long rep = 0, w = 0;
        fits_get_coltype(fp, c, &tc, &rep, &w, &s2);
        if (tc != TSTRING && rep != 1) continue;      /* vector columns are skipped */
        snprintf(key, sizeof key, "TTYPE%d", c); s2 = 0; fits_read_key(fp, TSTRING, key, name, NULL, &s2);
        snprintf(key, sizeof key, "TUNIT%d", c); s2 = 0; fits_read_key(fp, TSTRING, key, unit, NULL, &s2);
        snprintf(key, sizeof key, "TUCD%d", c);  s2 = 0; fits_read_key(fp, TSTRING, key, ucd, NULL, &s2);
        tb_add_col(t, name, unit, ucd);
        use[nuse] = c;
        typ[nuse] = tc;
        nuse++;
    }
    char **cells = g_new0(char *, nuse > 0 ? nuse : 1);
    const long CH = 4096;                              /* rows per chunk */
    double *dv = g_new(double, CH);
    char **sv = g_new0(char *, CH);
    char ***cols = g_new0(char **, nuse > 0 ? nuse : 1);
    for (long r0 = 1; r0 <= nrows && !st; r0 += CH) {
        long m = nrows - r0 + 1 < CH ? nrows - r0 + 1 : CH;
        for (int k = 0; k < nuse; k++) {
            cols[k] = g_new0(char *, m);
            int anynul = 0, s2 = 0;
            if (typ[k] == TSTRING) {
                int w = 0, s3 = 0;
                fits_get_col_display_width(fp, use[k], &w, &s3);
                long rep = 0, wd = 0;
                int tc = 0;
                fits_get_coltype(fp, use[k], &tc, &rep, &wd, &s3);
                if (rep > w) w = (int)rep;
                for (long i = 0; i < m; i++) sv[i] = g_malloc0((gsize)(w > 0 ? w : 1) + 72);
                fits_read_col_str(fp, use[k], r0, 1, m, "", sv, &anynul, &s2);
                for (long i = 0; i < m; i++) cols[k][i] = sv[i];
            } else if (typ[k] == TLOGICAL) {
                char *lv = g_new0(char, m);
                fits_read_col(fp, TLOGICAL, use[k], r0, 1, m, NULL, lv, &anynul, &s2);
                for (long i = 0; i < m; i++) cols[k][i] = g_strdup(lv[i] ? "T" : "F");
                g_free(lv);
            } else {
                double nul = NAN;
                fits_read_col(fp, TDOUBLE, use[k], r0, 1, m, &nul, dv, &anynul, &s2);
                for (long i = 0; i < m; i++) {
                    if (!isfinite(dv[i])) { cols[k][i] = NULL; continue; }
                    char b[40];
                    if (typ[k] == TDOUBLE || typ[k] == TFLOAT) g_ascii_formatd(b, sizeof b, "%.15g", dv[i]);
                    else g_ascii_formatd(b, sizeof b, "%.0f", dv[i]);
                    cols[k][i] = g_strdup(b);
                }
            }
        }
        for (long i = 0; i < m; i++) {
            for (int k = 0; k < nuse; k++) cells[k] = cols[k][i];
            tb_add_row(t, cells, nuse);
        }
        for (int k = 0; k < nuse; k++) {
            for (long i = 0; i < m; i++) g_free(cols[k][i]);
            g_free(cols[k]);
        }
    }
    fits_close_file(fp, &st);
    g_mutex_unlock(&g_fits_lock);
    g_free(cols); g_free(dv); g_free(sv); g_free(cells); g_free(use); g_free(typ);
    return true;
}

/* -------------------------------------------------------------------------
 * Position columns
 * ------------------------------------------------------------------------- */
static int find_col(const TableB *t, const char *const *names) {
    for (int k = 0; names[k]; k++)
        for (guint i = 0; i < t->names->len; i++)
            if (!g_ascii_strcasecmp(t->names->pdata[i], names[k])) return (int)i;
    return -1;
}

static int find_ucd(const TableB *t, const char *ucd, bool main_only) {
    for (guint i = 0; i < t->ucds->len; i++) {
        const char *u = t->ucds->pdata[i];
        if (!u[0]) continue;
        char *lo = g_ascii_strdown(u, -1);
        bool hit = strstr(lo, ucd) && (!main_only || strstr(lo, "meta.main"));
        g_free(lo);
        if (hit) return (int)i;
    }
    return -1;
}

/* Which columns hold the position; false if none are recognised */
static bool find_position_columns(const TableB *t, int *cra, int *cdec, bool *gal) {
    static const char *const ra_names[] = {"_RAJ2000", "RAJ2000", "RA_ICRS", "RA", "RA_deg", "RAdeg", "RA_J2000",
                                           "ALPHA_J2000", "RA_d", "RA2000", "RA_DEGREES", "Right_Ascension", "ra_icrs",
                                           NULL};
    static const char *const de_names[] = {"_DEJ2000", "DEJ2000", "DE_ICRS", "DEC", "Dec_deg", "DEdeg", "DECdeg",
                                           "DEC_J2000", "DELTA_J2000", "DE", "DEC_d", "DEC2000", "DEC_DEGREES",
                                           "Declination", NULL};
    static const char *const l_names[] = {"_Glon", "GLON", "GLON_deg", NULL};
    static const char *const b_names[] = {"_Glat", "GLAT", "GLAT_deg", NULL};
    *gal = false;
    int a = find_col(t, ra_names), d = find_col(t, de_names);
    if (a < 0 || d < 0) { a = find_ucd(t, "pos.eq.ra", true); d = find_ucd(t, "pos.eq.dec", true); }
    if (a < 0 || d < 0) { a = find_ucd(t, "pos.eq.ra", false); d = find_ucd(t, "pos.eq.dec", false); }
    if (a < 0 || d < 0) {
        a = find_col(t, l_names); d = find_col(t, b_names);
        if (a < 0 || d < 0) { a = find_ucd(t, "pos.galactic.lon", false); d = find_ucd(t, "pos.galactic.lat", false); }
        *gal = a >= 0 && d >= 0;
    }
    if (a < 0 || d < 0) {                              /* headerless: the first two numeric columns */
        if (t->names->len >= 2 && !strcmp(t->names->pdata[0], "col1")) { a = 0; d = 1; }
    }
    *cra = a;
    *cdec = d;
    return a >= 0 && d >= 0;
}

static int find_label_column(const TableB *t) {
    int i = find_ucd(t, "meta.id;meta.main", false);
    if (i >= 0) return i;
    static const char *const names[] = {"Name", "Source_Name", "Source_name", "SourceName", "ID", "Source_id",
                                        "Source_ID", "Component_name", "Component_Name", "NVSS", "FIRST", "TGSSADR",
                                        "GLEAM", "SUMSS", "Seq", "Island_ID", "objname", "id", NULL};
    return find_col(t, names);
}

/* Degrees from a table cell: numbers in degrees (hours if the unit says so, radians for "rad"),
 * sexagesimal text in hours for RA and degrees for Dec */
static bool cell_angle(const char *s, const char *unit, bool is_ra, double *deg) {
    if (!s) return false;
    char *lu = g_ascii_strdown(unit ? unit : "", -1);
    bool hours = is_ra && (!strcmp(lu, "h") || !strcmp(lu, "hour") || !strcmp(lu, "hours") || !strcmp(lu, "hourangle") ||
                           strstr(lu, "h:m:s") || strstr(lu, "hms"));
    bool rad = !strcmp(lu, "rad");
    g_free(lu);
    if (is_number(s)) {
        double v = g_ascii_strtod(s, NULL);
        *deg = rad ? v * 180.0 / M_PI : hours ? v * 15.0 : v;
        return isfinite(*deg);
    }
    return parse_sky_value(s, is_ra, deg);
}

/* -------------------------------------------------------------------------
 * Loading
 * ------------------------------------------------------------------------- */
static const double kCatColors[][3] = {{0.2, 1.0, 0.4}, {1.0, 0.85, 0.1}, {0.3, 0.75, 1.0}, {1.0, 0.35, 0.8},
                                       {1.0, 0.55, 0.15}, {0.7, 0.5, 1.0}};

static int format_of(const char *path) {
    char *lo = g_ascii_strdown(path, -1);
    int k = 0;
    if (g_str_has_suffix(lo, ".xml") || g_str_has_suffix(lo, ".vot") || g_str_has_suffix(lo, ".votable")) k = 1;
    else if (g_str_has_suffix(lo, ".fits") || g_str_has_suffix(lo, ".fit") || g_str_has_suffix(lo, ".fts") ||
             g_str_has_suffix(lo, ".fits.gz")) k = 2;
    g_free(lo);
    if (k) return k;
    char head[512] = "";                               /* sniff the content */
    FILE *fp = g_fopen(path, "rb");
    if (fp) { size_t r = fread(head, 1, sizeof head - 1, fp); head[r] = 0; fclose(fp); }
    if (!strncmp(head, "SIMPLE  =", 9)) return 2;
    if (strstr(head, "<?xml") || strstr(head, "<VOTABLE")) return 1;
    return 0;
}

/* Read a table file (CSV/TSV/text, VOTable, FITS). The catalog is not attached to a frame. */
Catalog *catalog_read(const char *path, char *err, size_t n) {
    TableB t;
    tb_init(&t);
    int fmt = format_of(path);
    bool ok = fmt == 1 ? read_votable(path, &t, err, n) : fmt == 2 ? read_fits_table(path, &t, err, n)
                                                                   : read_text_table(path, &t, err, n);
    if (ok && t.rows->len == 0) { snprintf(err, n, "The table has no rows."); ok = false; }
    int cra = -1, cdec = -1;
    bool gal = false;
    if (ok && !find_position_columns(&t, &cra, &cdec, &gal)) {
        snprintf(err, n, "No position columns found. Name them RA and Dec (degrees or h:m:s / d:m:s), "
                         "or use UCDs pos.eq.ra / pos.eq.dec.");
        ok = false;
    }
    if (!ok) { tb_free(&t); return NULL; }

    Catalog *c = g_new0(Catalog, 1);
    char *bn = g_path_get_basename(path);
    snprintf(c->name, sizeof c->name, "%s", bn);
    g_free(bn);
    snprintf(c->path, sizeof c->path, "%s", path);
    snprintf(c->origin, sizeof c->origin, "file");
    c->ncol = (int)t.names->len;
    c->col_name = g_new0(char *, c->ncol + 1);
    c->col_unit = g_new0(char *, c->ncol + 1);
    c->col_ucd = g_new0(char *, c->ncol + 1);
    for (int i = 0; i < c->ncol; i++) {
        c->col_name[i] = g_strdup(t.names->pdata[i]);
        c->col_unit[i] = g_strdup(t.units->pdata[i]);
        c->col_ucd[i] = g_strdup(t.ucds->pdata[i]);
    }
    c->nrow = t.rows->len;
    c->cell = g_new0(char *, (gsize)c->nrow * c->ncol);
    for (long r = 0; r < c->nrow; r++) {
        char **row = t.rows->pdata[r];
        memcpy(c->cell + r * c->ncol, row, sizeof(char *) * (size_t)c->ncol);
    }
    c->pool = t.pool;
    t.pool = NULL;
    c->col_ra = cra;
    c->col_dec = cdec;
    c->galactic = gal;
    c->col_label = find_label_column(&t);
    c->ra = g_new(double, c->nrow);
    c->dec = g_new(double, c->nrow);
    long npos = 0;
    for (long r = 0; r < c->nrow; r++) {
        double a, d;
        c->ra[r] = c->dec[r] = NAN;
        if (!cell_angle(catalog_cell(c, r, cra), c->col_unit[cra], !gal, &a) ||
            !cell_angle(catalog_cell(c, r, cdec), c->col_unit[cdec], false, &d) || fabs(d) > 90.0) continue;
        if (gal) sys_to_icrs(CS_GAL, a, d, &a, &d);
        c->ra[r] = fmod(fmod(a, 360.0) + 360.0, 360.0);
        c->dec[r] = d;
        npos++;
    }
    tb_free(&t);
    if (npos == 0) {
        snprintf(err, n, "Columns %s / %s hold no readable positions.", c->col_name[cra], c->col_name[cdec]);
        catalog_free(c);
        return NULL;
    }
    c->px = g_new(double, c->nrow);
    c->py = g_new(double, c->nrow);
    c->size = 12.0;
    c->shape = CS_MARK_CIRCLE;
    c->visible = true;
    c->sel = -1;
    return c;
}

void catalog_free(Catalog *c) {
    if (!c) return;
    for (int i = 0; i < c->ncol; i++) { g_free(c->col_name[i]); g_free(c->col_unit[i]); g_free(c->col_ucd[i]); }
    g_free(c->col_name); g_free(c->col_unit); g_free(c->col_ucd);
    g_free(c->cell);
    if (c->pool) g_string_chunk_free(c->pool);
    g_free(c->ra); g_free(c->dec); g_free(c->px); g_free(c->py);
    g_free(c);
}

const char *catalog_cell(const Catalog *c, long row, int col) {
    if (row < 0 || row >= c->nrow || col < 0 || col >= c->ncol) return NULL;
    return c->cell[row * c->ncol + col];
}

/* Label of a row: its name column, else "row N" */
const char *catalog_row_label(const Catalog *c, long row, char *buf, size_t n) {
    const char *s = c->col_label >= 0 ? catalog_cell(c, row, c->col_label) : NULL;
    if (s) snprintf(buf, n, "%s", s);
    else snprintf(buf, n, "row %ld", row + 1);
    return buf;
}

void catalog_attach(Frame *f, Catalog *c) {
    int k = f->ncats % (int)G_N_ELEMENTS(kCatColors);
    if (c->r == 0 && c->g == 0 && c->b == 0) { c->r = kCatColors[k][0]; c->g = kCatColors[k][1]; c->b = kCatColors[k][2]; }
    f->cats = g_renew(Catalog *, f->cats, f->ncats + 1);
    f->cats[f->ncats++] = c;
    c->pos_key[0] = 0;
    if (f->area) gtk_widget_queue_draw(f->area);
}

void catalog_remove(Frame *f, int idx) {
    if (idx < 0 || idx >= f->ncats) return;
    catalog_free(f->cats[idx]);
    memmove(f->cats + idx, f->cats + idx + 1, sizeof(Catalog *) * (size_t)(f->ncats - idx - 1));
    f->ncats--;
    if (f->area) gtk_widget_queue_draw(f->area);
}

void catalogs_clear(Frame *f) {
    for (int i = 0; i < f->ncats; i++) catalog_free(f->cats[i]);
    g_free(f->cats);
    f->cats = NULL;
    f->ncats = 0;
}

/* Pixel positions on the frame's image (recomputed when the image changes) */
static void catalog_positions(Frame *f, Catalog *c) {
    char key[sizeof c->pos_key];
    snprintf(key, sizeof key, "%s|%ld|%ld|%d", f->img.filepath, f->img.width, f->img.height, f->file_gen);
    if (!strcmp(key, c->pos_key)) return;
    snprintf(c->pos_key, sizeof c->pos_key, "%s", key);
    for (long r = 0; r < c->nrow; r++) {
        double x, y;
        c->px[r] = c->py[r] = NAN;
        if (!isfinite(c->ra[r]) || !f->img.has_wcs || !icrs_to_pix(&f->img, c->ra[r], c->dec[r], &x, &y)) continue;
        if (x < -0.5 || y < -0.5 || x > f->img.width - 0.5 || y > f->img.height - 0.5) continue;
        c->px[r] = x;
        c->py[r] = y;
    }
}

long catalog_count_on_image(Frame *f, Catalog *c) {
    catalog_positions(f, c);
    long n = 0;
    for (long r = 0; r < c->nrow; r++) if (isfinite(c->px[r])) n++;
    return n;
}

static void marker_path(cairo_t *cr, int shape, double x, double y, double s) {
    double h = 0.5 * s;
    switch (shape) {
    case CS_MARK_SQUARE: cairo_rectangle(cr, x - h, y - h, s, s); break;
    case CS_MARK_DIAMOND:
        cairo_move_to(cr, x, y - h); cairo_line_to(cr, x + h, y); cairo_line_to(cr, x, y + h); cairo_line_to(cr, x - h, y);
        cairo_close_path(cr);
        break;
    case CS_MARK_CROSS:
        cairo_move_to(cr, x - h, y - h); cairo_line_to(cr, x + h, y + h);
        cairo_move_to(cr, x - h, y + h); cairo_line_to(cr, x + h, y - h);
        break;
    case CS_MARK_PLUS:
        cairo_move_to(cr, x - h, y); cairo_line_to(cr, x + h, y);
        cairo_move_to(cr, x, y - h); cairo_line_to(cr, x, y + h);
        break;
    default: cairo_new_sub_path(cr); cairo_arc(cr, x, y, h, 0, 2 * M_PI); break;
    }
}

void catalogs_draw(cairo_t *cr, Frame *f, int W, int H) {
    if (!f->ncats || !f->img.has_wcs) return;
    cairo_save(cr);
    for (int k = 0; k < f->ncats; k++) {
        Catalog *c = f->cats[k];
        if (!c->visible) continue;
        catalog_positions(f, c);
        double m = c->size;
        cairo_new_path(cr);
        for (long r = 0; r < c->nrow; r++) {
            if (!isfinite(c->px[r])) continue;
            double sx, sy;
            image_to_screen(f, c->px[r], c->py[r], &sx, &sy);
            if (sx < -m || sy < -m || sx > W + m || sy > H + m) continue;
            marker_path(cr, c->shape, sx, sy, m);
        }
        cairo_set_line_width(cr, 3.0);                 /* dark halo, then the colour */
        cairo_set_source_rgba(cr, 0, 0, 0, 0.55);
        cairo_stroke_preserve(cr);
        cairo_set_line_width(cr, 1.4);
        cairo_set_source_rgb(cr, c->r, c->g, c->b);
        cairo_stroke(cr);
        if (c->sel >= 0 && c->sel < c->nrow && isfinite(c->px[c->sel])) {
            double sx, sy;
            image_to_screen(f, c->px[c->sel], c->py[c->sel], &sx, &sy);
            cairo_new_path(cr);
            cairo_arc(cr, sx, sy, 0.5 * m + 5, 0, 2 * M_PI);
            cairo_set_line_width(cr, 3.5);
            cairo_set_source_rgba(cr, 0, 0, 0, 0.7);
            cairo_stroke_preserve(cr);
            cairo_set_line_width(cr, 2.0);
            cairo_set_source_rgb(cr, 1.0, 0.55, 0.1);
            cairo_stroke(cr);
        }
    }
    cairo_restore(cr);
}

/* Nearest visible marker within its size (at least 6 screen pixels) of (sx, sy) */
bool catalogs_hit(Frame *f, double sx, double sy, int *cat, long *row) {
    double best = INFINITY;
    *cat = -1;
    *row = -1;
    for (int k = 0; k < f->ncats; k++) {
        Catalog *c = f->cats[k];
        if (!c->visible) continue;
        catalog_positions(f, c);
        double tol = fmax(6.0, 0.5 * c->size + 2.0);
        for (long r = 0; r < c->nrow; r++) {
            if (!isfinite(c->px[r])) continue;
            double x, y;
            image_to_screen(f, c->px[r], c->py[r], &x, &y);
            double d = hypot(x - sx, y - sy);
            if (d <= tol && d < best) { best = d; *cat = k; *row = r; }
        }
    }
    return *cat >= 0;
}

/* CSV with a header line and units in brackets */
bool catalog_write_csv(const Catalog *c, const char *path) {
    FILE *fp = g_fopen(path, "w");
    if (!fp) return false;
    for (int i = 0; i < c->ncol; i++)
        fprintf(fp, "%s%s%s%s%s", i ? "," : "", c->col_name[i], c->col_unit[i][0] ? " [" : "", c->col_unit[i],
                c->col_unit[i][0] ? "]" : "");
    fputc('\n', fp);
    for (long r = 0; r < c->nrow; r++) {
        for (int i = 0; i < c->ncol; i++) {
            const char *s = catalog_cell(c, r, i);
            if (i) fputc(',', fp);
            if (!s) continue;
            if (strpbrk(s, ",\"\n")) {
                fputc('"', fp);
                for (const char *p = s; *p; p++) { if (*p == '"') fputc('"', fp); fputc(*p, fp); }
                fputc('"', fp);
            } else fputs(s, fp);
        }
        fputc('\n', fp);
    }
    bool ok = !ferror(fp);
    fclose(fp);
    return ok;
}

const char *const kCatShapeNames[] = {"Circle", "Square", "Diamond", "Cross", "Plus", NULL};
