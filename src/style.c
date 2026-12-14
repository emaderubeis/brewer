/* style.c — Line styles (colour, width, dash) and their widgets. */
#include "brewer.h"

/* =========================================================================
 * Line styles (colour, width, dash) for contours and regions, and contour
 * files (DS9 .ctr, plain .lev)
 * ========================================================================= */

void region_default_rgb(RegionRole role, bool print, double *r, double *g, double *b) {
    if (role == ROLE_BACKGROUND) { *r = print ? 0.92 : 1.0; *g = print ? 0.18 : 0.36; *b = print ? 0.18 : 0.36; }
    else { *r = print ? 0.05 : 0.10; *g = print ? 0.85 : 0.95; *b = print ? 0.35 : 0.50; }
}

void region_rgb(const DS9Region *reg, bool print, double *r, double *g, double *b) {
    if (reg->style.has_color) { *r = reg->style.r; *g = reg->style.g; *b = reg->style.b; }
    else region_default_rgb(reg->role, print, r, g, b);
}

double region_width(const DS9Region *reg) {
    return reg->style.width > 0 ? reg->style.width : REG_DEFAULT_WIDTH;
}

/* Dash pattern scaled with the line width; `unit` converts screen px to the
 * target space (1 on screen, 0.5 pt per px in exported figures). */
void apply_dash(cairo_t *cr, int dash, double width, double unit) {
    double s = fmax(1.0, width) * unit;
    if (dash == LS_DASHED) {
        double d[] = {5.0 * s, 3.5 * s};
        cairo_set_dash(cr, d, 2, 0.0);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    } else if (dash == LS_DOTTED) {
        double d[] = {0.0, 2.6 * s};      /* round caps turn zero-length dashes into dots */
        cairo_set_dash(cr, d, 2, 0.0);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    } else {
        cairo_set_dash(cr, NULL, 0, 0.0);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    }
}

/* Style of a contour level: negative levels get a different dash when enabled */
int contour_level_dash(const Frame *t, double level) {
    int d = t->cont_style.dash;
    if (level < 0 && t->cont_neg_dash) return d == LS_DASHED ? LS_DOTTED : LS_DASHED;
    return d;
}

void fmt_hex_color(double r, double g, double b, char *buf, size_t n) {
    snprintf(buf, n, "#%02x%02x%02x", (int)lround(fmin(1, fmax(0, r)) * 255),
             (int)lround(fmin(1, fmax(0, g)) * 255), (int)lround(fmin(1, fmax(0, b)) * 255));
}

/* DS9 colour names and #rrggbb */
bool parse_ds9_color(const char *s, double *r, double *g, double *b) {
    static const struct { const char *n; double r, g, b; } names[] = {
        {"white", 1, 1, 1}, {"black", 0, 0, 0}, {"red", 1, 0, 0}, {"green", 0, 1, 0}, {"blue", 0, 0, 1},
        {"cyan", 0, 1, 1}, {"magenta", 1, 0, 1}, {"yellow", 1, 1, 0}, {"orange", 1, 0.65, 0},
        {"gray", 0.75, 0.75, 0.75}, {"grey", 0.75, 0.75, 0.75},
    };
    if (s[0] == '#') {
        unsigned v = 0;
        int len = 0;
        while (g_ascii_isxdigit(s[1 + len])) len++;
        if (len != 6 && len != 3) return false;
        v = (unsigned)strtoul(s + 1, NULL, 16);
        if (len == 3) { *r = ((v >> 8) & 15) / 15.0; *g = ((v >> 4) & 15) / 15.0; *b = (v & 15) / 15.0; }
        else { *r = ((v >> 16) & 255) / 255.0; *g = ((v >> 8) & 255) / 255.0; *b = (v & 255) / 255.0; }
        return true;
    }
    for (size_t i = 0; i < G_N_ELEMENTS(names); i++)
        if (!g_ascii_strncasecmp(s, names[i].n, strlen(names[i].n)) && !g_ascii_isalnum(s[strlen(names[i].n)])) {
            *r = names[i].r; *g = names[i].g; *b = names[i].b;
            return true;
        }
    return false;
}

