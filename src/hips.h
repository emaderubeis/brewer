/* hips.h — HiPS: HEALPix, tile download and cache, cutouts on the frame grid. */
#pragma once

bool hips_beam_for(const char *id, double *bmaj, double *bmin, double *bpa);

char *hips_cache_dir(const char *sub);

char *hips_sanitize(const char *s);

GPtrArray *hips_parse_list(const char *txt, size_t len);

GPtrArray *hips_builtin_list(void);

gpointer hips_list_thread(gpointer u);

gpointer hips_thread(gpointer u);

void hips_job_free(HipsJob *j);

/* Output grid: the source frame's pixel grid over the current view (or the whole
 * image), binned by an integer factor if it exceeds HIPS_MAX_SIDE. */
bool hips_grid(const Frame *f, bool whole, FITSImage *o, int *bin);
