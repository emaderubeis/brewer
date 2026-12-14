/* undo.c — Undo / redo of region changes, per frame: snapshots of the region list
 * taken before each change (drawing, moving, editing, deleting, role, style, loading). */
#include "brewer.h"

#define MAX_UNDO 50

typedef struct {
    DS9Region *r;
    int n, sel;
} RegSnap;

static DS9Region region_dup(const DS9Region *r) {
    DS9Region c = *r;
    c.poly_x = c.poly_y = NULL;
    if (r->poly_n > 0 && r->poly_x && r->poly_y) {
        size_t sz = sizeof(double) * (size_t)r->poly_n;
        c.poly_x = malloc(sz);
        c.poly_y = malloc(sz);
        if (c.poly_x && c.poly_y) { memcpy(c.poly_x, r->poly_x, sz); memcpy(c.poly_y, r->poly_y, sz); }
        else { free(c.poly_x); free(c.poly_y); c.poly_x = c.poly_y = NULL; c.poly_n = 0; }
    }
    return c;
}

static RegSnap *snap_take(const Frame *f) {
    RegSnap *s = g_new0(RegSnap, 1);
    s->n = f->num_regions;
    s->sel = f->selected_region;
    s->r = g_new(DS9Region, MAX(1, s->n));
    for (int i = 0; i < s->n; i++) s->r[i] = region_dup(&f->regions[i]);
    return s;
}

static void snap_free(gpointer p) {
    RegSnap *s = p;
    if (!s) return;
    for (int i = 0; i < s->n; i++) { free(s->r[i].poly_x); free(s->r[i].poly_y); }
    g_free(s->r);
    g_free(s);
}

/* Replace the frame's regions by the snapshot's (which is consumed) */
static void snap_apply(Frame *f, RegSnap *s) {
    clear_regions(f);
    if (s->n > f->cap_regions) {
        DS9Region *nr = realloc(f->regions, (size_t)s->n * sizeof(DS9Region));
        if (!nr) { snap_free(s); return; }
        f->regions = nr;
        f->cap_regions = s->n;
    }
    if (s->n) memcpy(f->regions, s->r, (size_t)s->n * sizeof(DS9Region));   /* polygons move over */
    f->num_regions = s->n;
    f->selected_region = s->sel < s->n ? s->sel : s->n - 1;
    g_free(s->r);
    g_free(s);
    for (int i = 0; i < f->num_regions; i++) region_prepare(&f->regions[i]);
}

static void stack_push(GPtrArray **a, RegSnap *s) {
    if (!*a) *a = g_ptr_array_new_with_free_func(snap_free);
    if ((*a)->len >= MAX_UNDO) g_ptr_array_remove_index(*a, 0);     /* the oldest goes */
    g_ptr_array_add(*a, s);
}

static RegSnap *stack_pop(GPtrArray *a) {
    if (!a || !a->len) return NULL;
    return g_ptr_array_steal_index(a, a->len - 1);
}

void regions_checkpoint_kind(Frame *f, int kind) {
    gint64 now = g_get_monotonic_time();
    if (kind != UNDO_PLAIN && kind == f->undo_last_kind && now - f->undo_last_time < 1500000 && f->undo && f->undo->len) {
        f->undo_last_time = now;             /* one step for a run of the same edit (spin button clicks) */
        return;
    }
    stack_push(&f->undo, snap_take(f));
    if (f->redo) g_ptr_array_set_size(f->redo, 0);
    f->undo_last_kind = kind;
    f->undo_last_time = now;
    if (f == f->app->cur) undo_ui_sync(f->app);
}

void regions_checkpoint(Frame *f) { regions_checkpoint_kind(f, UNDO_PLAIN); }

/* A gesture that changed nothing (a click on a region): forget its checkpoint */
void regions_checkpoint_drop(Frame *f) {
    snap_free(stack_pop(f->undo));
    f->undo_last_kind = UNDO_PLAIN;
    if (f == f->app->cur) undo_ui_sync(f->app);
}

void regions_history_clear(Frame *f) {
    if (f->undo) g_ptr_array_free(f->undo, TRUE);
    if (f->redo) g_ptr_array_free(f->redo, TRUE);
    f->undo = f->redo = NULL;
    f->undo_last_kind = UNDO_PLAIN;
    if (f->app && f == f->app->cur) undo_ui_sync(f->app);
}

static void after_restore(Frame *f) {
    AppState *app = f->app;
    f->undo_last_kind = UNDO_PLAIN;
    if (f->data) recalc_fluxes(f);
    else if (f == app->cur) refresh_region_list(app);
    if (f == app->cur) {
        region_style_ui_sync(app);
        lprof_refresh(app);
        undo_ui_sync(app);
    }
    gtk_widget_queue_draw(f->area);
}

bool regions_undo(Frame *f) {
    RegSnap *s = stack_pop(f->undo);
    if (!s) return false;
    stack_push(&f->redo, snap_take(f));
    snap_apply(f, s);
    after_restore(f);
    return true;
}

bool regions_redo(Frame *f) {
    RegSnap *s = stack_pop(f->redo);
    if (!s) return false;
    stack_push(&f->undo, snap_take(f));
    snap_apply(f, s);
    after_restore(f);
    return true;
}

void undo_ui_sync(AppState *app) {
    Frame *f = app->cur;
    if (!app->undo_btn) return;
    gtk_widget_set_sensitive(app->undo_btn, f && f->undo && f->undo->len > 0);
    gtk_widget_set_sensitive(app->redo_btn, f && f->redo && f->redo->len > 0);
}

static gboolean on_undo_shortcut(GtkWidget *w, GVariant *args, gpointer u) {
    (void)w; (void)args;
    AppState *app = u;
    if (app->cur && !app->is_moving && !app->is_drawing) regions_undo(app->cur);
    return TRUE;
}

static gboolean on_redo_shortcut(GtkWidget *w, GVariant *args, gpointer u) {
    (void)w; (void)args;
    AppState *app = u;
    if (app->cur && !app->is_moving && !app->is_drawing) regions_redo(app->cur);
    return TRUE;
}

void on_undo_clicked(GtkButton *b, gpointer u) { (void)b; on_undo_shortcut(NULL, NULL, u); }
void on_redo_clicked(GtkButton *b, gpointer u) { (void)b; on_redo_shortcut(NULL, NULL, u); }

/* Ctrl/⌘+Z, Shift+Ctrl/⌘+Z and Ctrl+Y on the main window (text fields keep their own undo) */
void undo_install_shortcuts(AppState *app) {
    GtkEventController *sc = gtk_shortcut_controller_new();
    gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(sc),
        gtk_shortcut_new(gtk_shortcut_trigger_parse_string("<Control>z|<Meta>z"),
                         gtk_callback_action_new(on_undo_shortcut, app, NULL)));
    gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(sc),
        gtk_shortcut_new(gtk_shortcut_trigger_parse_string("<Control><Shift>z|<Meta><Shift>z|<Control>y"),
                         gtk_callback_action_new(on_redo_shortcut, app, NULL)));
    gtk_widget_add_controller(app->window, sc);
}
