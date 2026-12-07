# Brewer guide

## Images, cubes and frames

- **Open…** loads a FITS image or cube into the current frame. Files given on the command line
  each open in their own frame.
- **Frames:** `+` adds a frame, `×` closes it, `‹ ›` (or Tab) switches between frames.
  **Tile** shows all frames side by side, **Blink** cycles through them.
- **Match WCS** keeps the frames on the same sky position and zoom. **Match scale** and
  **Match colormap** share the display limits and colormap between frames.
- **Cubes:** use the channel slider, `← →` (one channel), `↑ ↓` (ten channels), and Space to play.

| Mouse / key | Action |
|---|---|
| Drag (Pan tool), middle-drag | pan |
| Scroll, pinch, `+ −` | zoom; `f` fit, `1` one-to-one |
| Right-drag | ↔ shifts the level, ↕ changes the contrast |
| `c` | contours on/off |
| Delete | delete the selected region |
| Esc | cancel the drawing; closes auxiliary windows |

The **Mouse** settings (Display tab) change the zoom and contrast sensitivity; they are remembered.

## Display and contours

- **Colormap, Stretch, Limits:** the default limits are the image minimum and maximum. Choose a
  percentile, or type a range for Custom limits.
- **Contours:** levels are in units of σ, the clipped rms of the image (or a value you type).
  They can come from another frame. **Load levels… / Save…** read and write DS9 `.ctr` files or
  plain `.lev` lists.
- **Line** sets the colour, width and dash of the contours. Negative levels can be dashed.

## Regions

Choose a tool, then:

- **Circle, Ellipse, Box:** drag.
- **Polygon:** click the vertices; double-click to close.
- **Annulus:** drag to the outer radius. Set the rings in the Image & statistics tab.
- **Line:** drag from start to end.

With **Pan**, click a region to select it and drag it to move it. You can drag the ends of a line.

**Double-click a region** to set its exact centre and size. The coordinates can be ICRS,
FK5 J2000, FK4 B1950, Galactic or image pixels, typed in sexagesimal or degrees. The size can be in
arcsec, arcmin, degrees or pixels. Double-clicking a **line** opens its profile instead; use
**Edit…** for its geometry.

- **Src ⇄ Bkg** makes a region a background region. Its pixels then give the noise of the
  source regions, and their mean is subtracted from the sources when **Subtract
  background-region mean** is ticked.
- **Style:** colour, width and dash of the selected region (**All** applies them to every region).
- **Load… / Save…** read and write DS9 `.reg` files, in sky coordinates when the image has a
  WCS. **CSV…** writes the region table.

### Fluxes and statistics

- **Pixels:** a pixel counts when its centre is inside the region, and NaN pixels are ignored
  everywhere. The flux uses sub-pixel weights at the region edge.
- **Flux density:** the sum of the pixels divided by the pixels per beam, in mJy.
- **Flux errors:**
  - statistical error = rms × √(number of beams), where the rms comes from the background
    regions if there are any, otherwise from the clipped rms of the image;
  - calibration error = the calibration uncertainty × |flux|;
  - the two are added in quadrature.
- **Pixel statistics:** mean, median, standard deviation and variance use ddof = 1 (as in CASA
  `imstat`), plus minimum and maximum.

### Spectra and profiles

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
