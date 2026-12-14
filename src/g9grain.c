/* g9grain.c -- Authentic film grain (tonal bell curve + organic clumping + subtle color dye clouds)
 *              with switchable Classic G9 mode, plus b254-spec amber JPEG date stamp. */
#include "g9grain.h"
#include "g9grain_q.inc"
#ifndef G9G_HOST
#include "gx80_state.h"
#endif

static const u8 SIGMA[6][3] = {
    {  8, 12,  16 }, { 16, 36,  56 }, { 18, 38,  58 },
    { 20, 40,  60 }, { 28, 57,  84 }, { 40, 80, 120 }
};
static const u8 KERN_G9[6][3] = {
    { 40, 5, 1 }, { 40, 5, 1 }, { 40, 5, 1 }, { 40, 5, 1 }, { 36, 6, 1 }, { 32, 6, 2 }
};
static const u8 KNOTS_G9[5] = { 64, 68, 115, 100, 64 };

int g9g_cfg_engine = G9G_ENG_FILM;
int g9g_cfg_size   = G9G_SZ_MED;
int g9g_cfg_chroma = 1;
int g9g_cfg_stamp  = G9G_STAMP_OFF;
int g9g_cfg_hal    = G9G_HAL_OFF;
int g9g_cfg_bw_hint = 0;

int g9g_sigma(int level, int cls)
{
    if (level < G9G_LOW || level > G9G_HIGH || cls < 0 || cls > 5) return 0;
    return SIGMA[cls][level - 1];
}

void g9g_kernel(int cls, int k[3])
{
    if (cls < 0 || cls > 5) cls = 3;
    if (g9g_cfg_engine == G9G_ENG_FILM) {
        if (g9g_cfg_size == G9G_SZ_FINE) { k[0] = 32; k[1] = 6; k[2] = 2; }
        else                             { k[0] = 24; k[1] = 7; k[2] = 3; }
    } else {
        k[0] = KERN_G9[cls][0]; k[1] = KERN_G9[cls][1]; k[2] = KERN_G9[cls][2];
    }
}

/* Shared work BSS: film grain line rings (13,238 B) or 2D halation coarse grids (13,440 B). */
#define HAL_GW           224u
#define HAL_GH_TOTAL      48u
#define HAL_OW           (HAL_GW / 2u)                   /* 112 */
#define HAL_OH_TOTAL     (HAL_GH_TOTAL / 2u)             /* 24 */
#define HAL_KEEP          10u

static union {
    struct {
        u8 g_ring[3][G9G_STRIP + 4];
        u8 c_ring[3][G9G_STRIP / 2 + 6];
        u8 c_row[2][G9G_STRIP / 2 + 4];
    } gr;
    struct {
        u8 b_in[HAL_GH_TOTAL][HAL_GW];
        u8 b_out[HAL_OH_TOTAL][HAL_OW];
    } hal;
} g_work __attribute__((aligned(8)));
#define g_ring (g_work.gr.g_ring)
#define c_ring (g_work.gr.c_ring)
#define c_row  (g_work.gr.c_row)

static u8  s_hal_prev[HAL_KEEP][HAL_GW];
static u32 s_hal_prev_gy0;
static u32 s_hal_prev_n;
static u8  g_gauss[1024] __attribute__((aligned(8)));
static u8  g_amp[256];
static int g_sig_key = -1;

u32 g9g_work_bytes(void)
{
    return sizeof g_work + sizeof s_hal_prev + sizeof g_gauss + sizeof g_amp;
}

static inline u32 fmix(u32 v)
{
    v ^= v >> 16; v *= 0x85ebca6bu; v ^= v >> 13; v *= 0xc2b2ae35u; v ^= v >> 16;
    return v;
}
static inline u32 rowkey(u32 seed, u32 ny) { return fmix(seed ^ (ny * 0x9e3779b9u)); }
#define NOISE_IDX(k, nx) ({ u32 v_ = ((nx) + (k)) * 0x85ebca6bu; v_ ^= v_ >> 13; v_ *= 0xc2b2ae35u; v_ >> 22; })
u32 g9g_noise_index(u32 seed, u32 nx, u32 ny) { u32 k = rowkey(seed, ny); return NOISE_IDX(k, nx); }

