# Brewer

A FITS image viewer for radio astronomy, in the spirit of ds9: images and cubes, regions with
fluxes and statistics, contours, polarization vectors, spectra and profiles, HiPS surveys, RGB composites and
publication figures.

This FITS viewer is made using Claude under specific instructions of a wannabe radio astronomer.

## Build

Brewer needs GTK 4.10 or newer, CFITSIO, WCSLIB, libcurl and pkg-config.

### macOS

```sh
brew install gtk4 cfitsio wcslib pkg-config
make                  # → ./brewer
./brewer image.fits   # one or more files; each opens in its own tile
```

### Linux

Install the compiler and the development packages, then build the same way:

```sh
# Ubuntu 24.04 or later, Debian 13 or later
sudo apt install build-essential pkg-config libgtk-4-dev libcfitsio-dev wcslib-dev libcurl4-openssl-dev
# Fedora
sudo dnf install gcc make pkgconf gtk4-devel cfitsio-devel wcslib-devel libcurl-devel
# Arch
sudo pacman -S base-devel pkgconf gtk4 cfitsio wcslib curl

make
./brewer image.fits
```

Check the GTK version with `pkg-config --modversion gtk4`. Ubuntu 22.04, Debian 12 and
RHEL/Rocky 9 ship an older GTK 4 and cannot build Brewer.

#### Without administrator rights (e.g. a cluster node)

First check whether the libraries are already there, often as modules:
`module avail gtk` (then `module load …`). Otherwise install them in your home folder
from conda-forge, with any conda (Miniforge, micromamba, …):

```sh
conda create -n brewer -c conda-forge gtk4 cfitsio wcslib libcurl pkg-config make c-compiler
conda activate brewer
make
./brewer image.fits      # needs a display: ssh -X, or a remote desktop (VNC, Open OnDemand)
```

The compiler from conda-forge makes `brewer` find the libraries without `LD_LIBRARY_PATH`.

To start Brewer from the applications menu, run `sudo make install`. Then save this as
`~/.local/share/applications/brewer.desktop`:

```ini
[Desktop Entry]
Type=Application
Name=Brewer
Comment=FITS viewer for radio astronomy
Exec=brewer %F
Terminal=false
Categories=Science;Astronomy;
MimeType=image/fits;application/fits;
```

You can then choose Brewer in the file manager's "Open with" menu for `.fits` files.

### Options

| Command | What it does |
|---|---|
| `make -j8` | build in parallel |
| `make OPENMP=1` | multithreaded rendering and statistics (macOS: `brew install libomp`; Linux: nothing to install) |
| `make test` | run the checks in `tests/` |
| `make app` | macOS only: build `Brewer.app`; with an icon: `make app ICON=brewer_icon.png` |
| `make install` | copy `brewer` to `/usr/local/bin` (`PREFIX=…` to change) |
| `make clean` | remove the build files |

Without make, the whole program also builds with one command, on both systems:

```sh
cc -O2 -o brewer src/unity.c $(pkg-config --cflags --libs gtk4 cfitsio wcslib libcurl) -lm
```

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
| FITS and data | `fits` (header, image HDUs), `loader` (background plane loading, cache, Stokes), `stats` (per-plane statistics, clipped rms), `beam` (units, beams, flux scaling) |
| Coordinates | `wcs` (projections with WCSLIB, sky frames, spectral axis), `coords` (ICRS, FK5, FK4, Galactic) |
| Display | `colormap`, `render` (viewport rendering), `rgb` (colour composites), `canvas` (drawing, mouse, keys) |
| Regions | `regions` (geometry, photometry), `regfile` (DS9 .reg files), `style` (colours, widths, dashes), `undo` |
| Contours and vectors | `contours` (levels, tracing, .ctr/.lev files), `vectors` (angle maps, e.g. polarization) |
| Source fitting | `gfit` (elliptical Gaussians, Levenberg–Marquardt, deconvolution, Condon errors), `win_gfit` (window) |
| Catalogs | `catalog` (CSV/TSV, VOTable and FITS tables, markers), `win_catalog` (window, VizieR) |
| Sessions | `session` (save and restore the whole view) |
| Windows | `layout`, `panel`, `callbacks`, `frames`, `export`, `plot`, `win_spectrum`, `win_profile`, `win_lineprof`, `win_hips`, `win_rgb`, `dlg_region`, `dlg_beam`, `dlg_hdu` |
| Other | `hips` (HiPS download and cutouts), `settings`, `util`, `main` |

`tests/test_core.c` checks coordinates, projections, sky frames, HEALPix indices and statistics
against values computed with astropy (`tests/make_reference.py`, `tests/reference_wcs.h`). It also
checks units and beams, the catalog readers (binary VOTables included) and file compatibility.
