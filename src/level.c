#include "level.h"
#include "plat.h"
#include "i18n.h"

int level_cfg_size = 0;   /* 0=Stock, 1=Compact, 2=Mini */
int level_cfg_nobg = 0;   /* 0=Keep translucent backdrop (default), 1=Hide backdrop */

static int lvl_ok = 1;

#ifdef __arm__

/* Firmware v1.2 addresses (all PB1 / RAM sites identical in v1.2 & v1.3) */
#define LEVEL_SITE       0x009e3878u   /* PB1 Roll+Pitch entry; stock: 2d e9 f0 4f (push.w {r4-r11, lr}) */
#define FN_LVL_VIS       0x009e3790u
#define FN_LVL_RECT      0x009f4888u
#define FN_LVL_SCRW      0x009f7490u
#define FN_LVL_SELFIE    0x00a30e38u
#define FN_LVL_DRAW      0x009f7b68u
#define TAB_LVL_TAN      0x00b515bau   /* const u16[46], Q10 tangent 0..1024 */
#define RAM_LVL_SENS     0x03dfce90u   /* +1629 ori, +1630 roll10, +1632 pitch10, +1668 rect_p1 */
#define RAM_LVL_P0       0x03e005c3u   /* u8 rect_p0 */

static const u8 LEVEL_ORIG[4] = { 0x2du, 0xe9u, 0xf0u, 0x4fu };

typedef struct {
    int r_start[2];
    int r_max[2];
    int ref_gap[2];
    int ref_len[2];
    int p_half[2];
    int p_bar[2];
    int p_travel[2];
} lvl_preset_t;

/* Spatial presets for Plane A logical canvas: [0]=LCD 320x240/360x240, [1]=EVF/wide 480x360/640x360 */
static const lvl_preset_t LVL_PRESETS[3] = {
    /* 0 = Stock */
    { { 46, 54 }, {   0,   0 }, { 57, 68 }, { 10, 12 }, { 32, 38 }, { 12, 14 }, { 31, 36 } },
    /* 1 = Compact */
    { { 28, 40 }, {  72, 105 }, { 36, 52 }, {  7, 10 }, { 18, 26 }, {  7, 10 }, { 18, 26 } },
    /* 2 = Mini */
    { { 20, 29 }, {  48,  70 }, { 26, 38 }, {  5,  7 }, { 12, 18 }, {  5,  7 }, { 12, 18 } },
};

/* Q10 cos(0..45 deg): keeps Euclidean wing length constant across tilt angles */
static const u16 LVL_COS[46] = {
    1024, 1024, 1023, 1023, 1022, 1020, 1018, 1016, 1014, 1011, 1008, 1005,
    1002,  998,  994,  989,  984,  979,  974,  968,  962,  956,  949,  943,
     935,  928,  920,  912,  904,  896,  887,  878,  868,  859,  849,  839,
     829,  818,  807,  796,  784,  773,  761,  749,  737,  724,
};

