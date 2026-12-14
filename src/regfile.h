/* regfile.h — Region list management and DS9 .reg files. */
#pragma once

void add_region(Frame *f, DS9Region reg);

void clear_regions(Frame *f);

void load_ds9_file(Frame *f, const char *filepath);

void save_ds9_file(const Frame *f, const char *filepath);

/* DS9 text={…}: copy to out and blank it in line */
bool ds9_take_text(char *line, char *out, size_t n);

/* Name shown for a region: its name, or "#3 circle" if it has none */
const char *region_label(const Frame *f, const DS9Region *r, char *buf, size_t n);

/* Safe file-name stem from a region label */
void region_file_stem(const char *label, char *buf, size_t n);

/* DS9 file in pixel coordinates (image_coords) or, with a WCS, in fk5 */
void save_ds9_file_ex(const Frame *f, const char *filepath, bool image_coords);
