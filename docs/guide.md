# Brewer guide

## Images, cubes and frames

- **Open…** loads a FITS image or cube into the current frame. Files given on the command line
  each open in their own frame.
- **Several images in one file** (extensions): Brewer asks which one to open, or opens them all in
  new frames. `file.fits[2]` or `file.fits[SCI]` opens that extension directly.
- **Frames:** `+` adds a frame, `×` closes it, `‹ ›` (or Tab) switches between frames.
  **Tile** shows all frames side by side, **Blink** cycles through them.
- **Match WCS** keeps the frames on the same sky position and zoom. **Match scale** and
  **Match colormap** share the display limits and colormap between frames.
- **Cubes:** use the channel slider, `← →` (one channel), `↑ ↓` (ten channels), and Space to play.
  When a cube has both a spectral and a Stokes axis, the **Stokes** menu next to the slider chooses
  I, Q, U or V.

| Mouse / key | Action |
|---|---|
| Drag (Pan tool), middle-drag | pan |
| Scroll, pinch, `+ −` | zoom; `f` fit, `1` one-to-one |
| Right-drag | ↔ shifts the level, ↕ changes the contrast |
| `c` | contours on/off |
| `g` | coordinate grid on/off |
| `v` | vectors on/off |
| Delete | delete the selected region |
| Ctrl+Z / ⌘Z, Shift+Ctrl+Z / ⇧⌘Z | undo / redo a region change |
| Esc | cancel the drawing; closes auxiliary windows |

The **Mouse** settings (Display tab) change the zoom and contrast sensitivity; they are remembered.

## Coordinates

- **Projections:** every FITS projection (TAN, SIN, NCP, ZEA, CAR, AIT, …) and the SIP and TPV
  distortions, through WCSLIB. The Pixel row of the info panel shows the projection and the frame.
- **Sky frames:** from RADESYS and EQUINOX: ICRS, FK5 at any equinox, FK4 (B1950 and others, with
  the date of observation), ecliptic, Galactic and supergalactic. Positions are shown in ICRS (l, b
  for Galactic images); the region dialog also gives FK5, FK4 and Galactic.
- HiPS cutouts and RGB composites keep the projection and frame of their image.

## Display

- **Colormap, Stretch, Limits:** the default limits are the image minimum and maximum. Choose a
  percentile, or type a range for Custom limits. Colormaps include Viridis, Inferno, Magma, Plasma,
  Turbo, batlowK and dkbluered.
- **Coordinate grid:** RA/Dec lines with labels (Galactic or pixel coordinates when the image has
  those). It uses the same tick spacing as exported figures.
## Contours

**Contours…** (top bar) opens the contour window; **c** turns them on and off.

- Levels are in units of σ, the clipped rms of the image (or a value you type).
  They can come from another frame. **Load levels… / Save…** read and write DS9 `.ctr` files or
  plain `.lev` lists.
- **Line** sets the colour, width and dash of the contours. Negative levels can be dashed.

## Vectors (polarization)

**Vectors…** (top bar) ▸ **Angles: Open…** draws a line at each angle of a FITS map, e.g. a
polarization angle map, over the current image.

- **Angles** follow the convention of CARTA and casaviewer: position angles in degrees, 0° at
  north, increasing counter-clockwise (towards east, IAU). Radians are used when BUNIT says so,
  or when chosen. **Rotation** adds an offset to every angle, like CARTA's *rotation offset* and
  casaviewer's *Extra rotation*: 90° shows the magnetic field from E-vector angles.
- **The angle map can be on another grid:** each vector is oriented with the angle map's own WCS
  and placed on the image by sky position (other pixel size, rotation, projection or frame).
  Without a WCS the two images must have the same size, with north up.
- **Every N px, length L px** are in pixels of the angle map; vectors grow with the zoom.
- **Lengths: Open…** (optional) takes a map on the angle map's grid, e.g. polarized intensity or
  fraction: a vector with the **scale value** is L long (shown by the scale bar). Without it, all
  vectors have the same length.
- **Show where** hides vectors below a value of the length map, or where this image is below a
  number of σ.
- Vectors are included in exported figures and saved in sessions.

