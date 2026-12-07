/* colormap.c — Colormaps, stretches and the lookup table. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * Colormaps & lookup table (global)
 * ------------------------------------------------------------------------- */
static const uint32_t CM_BATLOWK[] = {0x04050A, 0x133C5D, 0x3C6C57, 0x888336, 0xD69449, 0xFCADA2, 0xFACCFA};
static const uint32_t CM_INFERNO[] = {0x000004, 0x1B0C41, 0x4A0C6B, 0x781C6D, 0xA52C60,
                                      0xCF4446, 0xED6925, 0xFB9B06, 0xF7D13D, 0xFCFFA4};
static const uint32_t CM_MAGMA[]   = {0x000004, 0x180F3D, 0x440F76, 0x721F81, 0x9E2F7F,
                                      0xCD4071, 0xF1605D, 0xFD9668, 0xFECA8D, 0xFCFDBF};
static const uint32_t CM_VIRIDIS[] = {0x440154, 0x482878, 0x3E4989, 0x31688E, 0x26828E,
                                      0x1F9E89, 0x35B779, 0x6ECE58, 0xB5DE2B, 0xFDE725};
static const uint32_t CM_PLASMA[]  = {0x0D0887, 0x41049D, 0x6A00A8, 0x8F0DA4, 0xB12A90, 0xCC4778,
                                      0xE16462, 0xF2844B, 0xFCA636, 0xFCCE25, 0xF0F921};
static const uint32_t CM_GRAY[]    = {0x000000, 0xFFFFFF};
static const uint32_t CM_DKBLUERED[] = {
    0x070033, 0x11004F, 0x19006B, 0x1C0087, 0x1900A3, 0x1600BF, 0x0F00DB, 0x0200F7,
    0x1421FF, 0x384CFF, 0x5975FF, 0x7A99FF, 0x9BBAFF, 0xBFD3FF, 0xE0EDFF, 0xFFFFFF,
    0xFFEDE0, 0xFFD3BF, 0xFFBA9B, 0xFF997A, 0xFF7559, 0xFF4C38, 0xFF2114, 0xF70002,
    0xDB000F, 0xBF0016, 0xA30019, 0x87001C, 0x6B0019, 0x4F0011, 0x350007
};

#define CM(name, arr) {name, arr, (int)(sizeof(arr) / sizeof(arr[0]))}
const Colormap kColormaps[] = {
    CM("batlowK", CM_BATLOWK), CM("Inferno", CM_INFERNO), CM("Magma", CM_MAGMA),
    CM("Viridis", CM_VIRIDIS), CM("Plasma", CM_PLASMA), CM("Gray", CM_GRAY),
    CM("dkbluered", CM_DKBLUERED),
};
const int kNumColormaps = (int)(sizeof(kColormaps) / sizeof(kColormaps[0]));

static uint32_t eval_colormap(int idx, double t) {
    if (idx < 0 || idx >= N_COLORMAPS) idx = 0;
    const Colormap *cm = &kColormaps[idx];
    t = fmax(0.0, fmin(1.0, t));
    double pos = t * (cm->n - 1);
    int i = (int)floor(pos);
    if (i >= cm->n - 1) i = cm->n - 2;
    double f = pos - i;
    uint32_t a = cm->stops[i], b = cm->stops[i + 1];
    int r = (int)lround(((a >> 16) & 0xFF) * (1 - f) + ((b >> 16) & 0xFF) * f);
    int g = (int)lround(((a >> 8) & 0xFF) * (1 - f) + ((b >> 8) & 0xFF) * f);
    int bl = (int)lround((a & 0xFF) * (1 - f) + (b & 0xFF) * f);
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

double apply_stretch(int s, double t) {
    switch (s) {
    case STRETCH_SQRT: return sqrt(t);
    case STRETCH_ASINH: return asinh(10.0 * t) / asinh(10.0);
    case STRETCH_LOG: return log10(1.0 + 999.0 * t) / 3.0;
    case STRETCH_SQUARED: return t * t;
    default: return t;
    }
}

void frame_rebuild_lut(Frame *f) {
    if (f->img.is_rgb && f->want_slice >= 0 && f->want_slice <= 2) {   /* colour bar: black → channel colour */
        int sh = 16 - 8 * (int)f->want_slice;
        for (int i = 0; i < LUT_SIZE; i++) {
            double t = apply_stretch(f->stretch, (double)i / (LUT_SIZE - 1));
            f->lut[i] = 0xFF000000u | ((uint32_t)lround(255.0 * fmin(1, fmax(0, t))) << sh);
        }
        f->lut_gen = ++f->app->lut_gen;
        return;
    }
    for (int i = 0; i < LUT_SIZE; i++) {
        double t = apply_stretch(f->stretch, (double)i / (LUT_SIZE - 1));
        f->lut[i] = eval_colormap(f->cmap, f->inv ? 1.0 - t : t);
    }
    f->lut_gen = ++f->app->lut_gen;
}

