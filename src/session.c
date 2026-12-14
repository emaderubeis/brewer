/* session.c — Session files: frames, display settings, contours, regions and catalogs in one file. */
#include "brewer.h"

/* A session is a GKeyFile (INI) text file:
 *   [session]          version, layout and global switches, current frame
 *   [frameN]           file, channel, view, display, contours, regions (DS9 text, pixel coordinates)
 *   [frameN.catalogM]  catalog file or VizieR query, and marker style
 * File paths are stored absolute and relative to the session file; on loading the
 * absolute path is tried first, then the relative one, then the session folder. */

#define SESSION_VERSION 1

static void set_color(GKeyFile *kf, const char *g, const char *k, double r, double gg, double b) {
    char c[16];
    fmt_hex_color(r, gg, b, c, sizeof c);
    g_key_file_set_string(kf, g, k, c);
}

static bool get_color(GKeyFile *kf, const char *g, const char *k, double *r, double *gg, double *b) {
    char *s = g_key_file_get_string(kf, g, k, NULL);
    bool ok = s && parse_ds9_color(s, r, gg, b);
    g_free(s);
    return ok;
}

static void set_path(GKeyFile *kf, const char *g, const char *key, const char *path, const char *sdir) {
    g_key_file_set_string(kf, g, key, path);
    char *rel = NULL;
    if (sdir && g_str_has_prefix(path, sdir) && path[strlen(sdir)] == G_DIR_SEPARATOR) rel = g_strdup(path + strlen(sdir) + 1);
    if (rel) {
        char k2[64];
        snprintf(k2, sizeof k2, "%s_relative", key);
        g_key_file_set_string(kf, g, k2, rel);
        g_free(rel);
    }
}

/* Resolve a stored path: absolute, relative to the session, or by name in the session folder */
static char *find_path(GKeyFile *kf, const char *g, const char *key, const char *sdir) {
    char *p = g_key_file_get_string(kf, g, key, NULL), k2[64];
    if (p && g_file_test(p, G_FILE_TEST_EXISTS)) return p;
    snprintf(k2, sizeof k2, "%s_relative", key);
    char *rel = g_key_file_get_string(kf, g, k2, NULL);
    char *c = rel ? g_build_filename(sdir, rel, NULL) : NULL;
    g_free(rel);
    if (c && g_file_test(c, G_FILE_TEST_EXISTS)) { g_free(p); return c; }
    g_free(c);
    if (p) {
        char *bn = g_path_get_basename(p);
        c = g_build_filename(sdir, bn, NULL);
        g_free(bn);
        if (g_file_test(c, G_FILE_TEST_EXISTS)) { g_free(p); return c; }
        g_free(c);
    }
    g_free(p);
    return NULL;
}

static char *regions_text(const Frame *f) {
    if (f->num_regions == 0) return NULL;
    char *tmp = NULL;
    int fd = g_file_open_tmp("brewer-regions-XXXXXX.reg", &tmp, NULL);
    if (fd < 0) return NULL;
    close(fd);
    save_ds9_file_ex(f, tmp, true);
    char *txt = NULL;
    g_file_get_contents(tmp, &txt, NULL, NULL);
    g_remove(tmp);
    g_free(tmp);
    return txt;
}

