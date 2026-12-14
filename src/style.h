/* style.h — Line styles (colour, width, dash) and their widgets. */
#pragma once

void region_default_rgb(RegionRole role, bool print, double *r, double *g, double *b);

void region_rgb(const DS9Region *reg, bool print, double *r, double *g, double *b);

double region_width(const DS9Region *reg);

/* Dash pattern scaled with the line width; `unit` converts screen px to the
 * target space (1 on screen, 0.5 pt per px in exported figures). */
void apply_dash(cairo_t *cr, int dash, double width, double unit);

/* Style of a contour level: negative levels get a different dash when enabled */
int contour_level_dash(const Frame *t, double level);

/* Fills style from DS9 properties; returns true if any style key was present. */
bool ds9_parse_style(const char *props, LineStyle *st);

/* " color=#rrggbb width=2 dash=1 dashlist=8 3" */
void ds9_style_props(const LineStyle *st, double r, double g, double b, double width, char *buf, size_t n);

extern const char *const kDashNames[];

GtkWidget *color_button_new(void);

void color_button_set(GtkWidget *b, double r, double g, double bl);

GtkWidget *width_spin_new(double def);

GtkWidget *style_row(GtkWidget *color, GtkWidget *width, GtkWidget *dash);

/* contours */
void contour_ui_sync(AppState *app);

void on_cont_style_changed(GObject *obj, GParamSpec *pspec, gpointer user_data);

void on_cont_width_changed(GtkSpinButton *s, gpointer u);

void on_cont_negdash_toggled(GtkCheckButton *c, gpointer u);

void region_style_ui_sync(AppState *app);

void on_reg_color_changed(GObject *o, GParamSpec *ps, gpointer u);

void on_reg_width_changed(GtkSpinButton *s, gpointer u);

void on_reg_dash_changed(GObject *o, GParamSpec *ps, gpointer u);

void on_reg_style_reset(GtkButton *b, gpointer u);

void on_reg_style_all(GtkButton *b, gpointer u);

/* "#rrggbb" */
void fmt_hex_color(double r, double g, double b, char *buf, size_t n);

/* DS9 colour: a name (red, green, cyan, …) or #rrggbb */
bool parse_ds9_color(const char *s, double *r, double *g, double *b);
