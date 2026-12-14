/* peaking.c -- Zero-CPU hardware VOU focus peaking override for Lumix GX85.
 *
 * Hooks eLdVOU_SetPeaking (0x001b8f5e v1.2 -> 0x001b8fea v1.3) with a 4-byte Thumb-2 B.W.
 * Preserves the unmodified 80-byte firmware request in pk_stock[out] so disabling or tuning
 * can re-push cleanly onto the active display plane without rebooting or CPU per-frame work. */
#include "peaking.h"
#include "plat.h"
#include "i18n.h"

#define PEAK_SITE      0x001b8f5eu   /* v1.2 -> v1.3 0x001b8feau (push {r4, lr}; sub sp, #80) */
#define PEAK_VOU_INIT  0x01d76234u   /* u32[2] active/init flag per output plane (0=LCD, 1=EVF/HDMI) */
#define PEAK_VOU_CACHE 0x01df8618u   /* 2 x 80-byte cached eLdVOU_SetPeaking structs in RAM */
#define PEAK_GAIN_BASE 0x0206e264u   /* base ptr -> +0xfb8 ptr -> +18 u16 liveview gain */

static const u8 PEAK_ORIG[4] = { 0x10, 0xb5, 0x94, 0xb0 };

int peak_cfg_sens;
int peak_cfg_noiso = 1;
int peak_cfg_color;

static u8  pk_stock[2][80];
static u8  pk_have[2];
static u16 pk_last_th;
static int pk_patched;
static char pk_st[64];
static char pk_inf[32];

static u32 rd32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static u16 rd16(const u8 *p)
{
    return (u16)p[0] | ((u16)p[1] << 8);
}

static void wr32(u8 *p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
    p[2] = (u8)(v >> 16);
    p[3] = (u8)(v >> 24);
}

static void wr16(u8 *p, u16 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
}

static void cpy80(u8 *dst, const u8 *src)
{
    for (int i = 0; i < 80; i++) dst[i] = src[i];
}

static void set_str(char *dst, int cap, const char *s)
{
    int i = 0;
    while (s[i] && i < cap - 1) { dst[i] = s[i]; i++; }
    dst[i] = 0;
}

static int peak_is_active(void)
{
    return peak_cfg_sens || peak_cfg_color;
}

static void fmt_info(int active)
{
    if (!active) {
        set_str(pk_inf, sizeof pk_inf, tr("Off"));
        return;
    }
    if (!pk_last_th) {
        set_str(pk_inf, sizeof pk_inf, tr("On"));
        return;
    }
    char *p = pk_inf;
    *p++ = 'T'; *p++ = 'h'; *p++ = ':';
    u32 t = pk_last_th;
    if (t >= 100u) { *p++ = (char)('0' + (t / 100u)); t %= 100u; *p++ = (char)('0' + (t / 10u)); *p++ = (char)('0' + (t % 10u)); }
    else if (t >= 10u) { *p++ = (char)('0' + (t / 10u)); *p++ = (char)('0' + (t % 10u)); }
    else { *p++ = (char)('0' + t); }
    *p = 0;
}

#ifdef __arm__
/* Exact piecewise gain multiplier (x256, 256..768) mirrored from vAF_CalPeakingSet 0x275544..0x275596 */
static u32 iso_mult_256(void)
{
    u32 gp = *(volatile u32 *)(PEAK_GAIN_BASE + 0xfb8u);
    if (gp < 0x01000000u || gp >= 0x08000000u) return 256u;
    u32 g = *(volatile u16 *)(gp + 18u);
    if (g <= 256u) return 256u;
    if (g <= 512u) return 256u + ((g - 256u) * 128u) / 256u;
    if (g <= 1024u) return 384u + ((g - 512u) * 128u) / 512u;
    if (g < 2048u) return 512u + ((g - 1024u) * 256u) / 1023u;
    return 768u;
}
#else
static u32 iso_mult_256(void) { return 256u; }
#endif

static void apply_overrides(u8 *mod)
{
    static const u8 PAL[6][3] = {
        {   0u, 255u, 255u }, /* Cyan */
        { 255u,   0u, 255u }, /* Magenta */
        { 255u,  24u,  48u }, /* Neon red */
        {  57u, 255u,  20u }, /* Lime */
        { 255u, 255u, 255u }, /* Pure white */
        { 255u, 176u,   0u }, /* Amber */
    };
    static const u16 PCT[4] = { 100u, 65u, 45u, 28u };

    if (!peak_is_active()) return;
    if (rd32(mod + 52) == 0u) return;

    u32 th = rd16(mod + 56);
    if (peak_cfg_sens >= 1 && peak_cfg_sens <= 3) {
        if (peak_cfg_noiso) {
            u32 m = iso_mult_256();
            if (m > 256u) th = (th * 256u + (m >> 1)) / m;
        }
        th = (th * PCT[peak_cfg_sens] + 50u) / 100u;
    } else if (peak_cfg_sens == 4) {
        th = 8u;
    } else if (peak_cfg_sens == 5) {
        th = 4u;
    }
    if (th < 1u) th = 1u;
    if (th > 254u) th = 254u;
    wr16(mod + 56, (u16)th);

    if (peak_cfg_color >= 1 && peak_cfg_color <= 6) {
        const u8 *c = PAL[peak_cfg_color - 1];
        wr32(mod + 4, 0u);  /* RGB mode -> eLdVOU_SetPeaking converts to YCbCr */
        mod[48] = c[0];
        mod[49] = c[1];
        mod[50] = c[2];
    }

    pk_last_th = (u16)th;
    fmt_info(1);
}

