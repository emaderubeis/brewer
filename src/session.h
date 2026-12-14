/* session.h — Session files: frames, display settings, contours, regions and catalogs in one file. */
#pragma once

/* Write / read a session (.brewer, INI text). session_load fills err with a list of
 * missing files when it succeeds only partly. */
bool session_save(AppState *app, const char *path, char *err, size_t n);
bool session_load(AppState *app, const char *path, char *err, size_t n);

/* Open a session and report problems in a dialog */
void session_open(AppState *app, const char *path);

/* Zoom, pan and limits of a restored frame, applied when its first plane arrives */
void session_apply_view(Frame *f);

void on_session_save_clicked(GtkButton *b, gpointer user_data);
void on_session_open_clicked(GtkButton *b, gpointer user_data);