## Regions

Choose a tool, then:

- **Circle, Ellipse, Box:** drag.
- **Polygon:** click the vertices; double-click to close.
- **Annulus:** drag to the outer radius. Set the rings in the Image & statistics tab.
- **Line:** drag from start to end.

With **Pan**, click a region to select it and drag it to move it. You can drag the ends of a line.

**Names are optional.** With **Name new regions** ticked (Regions panel), new regions are called
Circle_1, Box_2, … Untick it to draw unnamed regions; you can also clear a name in the region dialog.
Unnamed regions appear as "#3 circle" in lists and tables. Names are saved in region files as DS9
`text={…}`. Regions read from a file without a name stay unnamed, as in DS9.

**Double-click a region** (or **Region…** in the Regions panel) to open its window: the exact
centre and size, and the tools for that region. The coordinates can be ICRS, FK5 J2000, FK4 B1950,
Galactic or image pixels, typed in sexagesimal or degrees. The size can be in arcsec, arcmin,
degrees or pixels. The buttons depend on the region:

- **Spectrum…** for a region on a cube;
- **Profile…** for an annulus (rings) or a line (cut);
- **Fit Gaussian…** for circles, ellipses, boxes and polygons.

- **Src ⇄ Bkg** makes a region a background region. Its pixels then give the noise of the
  source regions, and their mean is subtracted from the sources when **Subtract
  background-region mean** is ticked.
- **Style:** colour, width and dash of the selected region (**All** applies them to every region).
- **Load… / Save…** read and write DS9 `.reg` files, in sky coordinates when the image has a
  WCS. **CSV…** writes the region table.
- **↶ ↷** (or Ctrl+Z / ⌘Z) undo and redo drawing, moving, editing, deleting, role and style
  changes and loaded region files, up to 50 steps per frame.

### Fluxes and statistics

- **Pixels:** a pixel counts when its centre is inside the region, and NaN pixels are ignored
  everywhere. The flux uses sub-pixel weights at the region edge.
- **Flux density** depends on BUNIT:
  - Jy/beam: the sum of the pixels divided by the beam area in pixels;
  - Jy/pixel: the sum of the pixels;
  - Jy/sr or Jy/arcsec²: the sum times the solid angle of a pixel;
  - any other unit, or no BUNIT: no flux density (the reason is shown under the table).
  Whatever follows the unit (e.g. km/s in Jy/beam.km/s) is kept in the flux unit.
- **Beam:** from BMAJ/BMIN, AIPS HISTORY cards, or a CASA per-channel BEAMS table (each channel
  and Stokes plane uses its own beam). If there is none, **Set…** on the Beam row gives one by hand
  (it is saved in sessions). A Jy/beam image without a beam has no flux density.
- **Flux errors:**
  - statistical error = rms × √(number of beams), where the rms comes from the background
    regions if there are any, otherwise from the clipped rms of the image (for other units:
    rms × √(pixels × beam area in pixels), or × √pixels without a beam);
  - calibration error = the calibration uncertainty × |flux|;
  - the two are added in quadrature.
- **Pixel statistics:** mean, median, standard deviation and variance use ddof = 1 (as in CASA
  `imstat`), plus minimum and maximum.

### Spectra and profiles

From the region window:

- **Spectrum…** (cubes) plots the mean, median, peak or flux of a region for every channel, with
  ±1σ errors.
- **Profile…** (annulus) plots the mean, standard deviation or median in each ring.
  - The error is computed with N_ind = max(1, N / pixels per beam):
    - mean: σ/√N_ind;
    - median: 1.2533 σ/√N_ind;
    - standard deviation: σ/√(2(N_ind − 1)).
- **Line profile:** the values along a line, every half pixel, on the current channel.
  - Interpolation is bilinear over the finite neighbouring pixels, or nearest pixel. A point is NaN
    where the nearest pixel is NaN.
  - A width above 1 px combines the values across the line (mean, median or maximum).
  - Hovering over the plot marks the position on the image.
- Every plot can be saved as PDF, PNG (300 dpi) or CSV.

### Gaussian fit

