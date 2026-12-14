/* catalog.h — Source catalogs: reading CSV/TSV, VOTable and FITS tables, positions, markers. */
#pragma once

extern const char *const kCatShapeNames[];

/* Read a table file (CSV/TSV/plain text, VOTable, FITS table); NULL with a message in err */
Catalog *catalog_read(const char *path, char *err, size_t n);

void catalog_free(Catalog *c);

/* Cell text (NULL when empty) */
const char *catalog_cell(const Catalog *c, long row, int col);

/* Name of a row (its name/ID column), else "row N" */
const char *catalog_row_label(const Catalog *c, long row, char *buf, size_t n);

/* Add to / remove from a frame (the frame owns its catalogs) */
void catalog_attach(Frame *f, Catalog *c);
void catalog_remove(Frame *f, int idx);
void catalogs_clear(Frame *f);

/* Rows that fall on the frame's image */
long catalog_count_on_image(Frame *f, Catalog *c);

/* Markers of the visible catalogs */
void catalogs_draw(cairo_t *cr, Frame *f, int W, int H);

/* Nearest marker to a screen position */
bool catalogs_hit(Frame *f, double sx, double sy, int *cat, long *row);

bool catalog_write_csv(const Catalog *c, const char *path);