void g9g_gauss_table(int sigma, u8 *t)
{
    for (int i = 0; i < 1024; i++) {
        int v = 128 + ((sigma * (int)G9G_Q[i]) >> 10);
        t[i] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
}

static void amp_table_g9(u8 *amp)
{
    const int k0 = KNOTS_G9[0], k1 = KNOTS_G9[1], k2 = KNOTS_G9[2], k3 = KNOTS_G9[3], k4 = KNOTS_G9[4];
    for (int i = 0; i < 256; i++) {
        int v;
        if (i < 64)        v = k0 + ((k1 - k0) * i) / 64;
        else if (i < 128)  v = k1 + ((k2 - k1) * (i - 64)) / 64;
        else if (i < 192)  v = k2 + ((k3 - k2) * (i - 128)) / 64;
        else if (i < 255)  v = k3 + ((k4 - k3) * (i - 192)) / 64;
        else               v = k4;
        amp[i] = (u8)v;
    }
}

/* Midtone-bell curve for authentic silver-halide / dye-cloud exposure response */
static void amp_table_film(u8 *amp)
{
    static const u8 KX[7] = { 0, 32, 64, 112, 160, 208, 255 };
    static const u8 KV[7] = { 12, 52, 108, 128, 104, 54, 14 };
    int s = 0;
    for (int i = 0; i < 256; i++) {
        while (s < 5 && i >= (int)KX[s + 1]) s++;
        int x0 = KX[s], x1 = KX[s + 1], v0 = KV[s], v1 = KV[s + 1];
        amp[i] = (u8)(v0 + ((v1 - v0) * (i - x0)) / (x1 - x0));
    }
}

static void ensure_tables(int level, int cls, int eng, int sz)
{
    int sig = g9g_sigma(level, cls);
    if (!sig) return;
    int eff = sig;
        if (eng == G9G_ENG_FILM) {
        if (sz == G9G_SZ_FINE)        eff = (sig * 95) / 100;
        else if (sz == G9G_SZ_MED)    eff = (sig * 135) / 100;
        else                          eff = (sig * 155) / 100;
    }
    int key = (eff << 6) | ((eng & 1) << 4) | (sz & 3);
    if (key != g_sig_key) {
        g9g_gauss_table(eff, g_gauss);
        if (eng == G9G_ENG_FILM) amp_table_film(g_amp);
        else amp_table_g9(g_amp);
        g_sig_key = key;
    }
}

static void noise_row(u8 *restrict n, u32 cnt, u32 seed, u32 nx0, u32 ny)
{
    const u8 *restrict g = g_gauss;
    u32 k = rowkey(seed, ny) + nx0;
    for (u32 i = 0; i < cnt; i++) n[i] = g[NOISE_IDX(k, i)];
}

/* Half-res clump row: cw+1 samples aligned to even pixels x = x0 + 2*j */
static void compute_clump_row(const u8 *restrict U, const u8 *restrict C, const u8 *restrict D, u8 *restrict out, u32 cw)
{
    int sm = U[0] + D[0], mm = C[0], s0 = U[1] + D[1], m0 = C[1];
    for (u32 j = 0; j <= cw; j++) {
        int sp = U[j + 2] + D[j + 2], mp = C[j + 2];
        int f = (24 * m0 + 7 * (mm + mp + s0) + 3 * (sm + sp) + 32) >> 6;
        out[j] = (u8)f;
        sm = s0; s0 = sp; mm = m0; m0 = mp;
    }
}

static inline __attribute__((always_inline)) void apply_row(const u8 *restrict U, const u8 *restrict C, const u8 *restrict D,
                      const u8 *restrict Y, u8 *restrict O, u32 sw, int kc, int ka, int kd, u32 step)
{
    const u8 *restrict amp = g_amp;
    int sm = U[0] + D[0], mm = C[0], s0 = U[1] + D[1], m0 = C[1];
    for (u32 i = 0, o = 0; i < sw; i += step, o += step) {
        int sp = U[i + 2] + D[i + 2], mp = C[i + 2];
        int f = (kc * m0 + ka * (mm + mp + s0) + kd * (sm + sp) + 32) >> 6;
        int y = Y[i];
        int t = amp[y] * (f - 128);
        int q = (t + ((t >> 31) & 127)) >> 7;
        int v = y + q;
        u8 gv = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
        u32 run = o + step <= sw ? step : sw - o;
        for (u32 j = 0; j < run; j++) O[o + j] = gv;
        for (u32 j = 0; j < step; j++) {
            int spj = U[i + 2 + j] + D[i + 2 + j], mpj = C[i + 2 + j];
            sm = s0; s0 = spj; mm = m0; m0 = mpj;
        }
    }
}

static inline __attribute__((always_inline)) void apply_row_1(const u8 *restrict U, const u8 *restrict C, const u8 *restrict D,
                      const u8 *restrict Y, u8 *restrict O, u32 sw, int kc, int ka, int kd)
{
    const u8 *restrict amp = g_amp;
    int sm = U[0] + D[0], mm = C[0], s0 = U[1] + D[1], m0 = C[1];
    for (u32 i = 0; i < sw; i++) {
        int sp = U[i + 2] + D[i + 2], mp = C[i + 2];
        int f = (kc * m0 + ka * (mm + mp + s0) + kd * (sm + sp) + 32) >> 6;
        int y = Y[i];
        int t = amp[y] * (f - 128);
        int q = (t + ((t >> 31) & 127)) >> 7;
        int v = y + q;
        O[i] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
        sm = s0; s0 = sp; mm = m0; m0 = mp;
    }
}

/* Coarse organic clump row: 75% smooth half-res bilinear clumps + 25% axial micro detail */
static inline __attribute__((always_inline)) void apply_row_coarse(
    const u8 *restrict U, const u8 *restrict C, const u8 *restrict D,
    const u8 *restrict Cc0, const u8 *restrict Cc1, int odd_y,
    const u8 *restrict Y, u8 *restrict O, u32 sw)
{
    const u8 *restrict amp = g_amp;
    u32 pairs = sw >> 1;
    for (u32 j = 0; j < pairs; j++) {
        u32 i = j << 1;
        int c00 = Cc0[j], c10 = Cc0[j + 1];
        int cl0, cl1;
        if (!odd_y) {
            cl0 = c00;
            cl1 = (c00 + c10 + 1) >> 1;
        } else {
            int c01 = Cc1[j], c11 = Cc1[j + 1];
            cl0 = (c00 + c01 + 1) >> 1;
            cl1 = (c00 + c10 + c01 + c11 + 2) >> 2;
        }
        int f0 = (36 * C[i + 1] + 7 * (C[i] + C[i + 2] + U[i + 1] + D[i + 1]) + 32) >> 6;
        int m0 = (cl0 + f0 + 1) >> 1;
        int y0 = Y[i];
        int t0 = amp[y0] * (m0 - 128);
        int v0 = y0 + ((t0 + ((t0 >> 31) & 127)) >> 7);
        O[i] = (u8)(v0 < 0 ? 0 : v0 > 255 ? 255 : v0);

        int f1 = (36 * C[i + 2] + 7 * (C[i + 1] + C[i + 3] + U[i + 2] + D[i + 2]) + 32) >> 6;
        int m1 = (cl1 + f1 + 1) >> 1;
        int y1 = Y[i + 1];
        int t1 = amp[y1] * (m1 - 128);
        int v1 = y1 + ((t1 + ((t1 >> 31) & 127)) >> 7);
        O[i + 1] = (u8)(v1 < 0 ? 0 : v1 > 255 ? 255 : v1);
    }
    if (sw & 1u) {
        u32 i = sw - 1u;
        int c00 = Cc0[pairs];
        int cl0 = odd_y ? ((c00 + Cc1[pairs] + 1) >> 1) : c00;
        int f0 = (36 * C[i + 1] + 7 * (C[i] + C[i + 2] + U[i + 1] + D[i + 1]) + 32) >> 6;
        int m0 = (cl0 + f0 + 1) >> 1;
        int y0 = Y[i];
        int t0 = amp[y0] * (m0 - 128);
        int v0 = y0 + ((t0 + ((t0 >> 31) & 127)) >> 7);
        O[i] = (u8)(v0 < 0 ? 0 : v0 > 255 ? 255 : v0);
    }
}

int g9g_band(const u8 *src, u8 *dst, u32 w, u32 h, u32 stride, int level, int cls, u32 seed)
{
    return g9g_band_step(src, dst, w, h, stride, level, cls, seed, 1);
}

int g9g_band_step(const u8 *src, u8 *dst, u32 w, u32 h, u32 stride, int level, int cls, u32 seed, u32 step)
{
    int eng = g9g_cfg_engine, sz = g9g_cfg_size, k[3];
    int sig = g9g_sigma(level, cls);
    if (!sig || !w || !h || w > G9G_MAXW || stride < w) return -1;
    if (step < 1 || step > 8) step = 1;
    ensure_tables(level, cls, eng, sz);
    g9g_kernel(cls, k);

    if (eng == G9G_ENG_FILM && sz == G9G_SZ_COARSE && step == 1) {
        u32 cseed = seed ^ 0xa5a55a5au;
        for (u32 x0 = 0; x0 < w; x0 += G9G_STRIP) {
            u32 sw = w - x0 < G9G_STRIP ? w - x0 : G9G_STRIP, n = sw + 2;
            u32 cx0 = x0 >> 1, cw = (sw + 1u) >> 1, cn = cw + 3u;
            noise_row(g_ring[0], n, seed, x0, 0);
            noise_row(g_ring[1], n, seed, x0, 1);
            noise_row(c_ring[0], cn, cseed, cx0, 0);
            noise_row(c_ring[1], cn, cseed, cx0, 1);
            noise_row(c_ring[2], cn, cseed, cx0, 2);
            compute_clump_row(c_ring[0], c_ring[1], c_ring[2], c_row[0], cw);
            noise_row(c_ring[0], cn, cseed, cx0, 3);
            compute_clump_row(c_ring[1], c_ring[2], c_ring[0], c_row[1], cw);
            for (u32 y = 0; y < h; y++) {
                u8 *U = g_ring[y % 3u], *C = g_ring[(y + 1u) % 3u], *D = g_ring[(y + 2u) % 3u];
                noise_row(D, n, seed, x0, y + 2u);
                u32 cy = y >> 1;
                if (y > 0 && (y & 1u) == 0u) {
                    noise_row(c_ring[cy % 3u], cn, cseed, cx0, cy + 3u);
                    compute_clump_row(c_ring[(cy + 1u) % 3u], c_ring[(cy + 2u) % 3u], c_ring[cy % 3u],
                                      c_row[(cy + 1u) & 1u], cw);
                }
                apply_row_coarse(U, C, D, c_row[cy & 1u], c_row[(cy + 1u) & 1u], (int)(y & 1u),
                                 src + y * stride + x0, dst + y * stride + x0, sw);
            }
        }
        return 0;
    }

    for (u32 x0 = 0; x0 < w; x0 += G9G_STRIP) {
        u32 sw = w - x0 < G9G_STRIP ? w - x0 : G9G_STRIP, n = sw + 2;
        noise_row(g_ring[0], n, seed, x0, 0);
        noise_row(g_ring[1], n, seed, x0, 1);
        u32 ri = 0;
        while (ri < h) {
            u8 *U = g_ring[ri % 3], *C = g_ring[(ri + 1) % 3], *D = g_ring[(ri + 2) % 3];
            noise_row(D, n, seed, x0, ri + 2);
            if (step == 1) {
                apply_row_1(U, C, D, src + ri * stride + x0, dst + ri * stride + x0, sw, k[0], k[1], k[2]);
            } else {
                apply_row(U, C, D, src + ri * stride + x0, dst + ri * stride + x0, sw, k[0], k[1], k[2], step);
                u32 run = ri + step <= h ? step : h - ri;
                for (u32 dy = 1; dy < run; dy++) {
                    const u8 *srow = dst + ri * stride + x0;
                    u8 *drow = dst + (ri + dy) * stride + x0;
                    for (u32 i = 0; i < sw; i++) drow[i] = srow[i];
                }
            }
            ri += step;
        }
    }
    return 0;
}

/* Fused chroma copy + subtle soft dye-cloud grain (signed 8-bit Cb/Cr interleaved). */
void g9g_chroma_band(const u8 *src_y, const u8 *src_c, u8 *dst_c, u32 w, u32 h, u32 stride, int fmt, int level, int cls, u32 seed)
{
    u32 hc = (fmt == 0) ? h : ((h + 1u) >> 1);
    u32 pairs = w >> 1;
    int sig = g9g_sigma(level, cls);
    int csig = sig / 7;
    if (csig < 2) csig = 2;
    if (csig > 9) csig = 9;
    ensure_tables(level, cls, G9G_ENG_FILM, g9g_cfg_size);
    const u8 *restrict amp = g_amp;

    for (u32 cy = 0; cy < hc; cy++) {
        u32 ly = (fmt == 0) ? cy : (cy << 1);
        if (ly >= h) ly = h - 1u;
        const u8 *restrict yr = src_y + ly * stride;
        const i8 *restrict sc = (const i8 *)(src_c + cy * stride);
        i8 *restrict dc = (i8 *)(dst_c + cy * stride);
        u32 kb = rowkey(seed ^ 0x3c6ef372u, cy);
        u32 kr = rowkey(seed ^ 0xbb67ae85u, cy);

        int b0 = (int)(NOISE_IDX(kb, 0) & 255u) - 128;
        int b1 = (int)(NOISE_IDX(kb, 1) & 255u) - 128;
        int r0 = (int)(NOISE_IDX(kr, 0) & 255u) - 128;
        int r1 = (int)(NOISE_IDX(kr, 1) & 255u) - 128;
        for (u32 p = 0; p < pairs; p++) {
            int b2 = (int)(NOISE_IDX(kb, p + 2u) & 255u) - 128;
            int r2 = (int)(NOISE_IDX(kr, p + 2u) & 255u) - 128;
            int sb = (b0 + 2 * b1 + b2) >> 2;
            int sr = (r0 + 2 * r1 + r2) >> 2;
            b0 = b1; b1 = b2;
            r0 = r1; r1 = r2;

            int a = amp[yr[p << 1]];
            int db = (a * sb * csig) >> 14;
            int dr = (a * sr * csig) >> 14;
            int vb = (int)sc[2u * p] + db;
            int vr = (int)sc[2u * p + 1u] + dr;
            dc[2u * p]      = (i8)(vb < -128 ? -128 : vb > 127 ? 127 : vb);
            dc[2u * p + 1u] = (i8)(vr < -128 ? -128 : vr > 127 ? 127 : vr);
        }
    }
}

/* ==================== True 2D Cinema Film Halation (224x* dual-radius global-grid YCbCr) ==================== */
static u8  hal_exc[256];
static int hal_exc_ok;

static void hal_init_exc(void)
{
    if (hal_exc_ok) return;
    for (int v = 0; v < 256; v++) {
        if (v <= 214) {
            hal_exc[v] = 0u;
        } else {
            int lin = ((v - 214) * 255) / 41;
            hal_exc[v] = (u8)((lin * lin) >> 8);
        }
    }
    hal_exc_ok = 1;
}

static void hal_blur121(u8 *buf, u32 bw, u32 bh, u32 stride, int passes)
{
    if (!bw || !bh) return;
    u8 prev_row[HAL_GW];
    for (int p = 0; p < passes; p++) {
        for (u32 y = 0; y < bh; y++) {
            u8 *r = buf + y * stride;
            int prev = r[0], cur = r[0];
            for (u32 x = 0; x + 1u < bw; x++) {
                int nxt = r[x + 1u];
                r[x] = (u8)((prev + 2 * cur + nxt + 2) >> 2);
                prev = cur;
                cur = nxt;
            }
            r[bw - 1u] = (u8)((prev + 3 * cur + 2) >> 2);
        }
        for (u32 x = 0; x < bw; x++) prev_row[x] = buf[x];
        for (u32 y = 0; y + 1u < bh; y++) {
            u8 *rc = buf + y * stride;
            const u8 *rn = buf + (y + 1u) * stride;
            for (u32 x = 0; x < bw; x++) {
                int c = rc[x];
                rc[x] = (u8)((prev_row[x] + 2 * c + rn[x] + 2) >> 2);
                prev_row[x] = (u8)c;
            }
        }
        u8 *rl = buf + (bh - 1u) * stride;
        for (u32 x = 0; x < bw; x++) {
            rl[x] = (u8)((prev_row[x] + 3 * rl[x] + 2) >> 2);
        }
    }
}

static inline int hal_vy_at(u32 y, u32 H, u32 GH)
{
    int vy = (int)(((2u * y + 1u) * GH * 128u) / H) - 128;
    int mx = (int)(GH - 1u) * 256;
    return vy < 0 ? 0 : (vy > mx ? mx : vy);
}

static inline int hal_vo_at(int vy, u32 OH)
{
    int vo = (vy - 128) >> 1;
    int mx = (int)(OH - 1u) * 256;
    return vo < 0 ? 0 : (vo > mx ? mx : vo);
}

void g9g_halation_band(const u8 *src_y, const u8 *src_c, u8 *dst_y, u8 *dst_c,
                       u32 w, u32 h, u32 stride, int fmt, int level, int is_bw,
                       u32 row0, u32 H, const u8 *full_y, const u8 *full_c)
{
    static const int HAL_GAIN[4] = { 0, 72, 135, 220 };
    if (level < G9G_HAL_LOW || level > G9G_HAL_HIGH || !src_y || !dst_y || !w || !h || stride < w) return;
    if (H < row0 + h) H = row0 + h;
    hal_init_exc();
    if (row0 == 0u) s_hal_prev_n = 0u;

    u32 GH = (H * HAL_GW + (w >> 1)) / w;
    if (GH < 8u) GH = 8u;
    u32 OH = (GH + 1u) >> 1;
    int h_gain = HAL_GAIN[level];

    u32 x_lims[HAL_GW + 1u], x_spans[HAL_GW + 1u];
    x_spans[0] = 0u;
    for (u32 gx = 0u; gx <= HAL_GW; gx++) x_lims[gx] = (gx * w) / HAL_GW;
    for (u32 gx = 1u; gx < HAL_GW; gx++) x_spans[gx] = x_lims[gx] & ~1u;
    x_spans[HAL_GW] = w;

    u32 step = (w >= 3200u) ? 4u : ((w >= 1600u) ? 2u : 1u);
    const u32 step_num = 2u * HAL_GW * 128u;
    const u32 sq = step_num / w;
    const u32 sr = step_num - sq * w;
    const int max_ui_in = (int)(HAL_GW - 1u) * 256;
    const int max_ui_out = (int)(HAL_OW - 1u) * 256;

    u8 row_in[HAL_GW], row_out[HAL_OW];

    for (u32 Y_s = row0; Y_s < row0 + h; ) {
        int vo_lo = hal_vo_at(hal_vy_at(Y_s, H, GH), OH);
        int oy_p0 = (vo_lo >> 8) - 2;
        if (oy_p0 < 0) oy_p0 = 0;
        int oy_p1_max = oy_p0 + (int)HAL_OH_TOTAL - 1;
        if (oy_p1_max >= (int)OH) oy_p1_max = (int)OH - 1;

        u32 Y_e;
        if (oy_p1_max == (int)OH - 1) {
            Y_e = row0 + h;
        } else {
            u32 lo = Y_s, hi = row0 + h - 1u;
            while (lo < hi) {
                u32 mid = (lo + hi + 1u) >> 1;
                int vo_m = hal_vo_at(hal_vy_at(mid, H, GH), OH);
                int oy1_m = (vo_m >> 8) + 1;
                if (oy1_m >= (int)OH) oy1_m = (int)OH - 1;
                if (oy1_m + 2 <= oy_p1_max && oy1_m < (int)OH - 1) lo = mid;
                else hi = mid - 1u;
            }
            Y_e = lo + 1u;
            if (Y_e < row0 + h && (Y_e - Y_s) >= 2u) Y_e = Y_s + ((Y_e - Y_s) & ~1u);
        }

        int vo_hi = hal_vo_at(hal_vy_at(Y_e - 1u, H, GH), OH);
        int go_hi = (vo_hi >> 8) + 1;
        if (go_hi >= (int)OH) go_hi = (int)OH - 1;
        int oy_p1 = go_hi + 2;
        if (oy_p1 >= (int)OH) oy_p1 = (int)OH - 1;

        u32 gy_p0 = (u32)oy_p0 * 2u;                   /* always even: locks 2x2 outer grid parity */
        u32 gy_p1 = (u32)oy_p1 * 2u + 1u;
        if (gy_p1 >= GH) gy_p1 = GH - 1u;
        u32 gh_tot = gy_p1 - gy_p0 + 1u;
        u32 oh = (u32)(oy_p1 - oy_p0 + 1);

        /* 1. Populate raw inner grid [gy_p0 .. gy_p1] from cache or source pixels */
        for (u32 gy = gy_p0; gy <= gy_p1; gy++) {
            u8 *dst_row = g_work.hal.b_in[gy - gy_p0];
            if (s_hal_prev_n > 0u && gy >= s_hal_prev_gy0 && gy < s_hal_prev_gy0 + s_hal_prev_n) {
                const u8 *src_prev = s_hal_prev[gy - s_hal_prev_gy0];
                for (u32 gx = 0u; gx < HAL_GW; gx++) dst_row[gx] = src_prev[gx];
                continue;
            }
            u32 y0 = (gy * H) / GH;
            u32 y1 = ((gy + 1u) * H) / GH;
            if (y1 <= y0) y1 = y0 + 1u;
            for (u32 gx = 0u; gx < HAL_GW; gx++) {
                u32 x0 = x_lims[gx], x1 = x_lims[gx + 1u];
                if (x1 <= x0) x1 = x0 + 1u;
                u32 sum = 0u, cnt = 0u, pk = 0u;
                for (u32 y = y0; y < y1; y += step) {
                    const u8 *yr;
                    const i8 *cr_row = 0;
                    if (y >= row0 && y < row0 + h) {
                        u32 ly = y - row0;
                        yr = src_y + ly * stride;
                        if (!is_bw && src_c) cr_row = (const i8 *)(src_c + (fmt == 0 ? ly : (ly >> 1)) * stride);
                    } else if (full_y) {
                        yr = full_y + y * stride;
                        if (!is_bw && full_c) cr_row = (const i8 *)(full_c + (fmt == 0 ? y : (y >> 1)) * stride);
                    } else {
                        u32 ly = (y < row0) ? 0u : (h - 1u);
                        yr = src_y + ly * stride;
                        if (!is_bw && src_c) cr_row = (const i8 *)(src_c + (fmt == 0 ? ly : (ly >> 1)) * stride);
                    }
                    for (u32 x = x0; x < x1; x += step) {
                        int yv = yr[x];
                        if (cr_row) {
                            u32 px2 = x & ~1u;
                            if (px2 + 1u >= w && w >= 2u) px2 = (w - 2u) & ~1u;
                            int cr = (int)cr_row[px2 + 1u];
                            if (cr > 0) {
                                yv += cr;
                                if (yv > 255) yv = 255;
                            }
                        }
                        u32 e = hal_exc[yv];
                        sum += e;
                        if (e > pk) pk = e;
                        cnt++;
                    }
                }
                u32 m = cnt ? (sum / cnt) : 0u;
                dst_row[gx] = (u8)((m * 2u + pk + 1u) / 3u);
            }
        }

        /* 2. Save raw b_in rows covering y < Y_e BEFORE blurring for stripe/band continuity */
        u32 gy_keep_end = (Y_e * GH - 1u) / H;
        if (gy_keep_end > gy_p1) gy_keep_end = gy_p1;
        if (gy_keep_end >= gy_p0) {
            u32 keep_n = gy_keep_end - gy_p0 + 1u;
            if (keep_n > HAL_KEEP) keep_n = HAL_KEEP;
            u32 keep_gy0 = gy_keep_end + 1u - keep_n;
            for (u32 k = 0u; k < keep_n; k++) {
                const u8 *src_b = g_work.hal.b_in[(keep_gy0 + k) - gy_p0];
                for (u32 gx = 0u; gx < HAL_GW; gx++) s_hal_prev[k][gx] = src_b[gx];
            }
            s_hal_prev_gy0 = keep_gy0;
            s_hal_prev_n = keep_n;
        }

        /* 3. Build 2x2 downsampled outer grid from raw b_in BEFORE blurring b_in */
        for (u32 oy = 0u; oy < oh; oy++) {
            u32 iy0 = oy << 1;
            u32 iy1 = (iy0 + 1u < gh_tot) ? (iy0 + 1u) : iy0;
            const u8 *r0 = g_work.hal.b_in[iy0];
            const u8 *r1 = g_work.hal.b_in[iy1];
            u8 *ob = g_work.hal.b_out[oy];
            for (u32 ox = 0u; ox < HAL_OW; ox++) {
                u32 ix = ox << 1;
                ob[ox] = (u8)(((u32)r0[ix] + (u32)r0[ix + 1u] + (u32)r1[ix] + (u32)r1[ix + 1u] + 2u) >> 2);
            }
        }

        /* 4. Tight dual-scale separable [1,2,1]/4 blur: outer 2 passes, inner 1 pass */
        hal_blur121(&g_work.hal.b_out[0][0], HAL_OW, oh, HAL_OW, 2);
        hal_blur121(&g_work.hal.b_in[0][0], HAL_GW, gh_tot, HAL_GW, 1);

        /* 5. Bilinear upsample + screen-falloff YCbCr composite per row */
        const int max_ly_in = (int)(gh_tot - 1u) * 256;
        const int max_ly_out = (int)(oh - 1u) * 256;
        for (u32 y = Y_s; y < Y_e; y++) {
            int vy_g = hal_vy_at(y, H, GH);
            int vo_g = hal_vo_at(vy_g, OH);

            int vy_in = vy_g - (int)gy_p0 * 256;
            if (vy_in < 0) vy_in = 0; else if (vy_in > max_ly_in) vy_in = max_ly_in;
            int yi0 = vy_in >> 8, fyi = vy_in & 255, iy0 = 256 - fyi;
            int yi1 = (yi0 + 1 < (int)gh_tot) ? (yi0 + 1) : yi0;
            const u8 *bi_r0 = g_work.hal.b_in[yi0], *bi_r1 = g_work.hal.b_in[yi1];
            for (u32 gx = 0u; gx < HAL_GW; gx++) {
                row_in[gx] = (u8)((bi_r0[gx] * iy0 + bi_r1[gx] * fyi + 128) >> 8);
            }

            int vy_out = vo_g - oy_p0 * 256;
            if (vy_out < 0) vy_out = 0; else if (vy_out > max_ly_out) vy_out = max_ly_out;
            int yo0 = vy_out >> 8, fyo = vy_out & 255, iyo = 256 - fyo;
            int yo1 = (yo0 + 1 < (int)oh) ? (yo0 + 1) : yo0;
            const u8 *bo_r0 = g_work.hal.b_out[yo0], *bo_r1 = g_work.hal.b_out[yo1];
            for (u32 ox = 0u; ox < HAL_OW; ox++) {
                row_out[ox] = (u8)((bo_r0[ox] * iyo + bo_r1[ox] * fyo + 128) >> 8);
            }

            u32 ly = y - row0;
            u8 *dy = dst_y + ly * stride;
            int write_c = (!is_bw && dst_c && (fmt == 0 || (y & 1u) == 0u));
            i8 *dc = write_c ? (i8 *)(dst_c + (fmt == 0 ? ly : (ly >> 1)) * stride) : 0;

            for (u32 gx = 0u; gx < HAL_GW; gx++) {
                u32 x0 = x_spans[gx], x1 = x_spans[gx + 1u];
                if (x0 >= x1) continue;

                int ui_s = (int)(((2u * x0 + 1u) * HAL_GW * 128u) / w) - 128;
                int ui_e = (int)(((2u * (x1 - 1u) + 1u) * HAL_GW * 128u) / w) - 128;
                if (ui_s < 0) ui_s = 0;
                if (ui_e > max_ui_in) ui_e = max_ui_in;
                int xi_min = ui_s >> 8;
                int xi_max = (ui_e >> 8) + 1;
                if (xi_max >= (int)HAL_GW) xi_max = (int)HAL_GW - 1;
                int xi_mid = (xi_min + xi_max) >> 1;

                int uo_s = (ui_s - 128) >> 1; if (uo_s < 0) uo_s = 0;
                int uo_e = (ui_e - 128) >> 1; if (uo_e < 0) uo_e = 0; if (uo_e > max_ui_out) uo_e = max_ui_out;
                int xo_min = uo_s >> 8;
                int xo_max = (uo_e >> 8) + 1;
                if (xo_max >= (int)HAL_OW) xo_max = (int)HAL_OW - 1;

                if (!(row_in[xi_min] | row_in[xi_mid] | row_in[xi_max] | row_out[xo_min] | row_out[xo_max])) {
                    continue;
                }

                u32 num = (2u * x0 + 1u) * HAL_GW * 128u;
                u32 q = num / w;
                u32 rem = num - q * w;

                u32 x = x0;
                while (x + 1u < x1) {
                    int ui0 = (int)q - 128;
                    if (ui0 < 0) ui0 = 0; else if (ui0 > max_ui_in) ui0 = max_ui_in;
                    int x0i = ui0 >> 8, f0i = ui0 & 255;
                    int x1i = (x0i + 1 < (int)HAL_GW) ? (x0i + 1) : x0i;
                    int bi0 = (row_in[x0i] * (256 - f0i) + row_in[x1i] * f0i + 128) >> 8;

                    int uo0 = (ui0 - 128) >> 1;
                    if (uo0 < 0) uo0 = 0; else if (uo0 > max_ui_out) uo0 = max_ui_out;
                    int x0o = uo0 >> 8, f0o = uo0 & 255;
                    int x1o = (x0o + 1 < (int)HAL_OW) ? (x0o + 1) : x0o;
                    int bo0 = (row_out[x0o] * (256 - f0o) + row_out[x1o] * f0o + 128) >> 8;

                    q += sq; rem += sr; if (rem >= w) { q++; rem -= w; }

                    int ui1 = (int)q - 128;
                    if (ui1 < 0) ui1 = 0; else if (ui1 > max_ui_in) ui1 = max_ui_in;
                    x0i = ui1 >> 8; f0i = ui1 & 255;
                    x1i = (x0i + 1 < (int)HAL_GW) ? (x0i + 1) : x0i;
                    int bi1 = (row_in[x0i] * (256 - f0i) + row_in[x1i] * f0i + 128) >> 8;

                    int uo1 = (ui1 - 128) >> 1;
                    if (uo1 < 0) uo1 = 0; else if (uo1 > max_ui_out) uo1 = max_ui_out;
                    x0o = uo1 >> 8; f0o = uo1 & 255;
                    x1o = (x0o + 1 < (int)HAL_OW) ? (x0o + 1) : x0o;
                    int bo1 = (row_out[x0o] * (256 - f0o) + row_out[x1o] * f0o + 128) >> 8;

                    q += sq; rem += sr; if (rem >= w) { q++; rem -= w; }

                    int yv0 = dy[x], yv1 = dy[x + 1u];
                    int scr0 = 255 - yv0;
                    int ai0 = (((bi0 * scr0) >> 8) * h_gain) >> 8;
                    int ao0 = (((bo0 * scr0) >> 8) * h_gain) >> 8;
                    int nv0 = yv0 + ((ai0 * 116 + ao0 * 112) >> 8);
                    dy[x] = (u8)(nv0 > 255 ? 255 : nv0);

                    int scr1 = 255 - yv1;
                    int ai1 = (((bi1 * scr1) >> 8) * h_gain) >> 8;
                    int ao1 = (((bo1 * scr1) >> 8) * h_gain) >> 8;
                    int nv1 = yv1 + ((ai1 * 116 + ao1 * 112) >> 8);
                    dy[x + 1u] = (u8)(nv1 > 255 ? 255 : nv1);

                    if (dc) {
                        int scrp = 255 - ((yv0 + yv1 + 1) >> 1);
                        int bip = (bi0 + bi1 + 1) >> 1;
                        int bop = (bo0 + bo1 + 1) >> 1;
                        int aip = (((bip * scrp) >> 8) * h_gain) >> 8;
                        int aop = (((bop * scrp) >> 8) * h_gain) >> 8;
                        int ncb = (int)dc[x] - ((aip * 76 + aop * 82) >> 8);
                        int ncr = (int)dc[x + 1u] + ((aip * 112 + aop * 184) >> 8);
                        dc[x]      = (i8)(ncb < -128 ? -128 : ncb > 127 ? 127 : ncb);
                        dc[x + 1u] = (i8)(ncr < -128 ? -128 : ncr > 127 ? 127 : ncr);
                    }
                    x += 2u;
                }
                if (x < x1) {
                    int ui0 = (int)q - 128;
                    if (ui0 < 0) ui0 = 0; else if (ui0 > max_ui_in) ui0 = max_ui_in;
                    int x0i = ui0 >> 8, f0i = ui0 & 255;
                    int x1i = (x0i + 1 < (int)HAL_GW) ? (x0i + 1) : x0i;
                    int bi0 = (row_in[x0i] * (256 - f0i) + row_in[x1i] * f0i + 128) >> 8;

                    int uo0 = (ui0 - 128) >> 1;
                    if (uo0 < 0) uo0 = 0; else if (uo0 > max_ui_out) uo0 = max_ui_out;
                    int x0o = uo0 >> 8, f0o = uo0 & 255;
                    int x1o = (x0o + 1 < (int)HAL_OW) ? (x0o + 1) : x0o;
                    int bo0 = (row_out[x0o] * (256 - f0o) + row_out[x1o] * f0o + 128) >> 8;

                    int yv0 = dy[x];
                    int scr0 = 255 - yv0;
                    int ai0 = (((bi0 * scr0) >> 8) * h_gain) >> 8;
                    int ao0 = (((bo0 * scr0) >> 8) * h_gain) >> 8;
                    int nv0 = yv0 + ((ai0 * 116 + ao0 * 112) >> 8);
                    dy[x] = (u8)(nv0 > 255 ? 255 : nv0);
                }
            }
        }
        Y_s = Y_e;
    }
}

/* ==================== b254 Amber JPEG Date Watermark ('YY  M  D) ==================== */
/* Amber #F59928 -> Y=168, signed Cb=-72, signed Cr=+55, 85% opacity (217/256) */
#define STAMP_Y     168
#define STAMP_CB    (-72)
#define STAMP_CR    55
#define STAMP_ALPHA 217

/* 7-segment masks: bits 0..6 = A(top), B(tr), C(br), D(bot), E(bl), F(tl), G(mid); bit 7 = apostrophe */
static u8 seg7_mask(char ch)
{
    static const u8 DIG[10] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
    if (ch >= '0' && ch <= '9') return DIG[ch - '0'];
    if (ch == '\'') return 0x80u;
    return 0u;
}

/* 6x8 dot-matrix bitmaps (each byte = 6 bits msb-5..lsb-0 for 6 columns) */
static void dot6x8_rows(char ch, u8 rows[8])
{
    static const u8 APOS[8] = { 0x18, 0x18, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00 };
    static const u8 DIGS[10][8] = {
        { 0x1e, 0x33, 0x37, 0x3b, 0x33, 0x33, 0x1e, 0x00 }, /* 0 */
        { 0x0c, 0x1c, 0x0c, 0x0c, 0x0c, 0x0c, 0x3f, 0x00 }, /* 1 */
        { 0x1e, 0x33, 0x03, 0x0e, 0x18, 0x30, 0x3f, 0x00 }, /* 2 */
        { 0x1e, 0x33, 0x03, 0x0e, 0x03, 0x33, 0x1e, 0x00 }, /* 3 */
        { 0x06, 0x0e, 0x1e, 0x36, 0x3f, 0x06, 0x06, 0x00 }, /* 4 */
        { 0x3f, 0x30, 0x3e, 0x03, 0x03, 0x33, 0x1e, 0x00 }, /* 5 */
        { 0x1e, 0x30, 0x3e, 0x33, 0x33, 0x33, 0x1e, 0x00 }, /* 6 */
        { 0x3f, 0x03, 0x06, 0x0c, 0x18, 0x18, 0x18, 0x00 }, /* 7 */
        { 0x1e, 0x33, 0x33, 0x1e, 0x33, 0x33, 0x1e, 0x00 }, /* 8 */
        { 0x1e, 0x33, 0x33, 0x1f, 0x03, 0x06, 0x1c, 0x00 }, /* 9 */
    };
    if (ch >= '0' && ch <= '9') {
        for (int r = 0; r < 8; r++) rows[r] = DIGS[ch - '0'][r];
    } else if (ch == '\'') {
        for (int r = 0; r < 8; r++) rows[r] = APOS[r];
    } else {
        for (int r = 0; r < 8; r++) rows[r] = 0u;
    }
}

static inline int iabs(int v) { return v < 0 ? -v : v; }

static inline int in_hbar(int x, int y, int x0, int x1, int yc, int t)
{
    int dy = iabs(y - yc);
    return dy <= t && x >= x0 && x <= x1 && (x - x0) >= dy && (x1 - x) >= dy;
}

static inline int in_vbar(int x, int y, int xc, int y0, int y1, int t)
{
    int dx = iabs(x - xc);
    return dx <= t && y >= y0 && y <= y1 && (y - y0) >= dx && (y1 - y) >= dx;
}

static int glyph_hit_7seg(int lx, int ly, int dw, int dh, char ch)
{
    u8 m = seg7_mask(ch);
    if (!m) return 0;
    int t = (dh * 109 + 1000) / 2000;
    if (t < 1) t = 1;
    int gap = t / 3;
    if (gap < 1) gap = 1;
    int xl = t, xr = dw - 1 - t;
    int yt = t, ym = dh / 2, yb = dh - 1 - t;
    if (m & 0x80u) {
        int xa = (dw * 2) / 3;
        return in_vbar(lx, ly, xa, yt, (dh * 28) / 100, t);
    }
    if ((m & 0x01u) && in_hbar(lx, ly, xl + gap, xr - gap, yt, t)) return 1;
    if ((m & 0x02u) && in_vbar(lx, ly, xr, yt + gap, ym - gap, t)) return 1;
    if ((m & 0x04u) && in_vbar(lx, ly, xr, ym + gap, yb - gap, t)) return 1;
    if ((m & 0x08u) && in_hbar(lx, ly, xl + gap, xr - gap, yb, t)) return 1;
    if ((m & 0x10u) && in_vbar(lx, ly, xl, ym + gap, yb - gap, t)) return 1;
    if ((m & 0x20u) && in_vbar(lx, ly, xl, yt + gap, ym - gap, t)) return 1;
    if ((m & 0x40u) && in_hbar(lx, ly, xl + gap, xr - gap, ym, t)) return 1;
    return 0;
}

/* Precompute small glyph hit buffer or direct eval inside bbox */
void g9g_stamp_band(u8 *dst_y, u8 *dst_c, u32 w, u32 h, u32 stride, int fmt,
                    u32 W, u32 H, u32 row0, int style, int yr, int mon, int day)
{
    if (style != G9G_STAMP_7SEG && style != G9G_STAMP_DOT) return;
    if (!W || !H || row0 >= H) return;

    int dh = (int)(H / 24u);
    if (dh < 16) dh = 16;
    int y_bot = (int)(H - (H * 4u) / 100u);
    int y_top = y_bot - dh;
    if (y_top < 0) y_top = 0;

    int b_y0 = (int)row0;
    int b_y1 = (int)(row0 + h);
    if (b_y1 <= y_top || b_y0 >= y_bot) return;

    int y2 = yr % 100; if (y2 < 0) y2 = 0;
    char txt[10];
    txt[0] = '\'';
    txt[1] = (char)('0' + (y2 / 10));
    txt[2] = (char)('0' + (y2 % 10));
    txt[3] = ' ';
    txt[4] = (mon >= 10) ? (char)('0' + (mon / 10)) : ' ';
    txt[5] = (char)('0' + (mon % 10));
    txt[6] = ' ';
    txt[7] = (day >= 10) ? (char)('0' + (day / 10)) : ' ';
    txt[8] = (char)('0' + (day % 10));
    txt[9] = 0;

    /* Exact character cell width & spacing so 7-seg and dot-matrix occupy identical footprint */
    int dw = (dh * 570 + 500) / 1000;
    int pitch = (dw * 61 + 32) / 64 + (dh * 14) / 100; /* char advance = chamfered digit + inter-digit gap */
    if (pitch <= dw) pitch = dw + 4;
    int skew = (dh * 5 + 50) / 100;                    /* 5% italic slant */
    int apost_adv = (pitch * 55) / 100;
    int space_adv = (pitch * 45) / 100;

    int total_w = 0;
    int x_off[9], c_w[9];
    for (int i = 0; i < 9; i++) {
        x_off[i] = total_w;
        if (txt[i] == '\'') { c_w[i] = dw; total_w += apost_adv; }
        else if (txt[i] == ' ') { c_w[i] = dw; total_w += space_adv; }
        else { c_w[i] = dw; total_w += (i == 8) ? dw : pitch; }
    }
    total_w += skew;

    int x_left = (int)(W - (W * 3u) / 100u) - total_w;
    if (x_left < 0) x_left = 0;
    int x_end = x_left + total_w;
    if (x_end > (int)w) x_end = (int)w;

    int ys = b_y0 > y_top ? b_y0 : y_top;
    int ye = b_y1 < y_bot ? b_y1 : y_bot;
    int hc = (fmt == 0) ? (int)h : (int)((h + 1u) >> 1);
    int inv_a = 256 - STAMP_ALPHA;

    /* Preload dot-matrix rows & geometry when style == G9G_STAMP_DOT */
    u8 d_bm[9][8];
    int step_x = (dw * 100) / 580; /* 6 cols */
    int step_y = (dh * 100) / 780; /* 8 rows */
    int r_dot = ((step_x < step_y ? step_x : step_y) * 80) / 200;
    if (r_dot < 1) r_dot = 1;
    int r_sq = r_dot * r_dot;
    int ox_dot = (dw - 5 * step_x) / 2;
    int oy_dot = (dh - 7 * step_y) / 2;
    if (style == G9G_STAMP_DOT) {
        for (int i = 0; i < 9; i++) dot6x8_rows(txt[i], d_bm[i]);
    }

    for (int gy = ys; gy < ye; gy++) {
        int y_loc = gy - y_top;
        int ly = gy - b_y0;
        int sh = ((dh - 1 - y_loc) * skew) / dh;
        u8 *yr = dst_y + (u32)ly * stride;
        int last_p2 = -1;

        int dot_row = -1, dy_dot = 0;
        if (style == G9G_STAMP_DOT) {
            int ry = (y_loc - oy_dot + (step_y >> 1)) / step_y;
            if (ry >= 0 && ry < 8) {
                dot_row = ry;
                dy_dot = y_loc - (oy_dot + ry * step_y);
            }
        }

        for (int gx = x_left; gx < x_end; gx++) {
            int gx_unskew = gx - x_left - sh;
            if (gx_unskew < 0) continue;

            int hit = 0;
            for (int ci = 0; ci < 9; ci++) {
                if (txt[ci] == ' ') continue;
                int lx = gx_unskew - x_off[ci];
                if (lx < 0) break;
                if (lx >= c_w[ci]) continue;

                if (style == G9G_STAMP_7SEG) {
                    if (glyph_hit_7seg(lx, y_loc, dw, dh, txt[ci])) { hit = 1; break; }
                } else if (dot_row >= 0) {
                    int rx = (lx - ox_dot + (step_x >> 1)) / step_x;
                    if (rx >= 0 && rx < 6 && (d_bm[ci][dot_row] & (1u << (5 - rx)))) {
                        int dx_dot = lx - (ox_dot + rx * step_x);
                        /* Rounded-square dot distance: chebyshev + euclidean blend */
                        int dsq = dx_dot * dx_dot + dy_dot * dy_dot;
                        int m_ax = iabs(dx_dot) > iabs(dy_dot) ? iabs(dx_dot) : iabs(dy_dot);
                        if (m_ax <= r_dot && dsq <= (r_sq * 135) / 100) { hit = 1; break; }
                    }
                }
            }
            if (!hit) continue;

            yr[gx] = (u8)((inv_a * (int)yr[gx] + STAMP_ALPHA * STAMP_Y) >> 8);
            if (dst_c) {
                int cy = (fmt == 0) ? ly : (ly >> 1);
                if (cy >= 0 && cy < hc && (fmt == 0 || (gy & 1) == 0)) {
                    i8 *cr = (i8 *)(dst_c + (u32)cy * stride);
                    int p2 = (gx & ~1);
                    if (p2 != last_p2 && p2 + 1 < (int)w) {
                        last_p2 = p2;
                        int ncb = (inv_a * (int)cr[p2]      + STAMP_ALPHA * STAMP_CB) >> 8;
                        int ncr = (inv_a * (int)cr[p2 + 1]  + STAMP_ALPHA * STAMP_CR) >> 8;
                        cr[p2]     = (i8)(ncb < -128 ? -128 : ncb > 127 ? 127 : ncb);
                        cr[p2 + 1] = (i8)(ncr < -128 ? -128 : ncr > 127 ? 127 : ncr);
                    }
                }
            }
        }
    }
}

#ifndef G9G_HOST
#include "grain.h"
typedef int  (*fw_blend_t)(u32 *rq);
typedef void (*fw_flush_t)(void *a, u32 len);
typedef int  (*fw_chgpri_t)(int tid, int pri);
typedef int  (*fw_gettid_t)(int *tid);
typedef u32  (*fw_ticks_t)(void);
#define FW_BLEND   ((fw_blend_t)0x000e31d3)
#define FW_FLUSH   ((fw_flush_t)0x00020bb3)
#define FW_CHGPRI  ((fw_chgpri_t)0x0002ce19)
#define FW_GETTID  ((fw_gettid_t)0x0002e6f1)
#define FW_TICKS   ((fw_ticks_t)0x000325e9)
#define SITE       0x000e3b52u
#define IDLE_MS    1500u
static const u8 ORIG[4] = { 0xff, 0xf7, 0x3e, 0xfb };

volatile u32 nova_g9_cfg;
volatile u32 nova_g9_stats[9];
volatile u32 nova_g9_step = 1u;
extern volatile u32 grain_req;
static u32 s_rows, s_W, s_H, s_src, s_mode, s_cls, s_started, s_tend, s_hold, s_seed, s_band;
static int s_is_bw, s_yr, s_mon, s_day;

static u8 *cpu_ptr(u32 a)
{
    if (a - 0x20000000u < 0x10000000u) return (u8 *)a;
    if (a < 0x50000000u) return (u8 *)(a & 0x0fffffffu);
    return (u8 *)((a & 0x0fffffffu) - 0x40000000u);
}

static void cpy(u8 *d, const u8 *s, u32 n)
{
    if ((((u32)d | (u32)s | n) & 3u) == 0) {
        u32 *dw = (u32 *)d; const u32 *sw = (const u32 *)s; n >>= 2;
        while (n--) *dw++ = *sw++;
    } else {
        while (n--) *d++ = *s++;
    }
}

static int probe_bw_chroma(const u8 *ac, u32 w, u32 hc, u32 st)
{
    if (g9g_cfg_bw_hint) return 1;
    const i8 *p0 = (const i8 *)ac;
    i8 b0 = p0[0], r0 = p0[1];
    u32 ny = hc < 8u ? hc : 8u;
    u32 np = (w >> 1) < 8u ? (w >> 1) : 8u;
    for (u32 iy = 0; iy < ny; iy++) {
        u32 y = (iy * hc) / ny;
        const i8 *row = (const i8 *)(ac + y * st);
        for (u32 ix = 0; ix < np; ix++) {
            u32 p = (ix * (w >> 1)) / np;
            int db = (int)row[2u * p] - (int)b0;
            int dr = (int)row[2u * p + 1u] - (int)r0;
            if (db < -2 || db > 2 || dr < -2 || dr > 2) return 0;
        }
    }
    return 1;
}

int nova_g9_blend(u32 *rq)
{
    int r = FW_BLEND(rq);
    u32 cfg = nova_g9_cfg, w, h, st, hc, W, H, src, now, t0, row0;
    const u32 *full;
    int tid = 0, lvl, sp, hl;
    nova_g9_stats[0]++;
    if (!(cfg & G9G_CFG_ON) || rq[19] != 0) return r;
    lvl = (int)(cfg & 3u);
    sp = (int)((cfg >> G9G_CFG_STAMP_SHIFT) & 3u);
    hl = (int)((cfg >> G9G_CFG_HAL_SHIFT) & 3u);
    w = rq[1]; h = rq[2]; st = rq[10];
    if ((lvl < G9G_LOW && sp == G9G_STAMP_OFF && hl == G9G_HAL_OFF) || !w || !h || w > G9G_MAXW || st < w || (rq[0] != 0 && rq[0] != 1)) {
        nova_g9_stats[4]++;
        return r;
    }
    hc = rq[0] == 0 ? h : (h + 1u) >> 1;
    full = rq - (0x13c / 4); W = full[1]; H = full[2]; src = full[5];
    if (W != w || H < h || H > 0x4000u) H = h;
    t0 = now = FW_TICKS();
    if (!s_rows || W != s_W || H != s_H || src != s_src) {
        u32 q = grain_req, n = q >> 1;
        s_rows = 0; s_W = W; s_H = H; s_src = src; s_band = 0; nova_g9_stats[6]++;
        if (now - s_tend >= IDLE_MS) { s_started = n - 1; s_hold = 0; }
        s_started++;
        if ((int)(n - s_started) > 0) s_hold = 1;
        if (!(q & 1u)) s_mode = 0, nova_g9_stats[3]++;
        else if (s_hold && (lvl > 0 || hl > 0)) s_mode = 0, nova_g9_stats[2]++;
        else s_mode = 1;
        s_cls = W * H >= 12000000u ? 3 : W * H >= 6000000u ? 2 : 1;
        s_seed = fmix(now ^ (n * 0x9e3779b9u) ^ 0x6a09e667u);
        s_is_bw = probe_bw_chroma(cpu_ptr(rq[6]), w, hc, st);
        if (sp) {
            st_rtc_t t;
            st_rtc_get(&t);
            s_yr  = (int)t.year;
            s_mon = (t.mon >= 1 && t.mon <= 12) ? (int)t.mon : 1;
            s_day = (t.day >= 1 && t.day <= 31) ? (int)t.day : 1;
        }
    }
    row0 = s_rows;
    s_rows += h; if (s_rows >= H) s_rows = 0;

    u8 *A = cpu_ptr(rq[5]), *Ac = cpu_ptr(rq[6]), *D = cpu_ptr(rq[12]), *Dc = cpu_ptr(rq[13]);
    if (s_mode) {
        FW_GETTID(&tid);
        if (tid == 58) FW_CHGPRI(tid, 154);
        if (lvl > 0) {
            u32 seed = s_seed ^ (++s_band * 0x51ed270bu); nova_g9_stats[8] = seed;
            g9g_band_step(A, D, w, h, st, lvl, (int)s_cls, seed, nova_g9_step);
            if (g9g_cfg_engine == G9G_ENG_FILM && g9g_cfg_chroma && !s_is_bw) {
                g9g_chroma_band(A, Ac, Dc, w, h, st, (int)rq[0], lvl, (int)s_cls, seed);
            } else {
                cpy(Dc, Ac, st * hc);
            }
        } else {
            cpy(D, A, st * h);
            cpy(Dc, Ac, st * hc);
        }
        if (hl > 0) {
            int lin_ok = (full[0] == rq[0] && full[1] == w && full[2] == H && full[3] == st && full[4] == st && full[5] != 0u);
            u8 *fy = lin_ok ? cpu_ptr(full[5]) : 0;
            u8 *fc = (lin_ok && !s_is_bw && full[6] != 0u) ? cpu_ptr(full[6]) : 0;
            if (fy && row0 + h < H) {
                u32 gh = (H * HAL_GW + (w >> 1)) / w;
                if (gh < 8u) gh = 8u;
                u32 la = (8u * H) / gh + 16u;
                if (la > H - (row0 + h)) la = H - (row0 + h);
                FW_FLUSH(fy + (row0 + h) * st, la * st);
                if (fc) {
                    u32 cy0 = rq[0] == 0 ? (row0 + h) : ((row0 + h) >> 1);
                    u32 cla = rq[0] == 0 ? la : ((la + 1u) >> 1);
                    FW_FLUSH(fc + cy0 * st, cla * st);
                }
            }
            g9g_halation_band(A, Ac, D, Dc, w, h, st, (int)rq[0], hl, s_is_bw, row0, H, fy, fc);
        }
        if (sp) g9g_stamp_band(D, Dc, w, h, st, (int)rq[0], W, H, row0, sp, s_yr, s_mon, s_day);
        FW_FLUSH(D, st * h); FW_FLUSH(Dc, st * hc);
        FW_FLUSH(A, st * h); FW_FLUSH(Ac, st * hc);
        if (tid == 58) FW_CHGPRI(tid, 44);
        nova_g9_stats[1]++;
        s_tend = FW_TICKS(); nova_g9_stats[5] = s_tend - t0; nova_g9_stats[7] = s_cls | (u32)lvl << 8;
    } else {
        if (sp) {
            g9g_stamp_band(D, Dc, w, h, st, (int)rq[0], W, H, row0, sp, s_yr, s_mon, s_day);
            FW_FLUSH(D, st * h); FW_FLUSH(Dc, st * hc);
        }
        s_tend = FW_TICKS();
    }
    return r;
}

static int bl_ok(u32 from, u32 to) { i32 off = (i32)((to & ~1u) - (from + 4)); return off >= -0x1000000 && off < 0x1000000; }
static void bl_enc(u32 from, u32 to, u8 *o)
{
    i32 off = (i32)((to & ~1u) - (from + 4));
    u32 s = ((u32)off >> 24) & 1, i1 = ((u32)off >> 23) & 1, i2 = ((u32)off >> 22) & 1;
    u32 j1 = (~(i1 ^ s)) & 1, j2 = (~(i2 ^ s)) & 1;
    u32 hi = 0xf000 | (s << 10) | (((u32)off >> 12) & 0x3ff), lo = 0xd000 | (j1 << 13) | (j2 << 11) | (((u32)off >> 1) & 0x7ff);
    o[0] = (u8)hi; o[1] = (u8)(hi >> 8); o[2] = (u8)lo; o[3] = (u8)(lo >> 8);
}
static int is4(u32 a, const u8 *b) { return p_peek8(a) == b[0] && p_peek8(a + 1) == b[1] && p_peek8(a + 2) == b[2] && p_peek8(a + 3) == b[3]; }

int g9g_hook_set3(int level, int stamp, int hal)
{
    u8 b[4];
    if (level < G9G_OFF) level = G9G_OFF;
    if (level > G9G_HIGH) level = G9G_HIGH;
    if (stamp < G9G_STAMP_OFF || stamp > G9G_STAMP_DOT) stamp = G9G_STAMP_OFF;
    if (hal < G9G_HAL_OFF || hal > G9G_HAL_HIGH) hal = G9G_HAL_OFF;
    if (level == G9G_OFF && stamp == G9G_STAMP_OFF && hal == G9G_HAL_OFF) { g9g_hook_off(); return 0; }
    if (!bl_ok(SITE, (u32)nova_g9_blend)) return -3;
    bl_enc(SITE, (u32)nova_g9_blend, b);
    if (!is4(SITE, ORIG) && !is4(SITE, b)) return -1;
    nova_g9_cfg = G9G_CFG_ON
                | (stamp ? G9G_CFG_STAMP : 0u)
                | (hal ? G9G_CFG_HAL : 0u)
                | ((u32)hal << G9G_CFG_HAL_SHIFT)
                | ((u32)stamp << G9G_CFG_STAMP_SHIFT)
                | (u32)level;
    if (!is4(SITE, b)) p_code_patch(SITE, b, 4);
    return 0;
}

int g9g_hook_set2(int level, int stamp) { return g9g_hook_set3(level, stamp, g9g_cfg_hal); }
int g9g_hook_set(int level) { return g9g_hook_set3(level, g9g_cfg_stamp, g9g_cfg_hal); }

void g9g_hook_off(void)
{
    u8 b[4];
    nova_g9_cfg = 0;
    bl_enc(SITE, (u32)nova_g9_blend, b);
    if (is4(SITE, b)) p_code_patch(SITE, ORIG, 4);
}
int g9g_hook_on(void) { u8 b[4]; bl_enc(SITE, (u32)nova_g9_blend, b); return is4(SITE, b); }
#endif
