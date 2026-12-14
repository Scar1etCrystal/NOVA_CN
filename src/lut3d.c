/* lut3d.c - see lut3d.h. Pass nightLUT, 19 Nov 2026. Freestanding C for the GX80 mod (fw 1.2). */
#include "lut3d.h"

/* ------------------------------------------------------------------------------------------
 * 3D LUT section layout (image + 0x14e4), from builder 0x1592c6 and writer 0xe6194/0xe6082:
 *   +0x000 u32  unit/instance (0 = unit A, used for image type 0 = live view/movie; 1 = unit B,
 *               image types != 0 = stills). Written by the builder - never touch.
 *   +0x004 u8   flags: bit0 enable (-> ctrl bit0 and bit2), bit1 (-> ctrl bit1), bit3 (-> ctrl bit3).
 *               Mode 7 (and identity modes 1/2): 0x05.  Mode 0: 0x00.  (+0x005 byte: never written)
 *   +0x006 u16  value for unit reg +0x04 (0 for every ROM mode)
 *   +0x008 u32  mode (0 off, 1..0x4d ROM tables, 7 = custom = nodes taken from this section)
 *   +0x00c      729 nodes x {u16 a, u16 bc}, 8 sub-lattices at +0x00c/+0x200/+0x390/+0x520/+0x660/
 *               +0x7f0/+0x930/+0xa70 (counts 125,100,100,80,100,80,80,64)
 *   +0xb70 u8[8] signature (compared bytes 0,1,2, u16 @4, u16 @6; byte 3 ignored by 0x2ff504)
 *   +0xb78..    belongs to builder 0x16252a (do not touch)
 * ------------------------------------------------------------------------------------------ */

#define W16(p, off) (*(volatile u16 *)((u8 *)(p) + (off)))
#define W32(p, off) (*(volatile u32 *)((u8 *)(p) + (off)))

/* group order inside a sub-lattice: which axes sit at lattice index 8 (bit2 = a, bit1 = b, bit0 = c):
 * core, a-face, c-face, b-face, ac-edge, ab-edge, bc-edge, corner */
static const u8 grp_order[8] = { 0, 4, 1, 2, 5, 6, 3, 7 };

void lut3d_pack(u16 *packed, const u8 *lut)
{
    u32 n = 0, d, g, i, j, k;
    for (d = 0; d < 8; d++) {
        u32 pb = d & 1, pc = (d >> 1) & 1, pa = (d >> 2) & 1;   /* parity of b, c, a */
        for (g = 0; g < 8; g++) {
            u32 want = grp_order[g];
            for (i = pa; i <= 8; i += 2)            /* a = Y   : outer  */
                for (k = pc; k <= 8; k += 2)        /* c = Cb  : middle */
                    for (j = pb; j <= 8; j += 2) {  /* b = Cr  : inner  */
                        u32 m = ((i == 8) << 2) | ((j == 8) << 1) | (k == 8);
                        const u8 *e;
                        if (m != want) continue;
                        /* our table index: (iy*9 + icb)*9 + icr  with iy = i, icb = k, icr = j */
                        e = lut + ((i * 9 + k) * 9 + j) * 3;
                        packed[2 * n]     = (u16)(e[0] & 63);                              /* a = Y        */
                        packed[2 * n + 1] = (u16)((e[2] & 63) | ((u32)(e[1] & 63) << 6));  /* b = Cr, c = Cb */
                        n++;
                    }
        }
    }
}

static void sig_write(u8 *sec, u32 serial)
{
    /* every serial bit lands in a compared byte; byte 3 is ignored by the firmware's compare */
    sec[0xb70] = (u8)serial;
    sec[0xb71] = (u8)(serial >> 8);
    sec[0xb72] = (u8)(serial >> 16);
    sec[0xb73] = 'L';
    W16(sec, 0xb74) = (u16)(0x5800u | (serial >> 24));
    W16(sec, 0xb76) = 0x4c33u;   /* "3L" magic: differs from any firmware custom-table signature */
}

void lut3d_apply_packed(u8 *image, const u16 *packed, u32 serial)
{
    u8 *sec = image + LUT3D_SEC;
    u32 *dst = (u32 *)(sec + 0x0c);
    const u32 *src = (const u32 *)packed;     /* packed must be 4-byte aligned */
    u32 i;
    for (i = 0; i < LUT3D_NODES; i++) dst[i] = src[i];
    sec[0x04] = 0x05;            /* flags of ROM row 7 (0x6cc72c + 7*12 + 8) */
    W16(sec, 0x06) = 0;          /* u16 of ROM row 7 (+0xa) */
    W32(sec, 0x08) = 7;          /* mode 7 = custom */
    sig_write(sec, serial);
}

void lut3d_install(u8 *image, const u8 *lut, u32 serial)
{
    u8 *sec = image + LUT3D_SEC;
    lut3d_pack((u16 *)(sec + 0x0c), lut);
    sec[0x04] = 0x05;
    W16(sec, 0x06) = 0;
    W32(sec, 0x08) = 7;
    sig_write(sec, serial);
}