bool session_save(AppState *app, const char *path, char *err, size_t n) {
    GKeyFile *kf = g_key_file_new();
    char *sdir = g_path_get_dirname(path);
    g_key_file_set_comment(kf, NULL, NULL, " Brewer session: frames, display settings, contours, regions and catalogs.\n"
                           " Open it with Brewer (toolbar Session ▸ Open, or: brewer this-file.brewer).", NULL);
    const char *S = "session";
    g_key_file_set_integer(kf, S, "version", SESSION_VERSION);
    g_key_file_set_integer(kf, S, "frames", app->nframes);
    g_key_file_set_integer(kf, S, "current", app->cur ? frame_number(app, app->cur) : 1);
    g_key_file_set_boolean(kf, S, "tile", app->tile);
    g_key_file_set_boolean(kf, S, "match_wcs", app->lock_wcs);
    g_key_file_set_boolean(kf, S, "match_scale", app->match_scale);
    g_key_file_set_boolean(kf, S, "match_colormap", app->match_cmap);
    g_key_file_set_boolean(kf, S, "grid", app->show_grid);
    g_key_file_set_boolean(kf, S, "beam", gtk_check_button_get_active(GTK_CHECK_BUTTON(app->beam_check)));
    int ww = gtk_widget_get_width(app->window), wh = gtk_widget_get_height(app->window);
    if (ww > 0 && wh > 0) { g_key_file_set_integer(kf, S, "window_width", ww); g_key_file_set_integer(kf, S, "window_height", wh); }

    int saved = 0;
    for (int i = 0; i < app->nframes; i++) {
        Frame *f = &app->frames[app->order[i]];
        char g[32];
        snprintf(g, sizeof g, "frame%d", i + 1);
        if (!frame_loaded(f)) { g_key_file_set_string(kf, g, "file", ""); continue; }
        saved++;
        set_path(kf, g, "file", f->img.filepath, sdir);
        g_key_file_set_integer(kf, g, "hdu", f->img.image_hdu);
        g_key_file_set_integer(kf, g, "channel", (int)(f->want_slice >= 0 ? f->want_slice : 0) + 1);
        if (f->img.stokes_axis >= 0 && f->img.stokes_axis != f->img.cube_axis && f->img.nstokes > 1)
            g_key_file_set_integer(kf, g, "stokes", f->stokes + 1);
        g_key_file_set_double(kf, g, "zoom", f->view_zoom);
        g_key_file_set_double(kf, g, "pan_x", f->view_pan_x);
        g_key_file_set_double(kf, g, "pan_y", f->view_pan_y);
        g_key_file_set_string(kf, g, "colormap", kColormaps[f->cmap >= 0 && f->cmap < N_COLORMAPS ? f->cmap : 0].name);
        g_key_file_set_integer(kf, g, "stretch", f->stretch);
        g_key_file_set_boolean(kf, g, "invert", f->inv);
        g_key_file_set_integer(kf, g, "limits", (int)f->interval);
        g_key_file_set_double(kf, g, "vmin", f->vmin);
        g_key_file_set_double(kf, g, "vmax", f->vmax);
        g_key_file_set_boolean(kf, g, "limits_dragged", f->visual_range_override);
        if (f->img.is_rgb) {
            RgbChan ch[3];
            memcpy(ch, f->rgb, sizeof ch);
            long a = f->shown_slice;
            if (a >= 0 && a <= 2) {                    /* the active channel lives in the frame fields */
                ch[a].vmin = f->vmin; ch[a].vmax = f->vmax; ch[a].interval = f->interval;
                ch[a].stretch = f->stretch; ch[a].range_init = f->range_initialized;
                ch[a].visual_override = f->visual_range_override;
            }
            for (int c = 0; c < 3; c++) {
                char k[32];
                double v[4] = {ch[c].vmin, ch[c].vmax, (double)ch[c].interval, (double)ch[c].stretch};
                snprintf(k, sizeof k, "rgb%d", c + 1);
                g_key_file_set_double_list(kf, g, k, v, 4);
                snprintf(k, sizeof k, "rgb%d_on", c + 1);
                g_key_file_set_boolean(kf, g, k, ch[c].on);
            }
        }
        /* contours */
        if (f->man_bmaj > 0) {
            double bm[3] = {f->man_bmaj, f->man_bmin, f->man_bpa};
            g_key_file_set_double_list(kf, g, "beam", bm, 3);
            g_key_file_set_comment(kf, g, "beam", " beam set by hand: major, minor (arcsec), PA (deg)", NULL);
        }
        g_key_file_set_boolean(kf, g, "contours", f->cont_on);
        int src = -1;
        if (f->cont_src >= 0)
            for (int k = 0; k < app->nframes; k++) if (app->order[k] == f->cont_src) src = k + 1;
        g_key_file_set_integer(kf, g, "contour_frame", src);
        g_key_file_set_string(kf, g, "contour_levels", f->cont_levels_str);
        g_key_file_set_double(kf, g, "contour_sigma", f->cont_sigma_user);
        set_color(kf, g, "contour_color", f->cont_style.r, f->cont_style.g, f->cont_style.b);
        g_key_file_set_double(kf, g, "contour_width", f->cont_style.width);
        g_key_file_set_integer(kf, g, "contour_dash", f->cont_style.dash);
        g_key_file_set_boolean(kf, g, "contour_negative_dashed", f->cont_neg_dash);
        /* regions */
        char *rt = regions_text(f);
        if (rt) { g_key_file_set_string(kf, g, "regions", rt); g_free(rt); }
        /* catalogs */
        for (int k = 0; k < f->ncats; k++) {
            Catalog *c = f->cats[k];
            char cg[64];
            snprintf(cg, sizeof cg, "frame%d.catalog%d", i + 1, k + 1);
            g_key_file_set_string(kf, cg, "name", c->name);
            set_path(kf, cg, "file", c->path, sdir);
            g_key_file_set_string(kf, cg, "origin", c->origin);
            set_color(kf, cg, "color", c->r, c->g, c->b);
            g_key_file_set_string(kf, cg, "shape", kCatShapeNames[c->shape]);
            g_key_file_set_double(kf, cg, "size", c->size);
            g_key_file_set_boolean(kf, cg, "visible", c->visible);
        }
        /* vectors */
        if (f->vec && f->vec->ang) {
            const VecOverlay *v = f->vec;
            char vg[48];
            snprintf(vg, sizeof vg, "frame%d.vectors", i + 1);
            set_path(kf, vg, "angles", v->aimg.filepath, sdir);
            if (v->len) set_path(kf, vg, "lengths", v->limg.filepath, sdir);
            g_key_file_set_boolean(kf, vg, "visible", v->on);
            g_key_file_set_string(kf, vg, "unit", v->p.unit == VU_DEG ? "deg" : v->p.unit == VU_RAD ? "rad" : "auto");
            g_key_file_set_double(kf, vg, "rotation", v->p.rot);
            g_key_file_set_integer(kf, vg, "every", v->p.step);
            g_key_file_set_double(kf, vg, "length", v->p.length);
            if (v->ref_user > 0) g_key_file_set_double(kf, vg, "scale_value", v->ref_user);
            if (isfinite(v->p.len_min)) g_key_file_set_double(kf, vg, "min_length_value", v->p.len_min);
            if (v->p.sigma_cut > 0) g_key_file_set_double(kf, vg, "min_image_sigma", v->p.sigma_cut);
            set_color(kf, vg, "color", v->style.r, v->style.g, v->style.b);
            g_key_file_set_double(kf, vg, "width", v->style.width);
        }
    }
    GError *ge = NULL;
    bool ok = saved > 0 && g_key_file_save_to_file(kf, path, &ge);
    if (saved == 0) snprintf(err, n, "There is nothing to save: no frame holds an image.");
    else if (!ok) snprintf(err, n, "%s", ge ? ge->message : "Cannot write the file.");
    if (ge) g_error_free(ge);
    g_free(sdir);
    g_key_file_unref(kf);
    return ok;
}