#ifdef __arm__
__asm__(
    "  .syntax unified\n"
    "  .thumb\n"
    "  .text\n"
    "  .global peaking_orig_call\n"
    "  .type peaking_orig_call, %function\n"
    "  .thumb_func\n"
    "peaking_orig_call:\n"
    "  push {r4, lr}\n"
    "  sub sp, #80\n"
    "  ldr r12, 1f\n"
    "  bx r12\n"
    "  .align 2\n"
    "1: .word 0x001b8f63\n"
);
extern u32 peaking_orig_call(const void *arg80);

u32 peaking_on_set(const u8 *arg80)
{
    if (!arg80) return peaking_orig_call(arg80);
    u32 out = rd32(arg80);
    if (out < 2u) {
        cpy80(pk_stock[out], arg80);
        pk_have[out] = 1u;
    }
    u8 mod[80];
    cpy80(mod, arg80);
    apply_overrides(mod);
    return peaking_orig_call(mod);
}

static int enc_bw(u32 at, u32 to, u8 out[4])
{
    int off = (int)((to & ~1u) - (at + 4u));
    if (off < -0x1000000 || off > 0xfffffe) return -1;
    u32 o = (u32)off, s = (o >> 24) & 1u, i1 = (o >> 23) & 1u, i2 = (o >> 22) & 1u;
    u16 h1 = (u16)(0xf000u | (s << 10) | ((o >> 12) & 0x3ffu));
    u16 h2 = (u16)(0x9000u | (((~(i1 ^ s)) & 1u) << 13) | (((~(i2 ^ s)) & 1u) << 11) | ((o >> 1) & 0x7ffu));
    out[0] = (u8)h1; out[1] = (u8)(h1 >> 8);
    out[2] = (u8)h2; out[3] = (u8)(h2 >> 8);
    return 0;
}

static int same4(u32 a, const u8 *b)
{
    return p_peek8(a) == b[0] && p_peek8(a + 1) == b[1] && p_peek8(a + 2) == b[2] && p_peek8(a + 3) == b[3];
}
#else
static u32 peaking_orig_call(const void *arg80) { (void)arg80; return 0u; }
u32 peaking_on_set(const u8 *arg80)
{
    if (!arg80) return 0u;
    u32 out = rd32(arg80);
    if (out < 2u) { cpy80(pk_stock[out], arg80); pk_have[out] = 1u; }
    u8 mod[80];
    cpy80(mod, arg80);
    apply_overrides(mod);
    return 0u;
}
#endif

static void push_cached(int apply)
{
    for (u32 out = 0u; out < 2u; out++) {
#ifdef __arm__
        if (!pk_have[out] && *(volatile u32 *)(PEAK_VOU_INIT + out * 4u) == 1u) {
            const u8 *cache = (const u8 *)(PEAK_VOU_CACHE + out * 80u);
            if (rd32(cache) == out) {
                cpy80(pk_stock[out], cache);
                pk_have[out] = 1u;
            }
        }
#endif
        if (!pk_have[out]) continue;
        if (apply) {
            if (rd32(pk_stock[out] + 52) != 0u) {
                u8 mod[80];
                cpy80(mod, pk_stock[out]);
                apply_overrides(mod);
                peaking_orig_call(mod);
            }
        } else {
            peaking_orig_call(pk_stock[out]);
        }
    }
}

int peaking_apply(void)
{
    if (!peak_is_active()) {
        peaking_remove();
        push_cached(0);
        pk_last_th = 0u;
        fmt_info(0);
        set_str(pk_st, sizeof pk_st, tr("Peaking boost off"));
        return 0;
    }

#ifdef __arm__
    u8 bw[4];
    if (enc_bw(PEAK_SITE, (u32)&peaking_on_set, bw) < 0 ||
        (!same4(PEAK_SITE, PEAK_ORIG) && !same4(PEAK_SITE, bw))) {
        set_str(pk_st, sizeof pk_st, tr("Peaking patch mismatch"));
        set_str(pk_inf, sizeof pk_inf, tr("Error"));
        return -1;
    }
    if (!same4(PEAK_SITE, bw)) p_code_patch(PEAK_SITE, bw, 4u);
    pk_patched = 1;
#endif
    push_cached(1);
    fmt_info(1);
    set_str(pk_st, sizeof pk_st, tr("Peaking boost active"));
    return 0;
}

void peaking_remove(void)
{
#ifdef __arm__
    u8 bw[4];
    if (pk_patched || (enc_bw(PEAK_SITE, (u32)&peaking_on_set, bw) == 0 && same4(PEAK_SITE, bw))) {
        p_code_patch(PEAK_SITE, PEAK_ORIG, 4u);
    }
#endif
    pk_patched = 0;
}

const char *peaking_status(void)
{
    return pk_st[0] ? pk_st : tr("Peaking boost off");
}

const char *peaking_info(void)
{
    return pk_inf[0] ? pk_inf : tr("Off");
}
