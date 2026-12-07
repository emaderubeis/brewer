# Changelog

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