/* Called by the loader when a restored frame shows its first plane */
void session_apply_view(Frame *f) {
    f->restore_view = false;
    f->view_zoom = f->r_zoom;
    f->view_pan_x = f->r_panx;
    f->view_pan_y = f->r_pany;
    if (f->r_range && !f->img.is_rgb) {
        f->vmin = f->r_vmin;
        f->vmax = f->r_vmax;
        f->range_initialized = true;
        f->visual_range_override = f->r_override;
        sync_range_entries(f);
    }
    if (f == f->app->cur) { frame_ui_sync(f->app); gtk_widget_queue_draw(f->app->colorbar); }
    gtk_widget_queue_draw(f->area);
}

static int colormap_index(const char *name) {
    for (int i = 0; name && i < N_COLORMAPS; i++) if (!g_ascii_strcasecmp(kColormaps[i].name, name)) return i;
    return 0;
}

static int shape_index(const char *name) {
    for (int i = 0; name && kCatShapeNames[i]; i++) if (!g_ascii_strcasecmp(kCatShapeNames[i], name)) return i;
    return CS_MARK_CIRCLE;
}

static double get_d(GKeyFile *kf, const char *g, const char *k, double def) {
    GError *e = NULL;
    double v = g_key_file_get_double(kf, g, k, &e);
    if (e) { g_error_free(e); return def; }
    return v;
}
static int get_i(GKeyFile *kf, const char *g, const char *k, int def) {
    GError *e = NULL;
    int v = g_key_file_get_integer(kf, g, k, &e);
    if (e) { g_error_free(e); return def; }
    return v;
}
static bool get_b(GKeyFile *kf, const char *g, const char *k, bool def) {
    GError *e = NULL;
    bool v = g_key_file_get_boolean(kf, g, k, &e);
    if (e) { g_error_free(e); return def; }
    return v;
}

