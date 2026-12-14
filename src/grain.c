/* grain.c - see grain.h and map/grain-stage.md (pass eveGRAIN, firmware v1.2 program).
 *
 * Mechanism: every still's development request (0x02001938 + i*0x328) carries the Rough-Monochrome flag/variant at
 * req+0x134/+0x138, copied from the per-shot effect struct fx+0x78/+0x7c by two builders:
 *   0x126694  ldrd r1, r2, [r7, #0x78]   (builder 0x1263da, fx in r7)   bytes d7 e9 1e 12
 *   0x24a324  ldrd r1, r0, [r8, #0x78]   (builder 0x249e88, fx in r8)   bytes d8 e9 1e 10
 * We replace each ldrd with a BL to a stub that loads the same two words and, if NOVA grain is on and the shot has no
 * native effect (fx+0xd0 == 0), returns flag = 1 and variant = our level instead. The JPEG engine (0x2ec172 ->
 * 0x33ae7c kind 2 -> 0xe3124 -> worker 0xe36c6) then runs the firmware's grain stage; the tone/colour (IP image,
 * 3D LUT, style) is untouched because that is driven by settings+0x6b, not by this flag.
 * Strength = blend weight table 0x653c9a {0xc0,0xa0,0x80,0x60,0x40} (weight of the ORIGINAL; grain = 256 - w):
 *   Low = variant 0 (25 %), Standard = variant 2 (50 %), High = variant 4 (75 %) - the native Rough-Mono positions.
 * Size (EXPERIMENTAL): the worker reads EEPROM-mirror u16 0x520ce (= 7, clamped <= 10) at 0xe3762 for its pass planner
 * 0xe32a6; we replace that load by an immediate (fine 4, coarse 10). Effect on grain size is a GUESS - test first.
 * Registers at the sites: r0/r7 (A) and r7/r8/r4 (B) are live and preserved; r1/r2 (A), r0/r1 (B) are the outputs;
 * r3, ip, lr are dead (a memcpy call follows) - stubs use only r1, r2/r0, r3, ip.  Each patch is 4 bytes inside one
 * 64-byte line (0x126680..0x1266bf, 0x24a300..0x24a33f, 0xe3740..0xe377f).
 */
#include "grain.h"

#define SITE_A   0x00126694u
#define SITE_B   0x0024a324u
#define SITE_SZ  0x000e3762u

static const u8 ORIG_A[4]  = { 0xd7, 0xe9, 0x1e, 0x12 };
static const u8 ORIG_B[4]  = { 0xd8, 0xe9, 0x1e, 0x10 };
static const u8 ORIG_SZ[4] = { 0xb0, 0xf8, 0xce, 0x00 };

/* 0 = off; else 0x80000000 | variant (0..4). Read by the stubs at every still. */
volatile u32 grain_cfg = 0;
/* G9G: every development request built while grain is on: bit 0 = 1 if NOVA forced the effect (0 = the shot has its
 * own native effect), bits 31..1 = count. Read by the Lumix-grain hook (g9grain.c) for its burst / native checks. */
volatile u32 grain_req = 0;
static u32 g_state = 0;

/* Stubs (Thumb). A: fx in r7, outputs r1 (flag) r2 (variant).  B: fx in r8, outputs r1 (flag) r0 (variant). */
__asm__(
"  .text\n  .thumb\n  .syntax unified\n  .p2align 2\n"
"  .global grain_stub_a\n  .type grain_stub_a, %function\n  .thumb_func\n"
"grain_stub_a:\n"
"  ldr  r1, [r7, #0x78]\n"
"  ldr  r2, [r7, #0x7c]\n"
"  ldr  r3, 1f\n"
"  ldr  r3, [r3]\n"
"  cmp  r3, #0\n"
"  beq  2f\n"
"  ldr  ip, [r7, #0xd0]\n"
"  cmp  ip, #0\n"
"  bne  5f\n"
"  movs r1, #1\n"
"  uxtb r2, r3\n"
"  ldr  r3, 6f\n"                         /* G9G: grain_req = (count + 1) << 1 | forced */
"  ldr  ip, [r3]\n"
"  orr  ip, ip, #1\n"
"  add  ip, ip, #2\n"
"  str  ip, [r3]\n"
"  bx   lr\n"
"5: ldr  r3, 6f\n"
"  ldr  ip, [r3]\n"
"  bic  ip, ip, #1\n"
"  add  ip, ip, #2\n"
"  str  ip, [r3]\n"
"2: bx   lr\n"
"  .p2align 2\n"
"1: .word grain_cfg\n"
"6: .word grain_req\n"
"  .global grain_stub_b\n  .type grain_stub_b, %function\n  .thumb_func\n"
"grain_stub_b:\n"
"  ldr  r1, [r8, #0x78]\n"
"  ldr  r0, [r8, #0x7c]\n"
"  ldr  r3, 3f\n"
"  ldr  r3, [r3]\n"
"  cmp  r3, #0\n"
"  beq  4f\n"
"  ldr  ip, [r8, #0xd0]\n"
"  cmp  ip, #0\n"
"  bne  7f\n"
"  movs r1, #1\n"
"  uxtb r0, r3\n"
"  ldr  r3, 8f\n"                         /* G9G: as stub A */
"  ldr  ip, [r3]\n"
"  orr  ip, ip, #1\n"
"  add  ip, ip, #2\n"
"  str  ip, [r3]\n"
"  bx   lr\n"
"7: ldr  r3, 8f\n"
"  ldr  ip, [r3]\n"
"  bic  ip, ip, #1\n"
"  add  ip, ip, #2\n"
"  str  ip, [r3]\n"
"4: bx   lr\n"
"  .p2align 2\n"
"3: .word grain_cfg\n"
"8: .word grain_req\n"
);
void grain_stub_a(void); void grain_stub_b(void);