static int clamp_lvl(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void clip_draw(int rx0, int rx1, int ry0, int ry1, int x0, int x1, int y0, int y1, u32 col)
{
    if (x0 < rx0) x0 = rx0;
    if (x1 > rx1) x1 = rx1;
    if (y0 < ry0) y0 = ry0;
    if (y1 > ry1) y1 = ry1;
    if (x0 < x1 && y0 < y1) {
        ((void (*)(u32, u32, u32, u32, u32, u32))(FN_LVL_DRAW | 1u))(
            (u32)y0, (u32)y1, (u32)x0, (u32)x1, col, 1u);
    }
}

static void level_on_draw(void)
{
    if (((u32 (*)(void))(FN_LVL_VIS | 1u))() == 0u) return;

    u8 ori = *(volatile u8 *)(RAM_LVL_SENS + 1629u);
    int portrait = 0;
    if (ori == 1u || ori == 3u) portrait = 0;
    else if (ori == 6u || ori == 8u) portrait = 1;
    else return;

    i16 roll10 = *(volatile i16 *)(RAM_LVL_SENS + 1630u);
    i16 pitch10 = *(volatile i16 *)(RAM_LVL_SENS + 1632u);

    int r;
    if (ori == 1u) r = roll10;
    else if (ori == 3u) r = (roll10 >= 0) ? (roll10 - 1800) : (roll10 + 1800);
    else if (ori == 6u) r = (i16)((u16)roll10 - 900u);
    else r = (i16)((u16)roll10 + 900u);

    int roll_deg = clamp_lvl(r / 10, -45, 45);
    if (((u32 (*)(void))(FN_LVL_SELFIE | 1u))() == 1u) roll_deg = -roll_deg;

    int p = pitch10;
    if (p > 900) p -= 1800;
    else if (p < -900) p += 1800;
    int pitch_deg = clamp_lvl(p / 10, -10, 10);
    if (ori == 1u || ori == 6u) pitch_deg = -pitch_deg;

    u16 rect[4];
    u32 p0 = *(volatile u8 *)RAM_LVL_P0;
    u32 p1 = *(volatile u16 *)(RAM_LVL_SENS + 1668u);
    ((void (*)(u32, u32, u16 *))(FN_LVL_RECT | 1u))(p0, p1, rect);

    int ry0 = rect[0], ry1 = rect[1], rx0 = rect[2], rx1 = rect[3];
    int cy = (ry0 + ry1) >> 1;
    int cx = (rx0 + rx1) >> 1;
    if (portrait) cx -= 1;

    int hw = (int)(((u32 (*)(void))(FN_LVL_SCRW | 1u))() >> 1);

    int sz = clamp_lvl(level_cfg_size, 0, 2);
    const lvl_preset_t *pr = &LVL_PRESETS[sz];
    int widx = ((rx1 - rx0) > 400 || (ry1 - ry0) > 280) ? 1 : 0;

    int ref_gap = pr->ref_gap[widx];
    int ref_len = pr->ref_len[widx];
    int p_half = pr->p_half[widx];
    int p_bar = pr->p_bar[widx];
    int p_travel = pr->p_travel[widx];

    u32 c_w = 2u;
    u32 c_roll = (roll_deg == 0) ? 7u : 6u;
    u32 c_pitch = (pitch_deg == 0) ? 7u : 6u;

    int abs_roll = (roll_deg < 0) ? -roll_deg : roll_deg;
    u32 tan_v = ((const u16 *)TAB_LVL_TAN)[abs_roll];
    u32 cos_v = LVL_COS[abs_roll];
    int s_start = (int)(((u32)pr->r_start[widx] * cos_v + 512u) >> 10);
    if (s_start < 1) s_start = 1;
    int s_end = hw;
    if (pr->r_max[widx] > 0) {
        int lim = (int)(((u32)pr->r_max[widx] * cos_v + 512u) >> 10);
        if (lim < s_end) s_end = lim;
    }
    int p_off = (pitch_deg * p_travel) / 10;

    /* 0. Optional stock-style translucent dark pitch backdrops (PAL[230] = 50% dark grey) */
    if (!level_cfg_nobg) {
        if (!portrait) {
            clip_draw(rx0, rx1, ry0, ry1, cx - p_half - p_bar, cx - p_half, cy - p_travel, cy + p_travel + 1, 230u);
            clip_draw(rx0, rx1, ry0, ry1, cx + p_half, cx + p_half + p_bar, cy - p_travel, cy + p_travel + 1, 230u);
        } else {
            clip_draw(rx0, rx1, ry0, ry1, cx - p_travel, cx + p_travel + 1, cy - p_half - p_bar, cy - p_half, 230u);
            clip_draw(rx0, rx1, ry0, ry1, cx - p_travel, cx + p_travel + 1, cy + p_half, cy + p_half + p_bar, 230u);
        }
    }

    /* 1. White reference roll ticks & pitch center ticks */
    if (!portrait) {
        clip_draw(rx0, rx1, ry0, ry1, cx - ref_gap - ref_len, cx - ref_gap, cy, cy + 1, c_w);
        clip_draw(rx0, rx1, ry0, ry1, cx + ref_gap, cx + ref_gap + ref_len, cy, cy + 1, c_w);
        clip_draw(rx0, rx1, ry0, ry1, cx - p_half - p_bar, cx - p_half, cy, cy + 1, c_w);
        clip_draw(rx0, rx1, ry0, ry1, cx + p_half, cx + p_half + p_bar, cy, cy + 1, c_w);
    } else {
        clip_draw(rx0, rx1, ry0, ry1, cx, cx + 1, cy - ref_gap - ref_len, cy - ref_gap, c_w);
        clip_draw(rx0, rx1, ry0, ry1, cx, cx + 1, cy + ref_gap, cy + ref_gap + ref_len, c_w);
        clip_draw(rx0, rx1, ry0, ry1, cx, cx + 1, cy - p_half - p_bar, cy - p_half, c_w);
        clip_draw(rx0, rx1, ry0, ry1, cx, cx + 1, cy + p_half, cy + p_half + p_bar, c_w);
    }

    /* 2. Batched roll wing lines with constant cosine-scaled radial length */
    if (s_end >= s_start) {
        if (!portrait) {
            int sgn = (roll_deg < 0) ? 1 : -1;
            int s0 = s_start;
            int cur_d = (((int)tan_v * s_start) >> 10) * sgn;
            for (int s = s_start + 1; s <= s_end + 1; s++) {
                int d = (s <= s_end) ? ((((int)tan_v * s) >> 10) * sgn) : (cur_d + 1);
                if (s > s_end || d != cur_d) {
                    int s1 = s - 1;
                    clip_draw(rx0, rx1, ry0, ry1, cx + s0, cx + s1 + 1, cy + cur_d, cy + cur_d + 1, c_roll);
                    clip_draw(rx0, rx1, ry0, ry1, cx - s1, cx - s0 + 1, cy - cur_d, cy - cur_d + 1, c_roll);
                    s0 = s;
                    cur_d = d;
                }
            }
        } else {
            int sgn = (roll_deg < 0) ? -1 : 1;
            int s0 = s_start;
            int cur_d = (((int)tan_v * s_start) >> 10) * sgn;
            for (int s = s_start + 1; s <= s_end + 1; s++) {
                int d = (s <= s_end) ? ((((int)tan_v * s) >> 10) * sgn) : (cur_d + 1);
                if (s > s_end || d != cur_d) {
                    int s1 = s - 1;
                    clip_draw(rx0, rx1, ry0, ry1, cx + cur_d, cx + cur_d + 1, cy + s0, cy + s1 + 1, c_roll);
                    clip_draw(rx0, rx1, ry0, ry1, cx - cur_d, cx - cur_d + 1, cy - s1, cy - s0 + 1, c_roll);
                    s0 = s;
                    cur_d = d;
                }
            }
        }
    }

    /* 3. Moving pitch bars */
    if (!portrait) {
        clip_draw(rx0, rx1, ry0, ry1, cx - p_half - p_bar, cx - p_half, cy + p_off, cy + p_off + 1, c_pitch);
        clip_draw(rx0, rx1, ry0, ry1, cx + p_half, cx + p_half + p_bar, cy + p_off, cy + p_off + 1, c_pitch);
    } else {
        clip_draw(rx0, rx1, ry0, ry1, cx + p_off, cx + p_off + 1, cy - p_half - p_bar, cy - p_half, c_pitch);
        clip_draw(rx0, rx1, ry0, ry1, cx + p_off, cx + p_off + 1, cy + p_half, cy + p_half + p_bar, c_pitch);
    }
}

static int enc_bw(u32 from, u32 to, u8 out[4])
{
    i32 d = (i32)to - ((i32)from + 4);
    if (d < -0x1000000 || d > 0xfffffe || (d & 1)) return -1;
    u32 u = (u32)d;
    u32 s = (u >> 24) & 1u;
    u32 i1 = ((u >> 23) ^ s ^ 1u) & 1u;
    u32 i2 = ((u >> 22) ^ s ^ 1u) & 1u;
    u16 hw1 = (u16)(0xf000u | (s << 10) | ((u >> 12) & 0x3ffu));
    u16 hw2 = (u16)(0x9000u | (i1 << 13) | (i2 << 11) | ((u >> 1) & 0x7ffu));
    out[0] = (u8)hw1;
    out[1] = (u8)(hw1 >> 8);
    out[2] = (u8)hw2;
    out[3] = (u8)(hw2 >> 8);
    return 0;
}

static int same4(u32 a, const u8 b[4])
{
    for (u32 i = 0u; i < 4u; i++) {
        if (p_peek8(a + i) != b[i]) return 0;
    }
    return 1;
}

int level_apply(void)
{
    u8 bw[4];
    level_cfg_size = clamp_lvl(level_cfg_size, 0, 2);
    level_cfg_nobg = level_cfg_nobg ? 1 : 0;

    if (level_cfg_size == 0 && level_cfg_nobg == 0) {
        level_remove();
        return 0;
    }

    if (enc_bw(LEVEL_SITE, ((u32)&level_on_draw) & ~1u, bw) != 0) {
        lvl_ok = 0;
        return -1;
    }
    if (!same4(LEVEL_SITE, LEVEL_ORIG) && !same4(LEVEL_SITE, bw)) {
        lvl_ok = 0;
        return -1;
    }
    if (!same4(LEVEL_SITE, bw)) {
        p_code_patch(LEVEL_SITE, bw, 4u);
    }
    lvl_ok = 1;
    return 0;
}

void level_remove(void)
{
    u8 bw[4];
    if (enc_bw(LEVEL_SITE, ((u32)&level_on_draw) & ~1u, bw) == 0 && same4(LEVEL_SITE, bw)) {
        p_code_patch(LEVEL_SITE, LEVEL_ORIG, 4u);
    }
    lvl_ok = 1;
}

#else

int level_apply(void)
{
    if (level_cfg_size < 0) level_cfg_size = 0;
    if (level_cfg_size > 2) level_cfg_size = 2;
    level_cfg_nobg = level_cfg_nobg ? 1 : 0;
    lvl_ok = 1;
    return 0;
}

void level_remove(void)
{
    lvl_ok = 1;
}

#endif

const char *level_status(void)
{
    return lvl_ok ? tr("Level gauge updated") : tr("Level gauge patch mismatch");
}