void lut3d_set_flags(u8 *image, u8 flags)
{
    image[LUT3D_SEC + 0x04] = flags;   /* no cache: written to the control register on every push */
}

void lut3d_disable(u8 *image)
{
    u8 *sec = image + LUT3D_SEC;
    sec[0x04] = 0;
    W16(sec, 0x06) = 0;
    W32(sec, 0x08) = 0;
}

/* ------------------------------------------------------------------------------------------
 * Tone curve. Section 0x5c: +0x5c unit, +0x60 enable bank 1 (reg 0x7c020002 bit 8), +0x64 enable
 * bank 2 (bit 9). Section 0x68: +0x68 unit, +0x6c 28 x u16 width nibbles (packed 4 per register into
 * 7 regs at unit+0x1d8), +0xa4 28 x u16 bank-1 increments (regs +0x1e6..), +0xdc 28 x u16 bank-2
 * increments (regs +0x222..). Builder 0x161a7c: widths from record 1, bank 1 = increments of record 1,
 * bank 2 = increments of record 2 (block+0x2e / block+0x58).
 * ------------------------------------------------------------------------------------------ */
void tone_install(u8 *image, const u8 *rec)
{
    u32 i;
    for (i = 0; i < 28; i++) {
        u32 nib = (rec[i >> 1] >> ((i & 1) * 4)) & 15;
        W16(image, 0x6c + 2 * i) = (u16)nib;
        W16(image, 0xa4 + 2 * i) = rec[14 + i];
        W16(image, 0xdc + 2 * i) = rec[14 + i];
    }
}

/* ------------------------------------------------------------------------------------------
 * Chroma saturation gains: section 0x800, +0x804/+0x806/+0x808/+0x80a (4 x u16, 128 = 1.0) ->
 * unit regs +0x1c..+0x22. Builder 0x15db52 multiplies all four by the same user factor and clamps
 * to 255; we do the same.
 * ------------------------------------------------------------------------------------------ */
static u32 scale_pct(u32 v, int pct, u32 maxv)
{
    u32 r;
    if (pct <= 0) return 0;
    r = (v * (u32)pct + 50u) / 100u;   /* 32-bit udiv (hardware on Cortex-A7); v*pct < 2^32 */
    return r > maxv ? maxv : r;
}

void chroma_install(u8 *image, int sat_percent)
{
    u32 i;
    if (sat_percent > 1000) sat_percent = 1000;
    for (i = 0; i < 4; i++) {
        u32 off = 0x804 + 2 * i;
        W16(image, off) = (u16)scale_pct(W16(image, off), sat_percent, 255);
    }
}

/* ------------------------------------------------------------------------------------------
 * White balance gains (x1024), hardware order verified on camera: index 0..3 = B, Gb, Gr, R.
 *   Builder 0x161b40 writes identical pristine gains to +0x10, +0x2e, +0x44, +0x4c and +0x54.
 *   Hardware writers 0xe7940/0xe7996/0xe79d0 read ONLY +0x10, +0x2e and +0x44, never +0x4c/+0x54.
 *   Reading from the untouched copy at +0x4c..+0x52 makes scaling 100% idempotent when the
 *   firmware re-pushes a cached register image without rebuilding it (e.g. during AF half-press).
 * ------------------------------------------------------------------------------------------ */
void wb_scale3(u8 *image, int r_percent, int g_percent, int b_percent)
{
    u16 b0 = W16(image, 0x4c), g1 = W16(image, 0x4e), g2 = W16(image, 0x50), r0 = W16(image, 0x52);
    if (!b0 || !r0 || (b0 == 0x400 && g1 == 0x400 && g2 == 0x400 && r0 == 0x400)) return;
    if (r_percent < 40) r_percent = 40; if (r_percent > 250) r_percent = 250;
    if (g_percent < 40) g_percent = 40; if (g_percent > 250) g_percent = 250;
    if (b_percent < 40) b_percent = 40; if (b_percent > 250) b_percent = 250;
    u16 sb = (b_percent == 100) ? b0 : (u16)scale_pct(b0, b_percent, 0x1fff);
    u16 s1 = (g_percent == 100) ? g1 : (u16)scale_pct(g1, g_percent, 0x1fff);
    u16 s2 = (g_percent == 100) ? g2 : (u16)scale_pct(g2, g_percent, 0x1fff);
    u16 sr = (r_percent == 100) ? r0 : (u16)scale_pct(r0, r_percent, 0x1fff);
    static const u16 offs[3] = { 0x010, 0x02e, 0x044 };
    for (int i = 0; i < 3; i++) {
        u32 o = offs[i];
        W16(image, o)     = sb;
        W16(image, o + 2) = s1;
        W16(image, o + 4) = s2;
        W16(image, o + 6) = sr;
    }
}

void wb_scale(u8 *image, int r_percent, int b_percent)
{
    wb_scale3(image, r_percent, 100, b_percent);
}