/* Thumb-2 BL encoding (T1), from = address of the instruction, to = Thumb function address (bit 0 ignored). */
static int bl_ok(u32 from, u32 to)
{
    i32 off = (i32)((to & ~1u) - (from + 4));
    return off >= -0x1000000 && off < 0x1000000;   /* BL reach +-16 MiB: NOVA must live below ~0x1100000 */
}

static void bl_enc(u32 from, u32 to, u8 *o)
{
    i32 off = (i32)((to & ~1u) - (from + 4));
    u32 s = ((u32)off >> 24) & 1, i1 = ((u32)off >> 23) & 1, i2 = ((u32)off >> 22) & 1;
    u32 j1 = (~(i1 ^ s)) & 1, j2 = (~(i2 ^ s)) & 1;
    u32 hi = 0xf000 | (s << 10) | (((u32)off >> 12) & 0x3ff);
    u32 lo = 0xd000 | (j1 << 13) | (j2 << 11) | (((u32)off >> 1) & 0x7ff);
    o[0] = (u8)hi; o[1] = (u8)(hi >> 8); o[2] = (u8)lo; o[3] = (u8)(lo >> 8);
}

static int eq4(u32 a, const u8 *b)
{
    return p_peek8(a) == b[0] && p_peek8(a + 1) == b[1] && p_peek8(a + 2) == b[2] && p_peek8(a + 3) == b[3];
}

/* 1 = original present, 2 = ours present, 0 = something else */
static int site_is(u32 a, const u8 *orig, const u8 *mine)
{
    if (eq4(a, orig)) return 1;
    if (mine && eq4(a, mine)) return 2;
    return 0;
}

static int patch_bl(u32 site, const u8 *orig, u32 stub)
{
    u8 b[4]; int k;
    bl_enc(site, stub, b);
    k = site_is(site, orig, b);
    if (!k) return -1;
    if (k == 1) p_code_patch(site, b, 4);
    return 0;
}

static void unpatch(u32 site, const u8 *orig, const u8 *mine)
{
    if (site_is(site, orig, mine) == 2) p_code_patch(site, orig, 4);
}

static void unpatch_bl(u32 site, const u8 *orig, u32 stub)
{
    u8 b[4]; bl_enc(site, stub, b); unpatch(site, orig, b);
}

static void size_bytes(int size, u8 *b)
{
    u32 n = size == GRAIN_SIZE_FINE ? 4 : 10;          /* movs r0,#n ; nop */
    b[0] = (u8)n; b[1] = 0x20; b[2] = 0x00; b[3] = 0xbf;
}

static void size_restore(void)
{
    u8 b[4]; int s;
    for (s = GRAIN_SIZE_FINE; s <= GRAIN_SIZE_COARSE; s++) { size_bytes(s, b); unpatch(SITE_SZ, ORIG_SZ, b); }
}

int grain_set(int strength, int size)
{
    static const u8 VAR[4] = { 0, 0, 2, 4 };
    u8 b[4];
    if (strength <= GRAIN_OFF) { grain_off(); return 0; }
    if (strength > GRAIN_HIGH) strength = GRAIN_HIGH;
    /* verify everything before changing anything */
    if (!bl_ok(SITE_A, (u32)grain_stub_a) || !bl_ok(SITE_B, (u32)grain_stub_b)) { g_state |= 0x80000000u; return -3; }
    { u8 ba[4], bb[4]; bl_enc(SITE_A, (u32)grain_stub_a, ba); bl_enc(SITE_B, (u32)grain_stub_b, bb);
      if (!site_is(SITE_A, ORIG_A, ba) || !site_is(SITE_B, ORIG_B, bb)) { g_state |= 0x80000000u; return -1; }
      if (!eq4(SITE_SZ, ORIG_SZ)) { u8 f[4], c[4]; size_bytes(GRAIN_SIZE_FINE, f); size_bytes(GRAIN_SIZE_COARSE, c);
          if (!eq4(SITE_SZ, f) && !eq4(SITE_SZ, c)) { g_state |= 0x80000000u; return -2; } } }
    grain_cfg = 0x80000000u | VAR[strength];           /* config first, then the hooks */
    patch_bl(SITE_A, ORIG_A, (u32)grain_stub_a);
    patch_bl(SITE_B, ORIG_B, (u32)grain_stub_b);
    size_restore();
    if (size == GRAIN_SIZE_FINE || size == GRAIN_SIZE_COARSE) { size_bytes(size, b); p_code_patch(SITE_SZ, b, 4); }
    else size = GRAIN_SIZE_NATIVE;
    g_state = (u32)strength | ((u32)size << 4) | 0x100u | (size ? 0x200u : 0);
    return 0;
}

void grain_off(void)
{
    grain_cfg = 0;                                     /* stubs become pass-through at once */
    unpatch_bl(SITE_A, ORIG_A, (u32)grain_stub_a);
    unpatch_bl(SITE_B, ORIG_B, (u32)grain_stub_b);
    size_restore();
    g_state &= 0x80000000u;
}

u32 grain_state(void) { return g_state; }