bool session_load(AppState *app, const char *path, char *err, size_t n) {
    GKeyFile *kf = g_key_file_new();
    GError *ge = NULL;
    if (!g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, &ge) || !g_key_file_has_group(kf, "session")) {
        snprintf(err, n, "Not a Brewer session: %s", ge ? ge->message : "no [session] section");
        if (ge) g_error_free(ge);
        g_key_file_unref(kf);
        return false;
    }
    const char *S = "session";
    char *sdir = g_path_get_dirname(path);
    int nf = get_i(kf, S, "frames", 0);
    if (nf < 1 || nf > MAX_FRAMES) nf = MAX_FRAMES;

    /* start from one empty frame */
    set_playing(app, false);
    if (app->tile_btn) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->tile_btn), FALSE);
    if (app->blink_btn) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->blink_btn), FALSE);
    while (app->nframes > 1) frame_close(app, &app->frames[app->order[app->nframes - 1]]);
    frame_close(app, &app->frames[app->order[0]]);           /* the last one is just emptied */

    GString *missing = g_string_new(NULL);
    int slot_of[MAX_FRAMES + 1];
    for (int i = 0; i <= MAX_FRAMES; i++) slot_of[i] = -1;
    for (int i = 1; i <= nf; i++) {
        char g[32];
        snprintf(g, sizeof g, "frame%d", i);
        if (!g_key_file_has_group(kf, g)) continue;
        Frame *f = i == 1 ? &app->frames[app->order[0]] : frame_new(app);
        if (!f) break;
        slot_of[i] = f->slot;
        char *file = find_path(kf, g, "file", sdir);
        if (!file) {
            char *p = g_key_file_get_string(kf, g, "file", NULL);
            if (p && p[0]) g_string_append_printf(missing, "\n• %s", p);
            g_free(p);
            continue;
        }
        set_current_frame(app, f);
        open_fits_into_hdu(f, file, MAX(0, get_i(kf, g, "hdu", 0)));
        g_free(file);
        if (!frame_loaded(f)) continue;
        /* display */
        char *cm = g_key_file_get_string(kf, g, "colormap", NULL);
        f->cmap = colormap_index(cm);
        g_free(cm);
        f->stretch = CLAMP(get_i(kf, g, "stretch", f->stretch), 0, N_STRETCHES - 1);
        f->inv = get_b(kf, g, "invert", false);
        f->interval = (guint)CLAMP(get_i(kf, g, "limits", (int)f->interval), 0, IV_CUSTOM);
        f->r_vmin = get_d(kf, g, "vmin", NAN);
        f->r_vmax = get_d(kf, g, "vmax", NAN);
        f->r_override = get_b(kf, g, "limits_dragged", false);
        f->r_range = isfinite(f->r_vmin) && isfinite(f->r_vmax) && f->r_vmax > f->r_vmin &&
                     (f->interval == IV_CUSTOM || f->r_override);
        if (f->interval == IV_CUSTOM && f->r_range) {        /* kept by the loader for every channel */
            f->vmin = f->r_vmin; f->vmax = f->r_vmax; f->range_initialized = true;
        }
        if (f->img.is_rgb) {
            for (int c = 0; c < 3; c++) {
                char k[32];
                gsize len = 0;
                snprintf(k, sizeof k, "rgb%d", c + 1);
                double *v = g_key_file_get_double_list(kf, g, k, &len, NULL);
                if (v && len == 4 && v[1] > v[0]) {
                    f->rgb[c].vmin = v[0]; f->rgb[c].vmax = v[1];
                    f->rgb[c].interval = (guint)CLAMP((int)v[2], 0, IV_CUSTOM);
                    f->rgb[c].stretch = CLAMP((int)v[3], 0, N_STRETCHES - 1);
                    f->rgb[c].range_init = true;
                }
                g_free(v);
                snprintf(k, sizeof k, "rgb%d_on", c + 1);
                f->rgb[c].on = get_b(kf, g, k, true);
            }
        }
        frame_rebuild_lut(f);
        f->r_zoom = get_d(kf, g, "zoom", 1.0);
        f->r_panx = get_d(kf, g, "pan_x", 0.0);
        f->r_pany = get_d(kf, g, "pan_y", 0.0);
        if (!(f->r_zoom > 0)) f->r_zoom = 1.0;
        f->restore_view = true;
        {
            gsize nb = 0;
            double *bm = g_key_file_get_double_list(kf, g, "beam", &nb, NULL);
            if (bm && nb == 3 && bm[0] > 0 && bm[1] > 0) frame_set_manual_beam(f, bm[0], bm[1], bm[2]);
            g_free(bm);
        }
        int stk = get_i(kf, g, "stokes", 1) - 1;
        if (stk > 0) frame_set_stokes(f, stk);
        long ch = get_i(kf, g, "channel", 1) - 1;
        if (ch > 0 && ch < f->img.nslices) request_slice(f, ch);
        /* contours (source frame mapped below) */
        f->cont_on = get_b(kf, g, "contours", false);
        char *lv = g_key_file_get_string(kf, g, "contour_levels", NULL);
        if (lv) {
            snprintf(f->cont_levels_str, sizeof f->cont_levels_str, "%s", lv);
            f->cont_nlev = parse_levels(f->cont_levels_str, f->cont_levels, MAX_CONTOUR_LEVELS);
            g_free(lv);
        }
        f->cont_sigma_user = get_d(kf, g, "contour_sigma", -1.0);
        get_color(kf, g, "contour_color", &f->cont_style.r, &f->cont_style.g, &f->cont_style.b);
        f->cont_style.width = get_d(kf, g, "contour_width", f->cont_style.width);
        f->cont_style.dash = CLAMP(get_i(kf, g, "contour_dash", f->cont_style.dash), 0, 2);
        f->cont_neg_dash = get_b(kf, g, "contour_negative_dashed", true);
        f->cont_levels_gen++;
        /* regions */
        char *rt = g_key_file_get_string(kf, g, "regions", NULL);
        if (rt && rt[0]) {
            char *tmp = NULL;
            int fd = g_file_open_tmp("brewer-regions-XXXXXX.reg", &tmp, NULL);
            if (fd >= 0) {
                close(fd);
                g_file_set_contents(tmp, rt, -1, NULL);
                load_ds9_file(f, tmp);
                regions_history_clear(f);    /* a restored session starts a new history */
                g_remove(tmp);
            }
            g_free(tmp);
        }
        g_free(rt);
        /* catalogs */
        for (int k = 1; k < 100; k++) {
            char cg[64];
            snprintf(cg, sizeof cg, "frame%d.catalog%d", i, k);
            if (!g_key_file_has_group(kf, cg)) break;
            char *cp = find_path(kf, cg, "file", sdir), cerr[300] = "";
            Catalog *c = cp ? catalog_read(cp, cerr, sizeof cerr) : NULL;
            if (!c) {
                char *nm = g_key_file_get_string(kf, cg, "name", NULL);
                g_string_append_printf(missing, "\n• catalog %s%s%s", nm ? nm : "?", cerr[0] ? ": " : " (file not found)", cerr);
                g_free(nm);
                g_free(cp);
                continue;
            }
            g_free(cp);
            char *nm = g_key_file_get_string(kf, cg, "name", NULL), *og = g_key_file_get_string(kf, cg, "origin", NULL);
            if (nm) snprintf(c->name, sizeof c->name, "%s", nm);
            if (og) snprintf(c->origin, sizeof c->origin, "%s", og);
            g_free(nm);
            g_free(og);
            get_color(kf, cg, "color", &c->r, &c->g, &c->b);
            char *sh = g_key_file_get_string(kf, cg, "shape", NULL);
            c->shape = shape_index(sh);
            g_free(sh);
            c->size = CLAMP(get_d(kf, cg, "size", 12.0), 3.0, 80.0);
            c->visible = get_b(kf, cg, "visible", true);
            catalog_attach(f, c);
        }
        /* vectors */
        char vg[48];
        snprintf(vg, sizeof vg, "frame%d.vectors", i);
        if (g_key_file_has_group(kf, vg)) {
            char *ap = find_path(kf, vg, "angles", sdir), *lp = find_path(kf, vg, "lengths", sdir), verr[300] = "";
            if (!ap || !vectors_load_angles(f, ap, verr, sizeof verr)) {
                g_string_append_printf(missing, "\n• vector angles%s%s", verr[0] ? ": " : " (file not found)", verr);
            } else {
                VecOverlay *v = f->vec;
                if (g_key_file_has_key(kf, vg, "lengths", NULL) && (!lp || !vectors_load_lengths(f, lp, verr, sizeof verr)))
                    g_string_append_printf(missing, "\n• vector lengths%s%s", verr[0] ? ": " : " (file not found)", verr);
                char *u = g_key_file_get_string(kf, vg, "unit", NULL);
                v->p.unit = u && !strcmp(u, "deg") ? VU_DEG : u && !strcmp(u, "rad") ? VU_RAD : VU_AUTO;
                g_free(u);
                v->on = get_b(kf, vg, "visible", true);
                v->p.rot = g_key_file_has_key(kf, vg, "rotation", NULL) ? get_d(kf, vg, "rotation", 0)
                         : get_b(kf, vg, "bfield", false) ? 90.0 : 0.0;      /* older sessions */
                v->p.step = CLAMP(get_i(kf, vg, "every", v->p.step), 1, 500);
                v->p.length = get_d(kf, vg, "length", v->p.length);
                v->ref_user = get_d(kf, vg, "scale_value", 0);
                v->p.len_min = get_d(kf, vg, "min_length_value", NAN);
                v->p.sigma_cut = get_d(kf, vg, "min_image_sigma", 0);
                get_color(kf, vg, "color", &v->style.r, &v->style.g, &v->style.b);
                v->style.width = get_d(kf, vg, "width", v->style.width);
                if (strstr(v->status, "radians") && v->p.unit != VU_AUTO) v->status[0] = 0;
                vectors_changed(f);
            }
            g_free(ap);
            g_free(lp);
        }
    }
    /* contour sources, now that every frame has its slot */
    for (int i = 1; i <= nf; i++) {
        char g[32];
        snprintf(g, sizeof g, "frame%d", i);
        if (slot_of[i] < 0) continue;
        Frame *f = &app->frames[slot_of[i]];
        int src = get_i(kf, g, "contour_frame", -1);
        f->cont_src = src >= 1 && src <= nf && slot_of[src] >= 0 && slot_of[src] != f->slot ? slot_of[src] : -1;
        f->cc.valid = false;
    }
    rebuild_contour_src_model(app);

    /* global switches and layout */
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->beam_check), get_b(kf, S, "beam", true));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->grid_check), get_b(kf, S, "grid", false));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->match_scale_check), get_b(kf, S, "match_scale", false));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->match_cmap_check), get_b(kf, S, "match_colormap", false));
    app->lock_wcs = get_b(kf, S, "match_wcs", true);                /* without re-syncing the restored views */
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->lock_check), app->lock_wcs);
    int cur = get_i(kf, S, "current", 1);
    if (cur >= 1 && cur <= nf && slot_of[cur] >= 0) set_current_frame(app, &app->frames[slot_of[cur]]);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->tile_btn), get_b(kf, S, "tile", false));
    frame_ui_sync(app);
    catwin_refresh(app);
    redraw_all(app);

    if (missing->len) {
        snprintf(err, n, "Some files were not found:%s", missing->str);
    }
    g_string_free(missing, TRUE);
    g_free(sdir);
    g_key_file_unref(kf);
    return true;
}

