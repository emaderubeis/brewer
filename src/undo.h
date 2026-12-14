/* undo.h — Undo / redo of region changes, per frame. */
#pragma once

enum { UNDO_PLAIN = 0, UNDO_STYLE };    /* UNDO_STYLE: quick repeats make one step */

void regions_checkpoint(Frame *f);                  /* call before changing the regions */
void regions_checkpoint_kind(Frame *f, int kind);
void regions_checkpoint_drop(Frame *f);             /* the change did not happen */
void regions_history_clear(Frame *f);
bool regions_undo(Frame *f);
bool regions_redo(Frame *f);
void undo_ui_sync(AppState *app);                   /* Undo / Redo button sensitivity */
void undo_install_shortcuts(AppState *app);
void on_undo_clicked(GtkButton *b, gpointer app);
void on_redo_clicked(GtkButton *b, gpointer app);
