/* loader.h — Background plane loader, per-frame plane cache and display range. */
#pragma once

gint cmp_requests(gconstpointer a, gconstpointer b, gpointer ud);

gpointer slice_worker_main(gpointer user_data);

CacheEntry *cache_find(Frame *f, long slice);

void cache_clear(Frame *f);

void push_request(Frame *f, long slice, bool primary);

/* Match scale: copy the display limits of `src` to every other frame */
void match_range_from(Frame *src);

void apply_interval(Frame *f);

void update_cube_labels(Frame *f);

void request_slice(Frame *f, long slice);
/* Show Stokes plane s (index along the Stokes axis) when the Stokes axis is not the channel axis */
void frame_set_stokes(Frame *f, int s);
const char *stokes_name(int code, char *buf, size_t n);   /* "I", "Q", "RR", … */
