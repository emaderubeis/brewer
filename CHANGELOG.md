# Changelog

## 2026-12-18 — region window, overlay windows, Gaussian fit
- The region window holds the region's tools: **Spectrum…** (cubes), **Profile…** (annulus or
  line) and **Fit Gaussian…**. Double-clicking a line now opens it too.
- **Contours…** and **Vectors…** are windows opened from the top bar; the side tab is now
  **Display**.
- Gaussian fitting of 1–3 components (+ background): position, peak, flux, size and PA with
  Condon (1997) errors, size deconvolved from the beam, ellipses drawn on the image, regions,
  copy and CSV.

## 2026-12-14 (2) — vectors
- Vector overlays from an angle map (e.g. polarization angle): orientation from the angle map's
  own WCS, so it can be on another grid; degrees or radians; angle convention and rotation
  offset as in CARTA and casaviewer (90° for B fields); lengths from a
  second map with a scale bar; masks on that map or on the image (σ); in figures and sessions.
- The Display panel scrolls on small screens.

## 2026-12-14 — coordinates, beams, Stokes, extensions, undo
- WCSLIB (now required) for every projection, NCP, PV parameters and the SIP/TPV distortions.
- Sky frames from RADESYS/EQUINOX: FK5 and FK4 at any equinox (B1950 images are no longer read
  as ICRS), FK4-NO-E, ecliptic, supergalactic. HiPS cutouts and RGB composites keep the WCS.
- Beams and units: no more assumed Jy/beam or one pixel per beam; Jy/pixel, Jy/sr, MJy/sr…;
  CASA per-channel beams; a beam can be set by hand.
- Stokes menu for cubes with a spectral and a Stokes axis.
- Multi-extension FITS: choose the image, or open them all.
- Binary VOTables (BINARY, BINARY2).
- Undo / redo for regions.
- The coordinate grid works on all-sky maps.

## 2026-12-07 (2) — sessions, catalogs, grid
- Sessions: save and reopen frames, display settings, contours, regions and catalogs (`.brewer`).
- Catalogs:
  - read CSV/TSV, VOTable and FITS tables, or query VizieR (IDIA mirror first, then CDS and CfA);
  - markers with their own colour, shape and size;
  - click a marker to see all the columns of that source.
- On-screen coordinate grid (`g`).
- Turbo colormap.
- Region names:
  - optional ("Name new regions"); unnamed regions show as "#3 circle";
  - saved and read as DS9 `text={…}`;
  - regions read from a file without a name stay unnamed.
- Region files in pixel coordinates are written with 4 decimals.

## 2026-12-07 — Brewer
- Renamed from EMAviewer. Settings and caches move to `brewer` folders automatically; `.ctr`
  files and RGB cubes written by EMAviewer are still read.
- Source split into modules (`src/`), with a Makefile, `make test` and a one-file build (`src/unity.c`).
- Spectrum, radial-profile and line-profile windows share one plotting module.

## 2026-12-06 — EMAviewer
- Line regions with a profile window (width, interpolation, hover marker, PDF/PNG/CSV).
- Region dialog: exact centre and size in ICRS, FK5, FK4, Galactic or pixels.

## Earlier
Annulus regions and radial profiles; RGB composites and colour HiPS; HiPS cutouts; contour
`.ctr` files and line styles; matched scales and colormaps; region spectra and statistics;
the macOS app script.
