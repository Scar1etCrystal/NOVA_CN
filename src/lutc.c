/* lutc.c - see lutc.h. */
#include "lutc.h"

/* lattice cell of a Q8 8-bit code: nodes at 0, 32, .., 224 and 255 (the last cell is 31 codes wide). f in 0..256 */
static int cell(int q8, int *f)
{
    if (q8 <= 0) { *f = 0; return 0; }
    if (q8 >= 255 << 8) { *f = 256; return 7; }
    if (q8 >= 224 << 8) { int f2 = (q8 - (224 << 8)) / 31; *f = f2 > 256 ? 256 : f2; return 7; }
    *f = (q8 & ((32 << 8) - 1)) >> 5; return q8 >> 13;
}
void lut9_sample(const lu8 *t, int yq8, int cbq8, int crq8, int out[3])
{
    int fy, fb, fr, ky = cell(yq8, &fy), kb = cell(cbq8, &fb), kr = cell(crq8, &fr);
    for (int c = 0; c < 3; c++) {
        int acc = 0;                                            /* sum w * v, w <= 2^24, v <= 63: < 2^31 */
        for (int a = 0; a < 2; a++) for (int b = 0; b < 2; b++) for (int d = 0; d < 2; d++) {
            int w = (a ? fy : 256 - fy) * (b ? fb : 256 - fb) * (d ? fr : 256 - fr);
            if (w) acc += w * t[(((ky + a) * 9 + kb + b) * 9 + kr + d) * 3 + c];
        }
        out[c] = (acc + (1 << 15)) >> 16;                       /* 2^24 weight -> Q8 */
    }
}
/* 6-bit value -> 8-bit code in Q8, the inverse of the lattice: 4 v up to node 7 (56 = 224), then the 31-code wide last
 * cell spread over 7 steps (63 = 255): continuous, and exact at every node so identity tables compose exactly */
static int code_q8(int v) { return v <= 56 ? v << 10 : (224 << 8) + (v - 56) * 31 * 256 / 7; }
static int q8_code(int q8v)  /* Q8 6-bit value -> 8-bit code, rounded */
{ int c = q8v <= 56 << 8 ? (q8v * 4 + 128) >> 8 : 224 + ((q8v - (56 << 8)) * 31 / 7 + 128) / 256; return c < 0 ? 0 : c > 255 ? 255 : c; }
void lut9_compose(const lu8 *a, const lu8 *b, lu8 *out)
{
    for (int i = 0; i < 729; i++) {
        const lu8 *e = a + 3 * i; int o[3];
        lut9_sample(b, code_q8(e[0]), code_q8(e[1]), code_q8(e[2]), o);
        for (int c = 0; c < 3; c++) { int v = (o[c] + 128) >> 8; out[3 * i + c] = (lu8)(v < 0 ? 0 : v > 63 ? 63 : v); }
    }
}
void lut9_identity(lu8 *dst)
{
    for (int iy = 0, i = 0; iy < 9; iy++) for (int ib = 0; ib < 9; ib++) for (int ir = 0; ir < 9; ir++, i += 3) {
        dst[i] = (lu8)(iy * 8 > 63 ? 63 : iy * 8); dst[i + 1] = (lu8)(ib * 8 > 63 ? 63 : ib * 8); dst[i + 2] = (lu8)(ir * 8 > 63 ? 63 : ir * 8);
    }
}
void lut9_blend(const lu8 *base, const lu8 *src, lu8 *dst, int s)
{
    if (s < 0) s = 0; if (s > 100) s = 100;
    for (int i = 0; i < LUT9_BYTES; i++) {
        int t = base[i], v = t * 100 + ((int)src[i] - t) * s; v = (v + (v >= 0 ? 50 : -50)) / 100;
        dst[i] = (lu8)(v < 0 ? 0 : v > 63 ? 63 : v);
    }
}
void lut9_strength(const lu8 *src, lu8 *dst, int s)
{
    if (s < 0) s = 0; if (s > 100) s = 100;
    for (int iy = 0, i = 0; iy < 9; iy++) for (int ib = 0; ib < 9; ib++) for (int ir = 0; ir < 9; ir++, i += 3) {
        int id[3] = { iy * 8 > 63 ? 63 : iy * 8, ib * 8 > 63 ? 63 : ib * 8, ir * 8 > 63 ? 63 : ir * 8 };
        for (int c = 0; c < 3; c++) { int t = id[c], v = t * 100 + ((int)src[i + c] - t) * s; v = (v + (v >= 0 ? 50 : -50)) / 100; dst[i + c] = (lu8)(v < 0 ? 0 : v > 63 ? 63 : v); }
    }
}
int lut9_luma_q4(const lu8 *t, int y)
{
    int o[3]; lut9_sample(t, y << 8, 128 << 8, 128 << 8, o);
    int v = o[0] <= 56 << 8 ? o[0] >> 2 : (224 << 4) + (o[0] - (56 << 8)) * 31 / 7 / 16;   /* Q8 6-bit -> Q4 8-bit */
    return v < 0 ? 0 : v > 4080 ? 4080 : v;
}
void lut9_apply_ycc(const lu8 *t, int y, int cb, int cr, int *oy, int *ocb, int *ocr)
{
    int o[3]; lut9_sample(t, y << 8, cb << 8, cr << 8, o);
    *oy = q8_code(o[0]); *ocb = q8_code(o[1]); *ocr = q8_code(o[2]);
}