/* value of `key=` in a DS9 property string ("color=red width=2 dash=1 dashlist=8 3") */
static bool ds9_prop(const char *s, const char *key, char *out, size_t n) {
    size_t kl = strlen(key);
    for (const char *p = s; (p = strstr(p, key)); p += kl) {
        if (p != s && (g_ascii_isalnum(p[-1]) || p[-1] == '_')) continue;
        if (p[kl] != '=') continue;
        const char *v = p + kl + 1;
        size_t i = 0;
        if (*v == '{' || *v == '"') {
            char close = *v == '{' ? '}' : '"';
            v++;
            while (v[i] && v[i] != close && i + 1 < n) { out[i] = v[i]; i++; }
        } else if (!strcmp(key, "dashlist")) {      /* two numbers */
            while (v[i] && (g_ascii_isdigit(v[i]) || v[i] == ' ' || v[i] == '.') && i + 1 < n) { out[i] = v[i]; i++; }
        } else {
            while (v[i] && !g_ascii_isspace(v[i]) && v[i] != ')' && i + 1 < n) { out[i] = v[i]; i++; }
        }
        out[i] = 0;
        g_strstrip(out);
        return true;
    }
    return false;
}

/* Fills style from DS9 properties; returns true if any style key was present. */
bool ds9_parse_style(const char *props, LineStyle *st) {
    char v[64];
    bool any = false;
    if (ds9_prop(props, "color", v, sizeof(v)) && parse_ds9_color(v, &st->r, &st->g, &st->b)) {
        st->has_color = true;
        any = true;
    }
    if (ds9_prop(props, "width", v, sizeof(v))) {
        double w = g_ascii_strtod(v, NULL);
        if (w > 0 && w < 50) { st->width = w; any = true; }
    }
    if (ds9_prop(props, "dash", v, sizeof(v))) {
        bool on = !strcmp(v, "1") || !g_ascii_strcasecmp(v, "yes");
        st->dash = LS_SOLID;
        if (on) {
            st->dash = LS_DASHED;
            char dl[64];
            if (ds9_prop(props, "dashlist", dl, sizeof(dl)) && g_ascii_strtod(dl, NULL) <= 2.0) st->dash = LS_DOTTED;
        }
        any = true;
    }
    return any;
}

/* " color=#rrggbb width=2 dash=1 dashlist=8 3" */
void ds9_style_props(const LineStyle *st, double r, double g, double b, double width, char *buf, size_t n) {
    char col[16];
    fmt_hex_color(r, g, b, col, sizeof(col));
    int w = (int)lround(fmax(1.0, width));
    if (st->dash == LS_DASHED) snprintf(buf, n, "color=%s width=%d dash=1 dashlist=8 3", col, w);
    else if (st->dash == LS_DOTTED) snprintf(buf, n, "color=%s width=%d dash=1 dashlist=1 3", col, w);
    else snprintf(buf, n, "color=%s width=%d", col, w);
}

/* ------------------------------------------------------- style widgets */

const char *const kDashNames[] = {"Solid", "Dashed", "Dotted", NULL};

GtkWidget *color_button_new(void) {
    GtkColorDialog *cd = gtk_color_dialog_new();
    gtk_color_dialog_set_with_alpha(cd, FALSE);
    GtkWidget *b = gtk_color_dialog_button_new(cd);
    gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
    return b;
}

void color_button_set(GtkWidget *b, double r, double g, double bl) {
    GdkRGBA c = {(float)r, (float)g, (float)bl, 1.0f};
    gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(b), &c);
}

static void color_button_get(GtkWidget *b, double *r, double *g, double *bl) {
    const GdkRGBA *c = gtk_color_dialog_button_get_rgba(GTK_COLOR_DIALOG_BUTTON(b));
    *r = c->red; *g = c->green; *bl = c->blue;
}

GtkWidget *width_spin_new(double def) {
    GtkWidget *s = gtk_spin_button_new_with_range(0.5, 8.0, 0.5);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), def);
    gtk_widget_set_tooltip_text(s, "Line width (screen pixels; half of it in points in exported figures)");
    return s;
}

GtkWidget *style_row(GtkWidget *color, GtkWidget *width, GtkWidget *dash) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(row), color);
    gtk_box_append(GTK_BOX(row), width);
    gtk_widget_set_hexpand(dash, TRUE);
    gtk_box_append(GTK_BOX(row), dash);
    return row;
}

/* contours */
void contour_ui_sync(AppState *app) {
    Frame *f = app->cur;
    if (!f) return;
    bool was = app->ui_syncing;
    app->ui_syncing = true;
    color_button_set(app->cont_color_btn, f->cont_style.r, f->cont_style.g, f->cont_style.b);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->cont_width_spin),
                              f->cont_style.width > 0 ? f->cont_style.width : CONT_DEFAULT_WIDTH);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(app->cont_dash_dd), (guint)f->cont_style.dash);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->cont_negdash_check), f->cont_neg_dash);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(app->cont_check), f->cont_on);
    gtk_editable_set_text(GTK_EDITABLE(app->cont_levels_entry), f->cont_levels_str);
    if (f->cont_sigma_user > 0) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%.6g", f->cont_sigma_user);
        gtk_editable_set_text(GTK_EDITABLE(app->cont_sigma_entry), buf);
    } else gtk_editable_set_text(GTK_EDITABLE(app->cont_sigma_entry), "");
    app->ui_syncing = was;
}