/* ---- toolbar ---- */
static void on_session_save_finish(GObject *src, GAsyncResult *res, gpointer u) {
    AppState *app = u;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path) return;
    if (!g_str_has_suffix(path, ".brewer")) { char *p2 = g_strconcat(path, ".brewer", NULL); g_free(path); path = p2; }
    char err[400] = "";
    if (!session_save(app, path, err, sizeof err)) show_alert(GTK_WINDOW(app->window), "Session not saved", err);
    else {
        char *bn = g_path_get_basename(path), msg[300];
        snprintf(msg, sizeof msg, "Session saved: %s", bn);
        gtk_label_set_text(GTK_LABEL(app->st_hint), msg);
        g_free(bn);
    }
    g_free(path);
}

void on_session_save_clicked(GtkButton *b, gpointer user_data) {
    (void)b;
    AppState *app = user_data;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Save session");
    gtk_file_dialog_set_initial_name(dlg, "session.brewer");
    if (frame_loaded(app->cur)) {
        char *dir = g_path_get_dirname(app->cur->img.filepath);
        GFile *gd = g_file_new_for_path(dir);
        gtk_file_dialog_set_initial_folder(dlg, gd);
        g_object_unref(gd);
        g_free(dir);
    }
    gtk_file_dialog_save(dlg, GTK_WINDOW(app->window), NULL, on_session_save_finish, app);
    g_object_unref(dlg);
}

void session_open(AppState *app, const char *path) {
    char err[1200] = "";
    bool ok = session_load(app, path, err, sizeof err);
    if (!ok) show_alert(GTK_WINDOW(app->window), "Cannot open the session", err);
    else if (err[0]) show_alert(GTK_WINDOW(app->window), "Session opened with missing files", err);
}

static void on_session_open_finish(GObject *src, GAsyncResult *res, gpointer u) {
    AppState *app = u;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!file) return;
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (path) session_open(app, path);
    g_free(path);
}

void on_session_open_clicked(GtkButton *b, gpointer user_data) {
    (void)b;
    AppState *app = user_data;
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Open session");
    static const char *const pats[] = {"*.brewer", NULL};
    GListModel *filters = make_filters("Brewer sessions", pats);
    gtk_file_dialog_set_filters(dlg, filters);
    g_object_unref(filters);
    gtk_file_dialog_open(dlg, GTK_WINDOW(app->window), NULL, on_session_open_finish, app);
    g_object_unref(dlg);
}
