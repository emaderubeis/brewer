/* regfile.h — Region list management and DS9 .reg files. */
#pragma once

void add_region(Frame *f, DS9Region reg);

void clear_regions(Frame *f);

void load_ds9_file(Frame *f, const char *filepath);

void save_ds9_file(const Frame *f, const char *filepath);
