# Brewer - Basic Radio viEWER

A FITS image viewer made for radio astronomical images, in the spirit of ds9: images and cubes, regions with
fluxes and statistics, contours, spectra and profiles, HiPS surveys, RGB composites and
publication figures.

## Build (macOS)

```sh
brew install gtk4 cfitsio pkg-config
make                  # → ./brewer
./brewer image.fits   # one or more files; each opens in its own tile
```

Options:

| Command | What it does |
|---|---|
| `make -j8` | build in parallel |
| `make OPENMP=1` | multithreaded rendering and statistics (needs `brew install libomp`) |
| `make test` | run the checks in `tests/` |
| `make app` | build `Brewer.app`; with an icon: `make app ICON=logo.png` |
| `make install` | copy `brewer` to `/usr/local/bin` (`PREFIX=…` to change) |
| `make clean` | remove the build files |

Without make, the whole program also builds with one command:

```sh
cc -O2 -o brewer src/unity.c $(pkg-config --cflags --libs gtk4 cfitsio) -lcurl -lm
```

The same works on Linux with the GTK 4 (≥ 4.10), CFITSIO and libcurl development packages.

## Using it

See [docs/guide.md](docs/guide.md) for a short guide to the tools, region files and the
definitions used in the statistics.

Settings (`settings.ini`) and downloaded HiPS tiles are kept in a `brewer` folder inside your
user configuration and cache folders (`~/.config` and `~/.cache` on most systems). The
`emaviewer` folders of earlier versions are renamed on the first start, so nothing is lost.

## Source layout

Every `.c` file in `src/` includes only `brewer.h`, which holds the shared data structures
and includes the header of each module. A module's `.h` file lists what it offers to the
others, with a short comment per function.

| Area | Files |
|---|---|
| FITS and data | `fits` (header), `loader` (background plane loading, cache), `stats` (per-plane statistics, clipped rms) |
| Coordinates | `wcs` (TAN/SIN projections, spectral axis), `coords` (ICRS, FK5, FK4, Galactic) |
| Display | `colormap`, `render` (viewport rendering), `rgb` (colour composites), `canvas` (drawing, mouse, keys) |
| Regions | `regions` (geometry, photometry), `regfile` (DS9 .reg files), `style` (colours, widths, dashes) |
| Contours | `contours` (levels, tracing, .ctr/.lev files) |
| Windows | `layout`, `panel`, `callbacks`, `frames`, `export`, `plot`, `win_spectrum`, `win_profile`, `win_lineprof`, `win_hips`, `win_rgb`, `dlg_region` |
| Other | `hips` (HiPS download and cutouts), `settings`, `util`, `main` |

`tests/test_core.c` checks coordinates, projections, HEALPix indices and statistics against
values computed with astropy (`tests/make_reference.py`), plus file compatibility.