void on_cont_style_changed(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    (void)obj; (void)pspec;
    AppState *app = user_data;
    if (app->ui_syncing || !app->cur) return;
    Frame *f = app->cur;
    color_button_get(app->cont_color_btn, &f->cont_style.r, &f->cont_style.g, &f->cont_style.b);
    f->cont_style.has_color = true;
    f->cont_style.width = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->cont_width_spin));
    f->cont_style.dash = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(app->cont_dash_dd));
    f->cont_neg_dash = gtk_check_button_get_active(GTK_CHECK_BUTTON(app->cont_negdash_check));
    gtk_widget_queue_draw(f->area);
}
void on_cont_width_changed(GtkSpinButton *s, gpointer u) { (void)s; on_cont_style_changed(NULL, NULL, u); }
void on_cont_negdash_toggled(GtkCheckButton *c, gpointer u) { (void)c; on_cont_style_changed(NULL, NULL, u); }

/* regions: the controls show the selected region's style; changes apply to it
 * and become the style of newly drawn regions */
static DS9Region *selected_reg(AppState *app) {
    Frame *f = app->cur;
    return (f && f->selected_region >= 0 && f->selected_region < f->num_regions) ? &f->regions[f->selected_region] : NULL;
}

void region_style_ui_sync(AppState *app) {
    if (!app->reg_color_btn) return;
    DS9Region *r = selected_reg(app);
    LineStyle st = r ? r->style : app->reg_new_style;
    double cr, cg, cb;
    if (st.has_color) { cr = st.r; cg = st.g; cb = st.b; }
    else region_default_rgb(r ? r->role : ROLE_SOURCE, false, &cr, &cg, &cb);
    bool was = app->ui_syncing;
    app->ui_syncing = true;
    color_button_set(app->reg_color_btn, cr, cg, cb);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->reg_width_spin), st.width > 0 ? st.width : REG_DEFAULT_WIDTH);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(app->reg_dash_dd), (guint)st.dash);
    app->ui_syncing = was;
}

static void reg_style_from_widgets(AppState *app, LineStyle *st, int what) {
    if (what == 0) {
        color_button_get(app->reg_color_btn, &st->r, &st->g, &st->b);
        st->has_color = true;
    } else if (what == 1) st->width = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->reg_width_spin));
    else st->dash = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(app->reg_dash_dd));
}

/* what: 0 colour, 1 width, 2 dash — only the property that changed is applied */
static void reg_style_changed(AppState *app, int what) {
    if (app->ui_syncing) return;
    DS9Region *r = selected_reg(app);
    if (r) regions_checkpoint_kind(app->cur, UNDO_STYLE);
    if (r) reg_style_from_widgets(app, &r->style, what);
    reg_style_from_widgets(app, &app->reg_new_style, what);
    if (app->cur) gtk_widget_queue_draw(app->cur->area);
}
void on_reg_color_changed(GObject *o, GParamSpec *ps, gpointer u) { (void)o; (void)ps; reg_style_changed(u, 0); }
void on_reg_width_changed(GtkSpinButton *s, gpointer u) { (void)s; reg_style_changed(u, 1); }
void on_reg_dash_changed(GObject *o, GParamSpec *ps, gpointer u) { (void)o; (void)ps; reg_style_changed(u, 2); }

void on_reg_style_reset(GtkButton *b, gpointer u) {
    (void)b;
    AppState *app = u;
    DS9Region *r = selected_reg(app);
    LineStyle def = {0};
    if (r) regions_checkpoint(app->cur);
    if (r) r->style = def;
    app->reg_new_style = def;
    region_style_ui_sync(app);
    if (app->cur) gtk_widget_queue_draw(app->cur->area);
}

void on_reg_style_all(GtkButton *b, gpointer u) {
    (void)b;
    AppState *app = u;
    Frame *f = app->cur;
    if (!f) return;
    DS9Region *r = selected_reg(app);
    LineStyle st = r ? r->style : app->reg_new_style;
    if (f->num_regions) regions_checkpoint(f);
    for (int i = 0; i < f->num_regions; i++) f->regions[i].style = st;
    gtk_widget_queue_draw(f->area);
}