**Fit Gaussian…** (region window) fits 1, 2 or 3 elliptical Gaussians, plus an optional flat
background, to the pixels of the region on the shown channel. Press **Fit** again after moving the
region or changing channel.

- **Results:** position, peak, integrated flux, FWHM × FWHM and position angle (east of north),
  and the size deconvolved from the beam. A source that is not larger than the beam within 2σ is
  given as a point source with an upper limit. The fitted ellipses (FWHM) are drawn on the image
  while the window is open.
- **Errors:** with a beam, those of Condon (1997) for noise correlated over the beam, from the
  noise σ (background regions if any, otherwise the clipped rms). Without a beam, the formal
  errors of the fit.
- **Add as regions** turns the fitted ellipses into regions (one undo step). **Copy** and
  **CSV…** export the results.
- Start values come from the brightest pixels; for blended sources draw the region around all of
  them and choose 2 or 3 components.

## Catalogs

**Catalogs…** shows sources as markers on the current frame.

- **Open file…** reads:
  - CSV, TSV or plain-text tables, including VizieR's TSV;
  - VOTables (TABLEDATA, BINARY and BINARY2);
  - FITS tables.
- **Position columns** are found by name (RA/Dec, RAJ2000/DEJ2000, _RAJ2000, ALPHA_J2000, GLON/GLAT, …)
  or by UCD (`pos.eq.ra`, `pos.eq.dec`). Values can be degrees or sexagesimal (h:m:s for RA, d:m:s for Dec).
- **VizieR:** choose a survey, the radius around the image centre (the default covers the image) and a
  maximum number of rows, then **Query**.
  - Surveys: NVSS, FIRST, VLASS epoch 1, LoTSS DR2, TGSS ADR1, RACS-low, RACS-mid, SUMSS and GLEAM;
    AllWISE, Gaia DR3 and 2MASS. **Other VizieR table…** accepts any table ID, e.g. `VIII/65/nvss`.
  - **Server:** the IDIA mirror is asked first; if it fails, CDS and then CfA are tried.
  - Results are kept in the cache folder.
- **Each catalog** has its own visibility, colour, marker shape and size. **CSV…** saves the table and
  **×** removes it.
- **Click a marker** on the image (Pan tool) to show all the columns of that source. **Centre**
  moves the view to it; **Region** puts a circle (one beam) on it.

## Sessions

**Session ▸ Save session…** writes everything needed to reopen the same view to a `.brewer` file
(plain text):

- the frames and their files (with the extension and Stokes plane), channel, zoom and pan;
- a beam set by hand;
- vector overlays (angle and length maps, settings);
- colormap, stretch, limits and RGB channel settings;
- contours, regions and catalogs, with their styles;
- tile, match and grid switches, and the current frame.

**Session ▸ Open session…** (or `brewer view.brewer`, or dropping the file on the window) restores it.

- **Files are found** by their full path, by their path relative to the session file, or by name in the
  session folder. A folder holding the session and its images can therefore be moved or shared.
- **Missing files** are listed; everything else is still restored.
- **Cached data:** HiPS cutouts, RGB composites and VizieR results are kept in the cache folder. If that
  folder has been emptied, they cannot be restored.

## HiPS surveys

**HiPS…** lists the surveys of the CDS HiPS registry (radio surveys first). It cuts out the
selected survey on the grid of the current frame and opens it in a new frame. Colour surveys
(e.g. DESI Legacy) open as RGB frames. Tiles are cached on disk.

## RGB images

**RGB…** combines up to three frames (e.g. X-ray, optical, radio) into a colour image on the grid
of one of them. Each channel keeps its own limits and stretch. In an RGB frame, the **Channel**
selector chooses which plane the display controls, statistics, contours and regions use.

RGB cubes are saved as three-plane FITS files with the keywords `BRWRGB`, `BRWNAMEn`, `BRWUNITn`
and `BRWBMAJn`/`BRWBMINn`/`BRWBPAn`. Files with the older `EMA…` keywords are still read.

## Figures

**Export…** writes the current view as a PDF (vector) or PNG. You can choose the width, font,
colour bar, beam, regions, contours, coordinate grid and title.
