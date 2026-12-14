/* shutsnd.c -- Custom shutter sound for both mechanical and electronic shutter.
 *
 * Preloads a:\SHUTTER.WAV (48/24 kHz 16-bit/8-bit PCM, mono/stereo -> 48 kHz 16-bit mono) into RAM, redirects
 * sound table entry 20 (SHUTSND_TAB_BASE + 20*20) with configurable codec gain, and hooks
 * shutter sound selection (0x00249a20 v1.2) + burst loop start (0x00125a92 v1.2). */
#include "shutsnd.h"
#include "i18n.h"
#ifdef __arm__
#include "gx80.h"
#endif

#define SHUTSND_PATH      "a:\\SHUTTER.WAV"
#define SHUTSND_TAB_BASE  0x00513240u   /* v1.2 -> v1.3 0x00513340u */
#define SHUTSND_SLOT      20u
#define SHUTSND_ENT20     (SHUTSND_TAB_BASE + SHUTSND_SLOT * 20u)
#define SHUTSND_SEL_SITE  0x00249a20u   /* v1.2 -> v1.3 0x00249aa4u (stmdb sp!, {r4-r8, lr}) */
#define SHUTSND_LOOP_SITE 0x00125a92u   /* v1.2 -> v1.3 0x00125a8au (bl AUDIO_PlaySoundLoopStart) */
#define SHUTSND_LOOP_FN   0x002d33c2u   /* v1.2 -> v1.3 0x002d346eu */
#define SHUTSND_PLAY_FN   0x002d336cu   /* v1.2 -> v1.3 0x002d3418u */
#define SHUTSND_CAP_TAB   0x031abe30u   /* capture slot table, stride 80 B, v1.2 == v1.3 */

#ifdef NOVA_NO_THEME2
#define SHUTSND_PCM_MAX (86u * 1024u)
static u8 shutsnd_pcm[SHUTSND_PCM_MAX] FAR __attribute__((aligned(64)));
#else
#define SHUTSND_PCM_MAX 4096u
static u8 shutsnd_pcm[SHUTSND_PCM_MAX] __attribute__((aligned(64)));
#endif

static volatile u16 shutsnd_vol_pair __attribute__((aligned(64))) = 0x3030u;

static const u8 SEL_ORIG[4]  = { 0x2d, 0xe9, 0xf0, 0x41 };
static const u8 LOOP_ORIG[4] = { 0xad, 0xf1, 0x96, 0xfc };

int shutsnd_cfg_on;
int shutsnd_cfg_slot;
int shutsnd_cfg_vol;
volatile u32 shutsnd_stats[4];

static volatile int shutsnd_active;
static volatile int shutsnd_loaded;
static int shutsnd_patched;
static int shutsnd_tab_patched;
static int shutsnd_orig_saved;
static u32 shutsnd_orig_ptr;
static u32 shutsnd_orig_len;
static u32 shutsnd_orig_vptr;
static u32 shutsnd_pcm_len;
static char shutsnd_st[64];
static char shutsnd_inf[24];

static u32 rd32le(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static u16 rd16le(const u8 *p)
{
    return (u16)p[0] | ((u16)p[1] << 8);
}

static void set_str(char *dst, int cap, const char *s)
{
    int i = 0;
    while (s[i] && i < cap - 1) { dst[i] = s[i]; i++; }
    dst[i] = 0;
}

static void fmt_dur_ms(u32 ms)
{
    u32 cs = (ms + 5u) / 10u;
    u32 sec = cs / 100u;
    u32 frac = cs % 100u;
    char *p = shutsnd_inf;
    *p++ = (char)('0' + (sec % 10u));
    *p++ = '.';
    *p++ = (char)('0' + (frac / 10u));
    *p++ = (char)('0' + (frac % 10u));
    *p++ = ' ';
    *p++ = 's';
    *p = 0;
}

static void update_vol(void)
{
    static const u16 VOLS[4] = { 0x4848u, 0x3030u, 0x2020u, 0x0808u };
    int idx = shutsnd_cfg_vol;
    if (idx < 0 || idx > 3) idx = 1;
    shutsnd_vol_pair = VOLS[idx];
#ifdef __arm__
    dcache_clean((void *)&shutsnd_vol_pair, 64u);
#endif
}

static int open_slot_wav(int slot)
{
    static char path[] = "a:\\SHUTTER1.WAV";
    if (slot < 0 || slot > 4) slot = 0;
    path[10] = (char)('1' + slot);
    if (p_fopen(path) == 0) return 0;
    if (slot == 0 && p_fopen(SHUTSND_PATH) == 0) return 0;
    return -1;
}

static int skip_bytes(u32 n)
{
    u8 tmp[64];
    while (n > 0u) {
        u32 want = n > sizeof tmp ? (u32)sizeof tmp : n;
        int r = p_fread(tmp, want);
        if (r <= 0) return -1;
        n -= (u32)r;
    }
    return 0;
}

static int shutsnd_load(void)
{
    if (open_slot_wav(shutsnd_cfg_slot) != 0) {
        set_str(shutsnd_st, sizeof shutsnd_st, tr("Missing shutter sound file"));
        set_str(shutsnd_inf, sizeof shutsnd_inf, tr("No file"));
        return -2;
    }

    u8 hdr[12];
    if (p_fread(hdr, 12u) != 12 || rd32le(hdr) != 0x46464952u || rd32le(hdr + 8) != 0x45564157u) {
        p_fclose();
        set_str(shutsnd_st, sizeof shutsnd_st, tr("Invalid WAV (need 48/24kHz 16/8-bit PCM)"));
        set_str(shutsnd_inf, sizeof shutsnd_inf, tr("Invalid WAV"));
        return -3;
    }

    int have_fmt = 0, have_data = 0;
    u16 fmt = 0, ch = 0, bits = 0;
    u32 rate = 0, data_bytes = 0;

    for (int guard = 0; guard < 32; guard++) {
        u8 chdr[8];
        if (p_fread(chdr, 8u) != 8) break;
        u32 cid = rd32le(chdr);
        u32 csz = rd32le(chdr + 4);
        if (cid == 0x20746d66u) {
            if (csz < 16u || csz > 256u) break;
            u8 fbuf[64];
            u32 rsz = csz > sizeof fbuf ? (u32)sizeof fbuf : csz;
            if (p_fread(fbuf, rsz) != (int)rsz) break;
            if (csz > rsz && skip_bytes(csz - rsz) < 0) break;
            if (csz & 1u) skip_bytes(1u);
            fmt  = rd16le(fbuf + 0);
            ch   = rd16le(fbuf + 2);
            rate = rd32le(fbuf + 4);
            bits = rd16le(fbuf + 14);
            have_fmt = 1;
        } else if (cid == 0x61746164u) {
            data_bytes = csz;
            have_data = 1;
            break;
        } else {
            u32 pad_sz = csz + (csz & 1u);
            if (skip_bytes(pad_sz) < 0) break;
        }
    }

    if (!have_fmt || !have_data || fmt != 1u || (bits != 16u && bits != 8u) ||
        (ch != 1u && ch != 2u) || (rate != 48000u && rate != 24000u)) {
        p_fclose();
        set_str(shutsnd_st, sizeof shutsnd_st, tr("Invalid WAV (need 48/24kHz 16/8-bit PCM)"));
        set_str(shutsnd_inf, sizeof shutsnd_inf, tr("Invalid WAV"));
        return -3;
    }

    u32 out_len = 0;
    u32 rem = data_bytes;
    u8 tmp[1024];
    i16 prev_s = 0;
    int first_s = 1;
    u32 bps = (bits == 8u) ? 1u : 2u;

    while (rem > 0u && out_len < SHUTSND_PCM_MAX) {
        u32 want = rem > sizeof tmp ? (u32)sizeof tmp : rem;
        u32 bpf = (u32)ch * bps;
        want = (want / bpf) * bpf;
        if (want == 0u) break;
        int r = p_fread(tmp, want);
        if (r <= 0) break;
        u32 got = ((u32)r / bpf) * bpf;
        rem -= (u32)r;

        if (rate == 48000u && ch == 1u && bits == 16u) {
            u32 room = SHUTSND_PCM_MAX - out_len;
            u32 cp = got > room ? room : got;
            p_memcpy(shutsnd_pcm + out_len, tmp, cp);
            out_len += cp;
        } else {
            for (u32 i = 0u; i + bpf <= got; i += bpf) {
                i16 s = (bits == 8u)
                    ? (i16)(((i32)tmp[i] - 128) << 8)
                    : (i16)rd16le(tmp + i);
                if (ch == 2u) {
                    i16 sr = (bits == 8u)
                        ? (i16)(((i32)tmp[i + 1u] - 128) << 8)
                        : (i16)rd16le(tmp + i + 2u);
                    s = (i16)(((i32)s + (i32)sr) >> 1);
                }
                if (rate == 24000u) {
                    i16 mid = first_s ? s : (i16)(((i32)prev_s + (i32)s) >> 1);
                    first_s = 0;
                    prev_s = s;
                    if (out_len + 2u <= SHUTSND_PCM_MAX) {
                        shutsnd_pcm[out_len++] = (u8)((u16)mid & 0xffu);
                        shutsnd_pcm[out_len++] = (u8)(((u16)mid >> 8) & 0xffu);
                    }
                }
                if (out_len + 2u <= SHUTSND_PCM_MAX) {
                    shutsnd_pcm[out_len++] = (u8)((u16)s & 0xffu);
                    shutsnd_pcm[out_len++] = (u8)(((u16)s >> 8) & 0xffu);
                } else {
                    break;
                }
            }
        }
        if ((u32)r < want) break;
    }
    p_fclose();

    out_len &= ~1u;
    if (out_len < 1920u) {
        set_str(shutsnd_st, sizeof shutsnd_st, tr("Shutter sound too short"));
        set_str(shutsnd_inf, sizeof shutsnd_inf, tr("Too short"));
        return -4;
    }

    u32 aligned = (out_len + 63u) & ~63u;
    if (aligned > SHUTSND_PCM_MAX) aligned = SHUTSND_PCM_MAX & ~63u;
    if (aligned > out_len) p_memset(shutsnd_pcm + out_len, 0, aligned - out_len);
    shutsnd_pcm_len = out_len;

#ifdef __arm__
    dcache_clean(shutsnd_pcm, aligned);
#endif
    shutsnd_loaded = 1;
    fmt_dur_ms((out_len * 1000u) / 96000u);
    return 0;
}

#ifdef __arm__
static int enc_b(u32 at, u32 to, int link, u8 out[4])
{
    int off = (int)((to & ~1u) - (at + 4u));
    if (off < -0x1000000 || off > 0xfffffe) return -1;
    u32 o = (u32)off, s = (o >> 24) & 1u, i1 = (o >> 23) & 1u, i2 = (o >> 22) & 1u;
    u16 h1 = (u16)(0xf000u | (s << 10) | ((o >> 12) & 0x3ffu));
    u16 h2 = (u16)((link ? 0xd000u : 0x9000u) | (((~(i1 ^ s)) & 1u) << 13) | (((~(i2 ^ s)) & 1u) << 11) | ((o >> 1) & 0x7ffu));
    out[0] = (u8)h1; out[1] = (u8)(h1 >> 8);
    out[2] = (u8)h2; out[3] = (u8)(h2 >> 8);
    return 0;
}

static int same4(u32 a, const u8 *b)
{
    for (int i = 0; i < 4; i++) if (p_peek8(a + (u32)i) != b[i]) return 0;
    return 1;
}

int shutsnd_on_sel(void *ctx, void *req)
{
    (void)ctx;
    shutsnd_stats[0]++;
    if (!shutsnd_active || !shutsnd_loaded || !req) return 0;

    u32 slot = *(volatile u32 *)((u8 *)req + 0x68);
    if (slot < 8u) *(volatile u32 *)(SHUTSND_CAP_TAB + slot * 80u + 72u) = 0u;

    u32 f80 = *(volatile u32 *)((u8 *)req + 0x80);
    u32 f88 = *(volatile u32 *)((u8 *)req + 0x88);
    if (f80 == 0u && f88 == 0u) {
        u32 req0 = *(volatile u32 *)req;
        if (req0 != 0x600u || (slot < 8u && *(volatile u32 *)(SHUTSND_CAP_TAB + slot * 80u + 52u) >= 2u)) {
            ((void (*)(u32, u32))(SHUTSND_PLAY_FN | 1u))(SHUTSND_SLOT, 1u);
            shutsnd_stats[1]++;
        }
    } else {
        shutsnd_stats[2]++;
    }
    return 1;
}

void shutsnd_on_loop(u32 id, u32 vol)
{
    if (shutsnd_active && shutsnd_loaded) {
        ((void (*)(u32, u32))(SHUTSND_LOOP_FN | 1u))(SHUTSND_SLOT, 1u);
    } else {
        ((void (*)(u32, u32))(SHUTSND_LOOP_FN | 1u))(id, vol);
    }
}

__asm__(
    "  .syntax unified\n"
    "  .thumb\n"
    "  .text\n"
    "  .global shutsnd_sel_tramp\n"
    "  .type shutsnd_sel_tramp, %function\n"
    "  .thumb_func\n"
    "shutsnd_sel_tramp:\n"
    "  push {r0, r1, r2, r3, r4, lr}\n"
    "  bl shutsnd_on_sel\n"
    "  cbz r0, 1f\n"
    "  pop {r0, r1, r2, r3, r4, pc}\n"
    "1:\n"
    "  pop {r0, r1, r2, r3, r4, lr}\n"
    "  stmdb sp!, {r4, r5, r6, r7, r8, lr}\n"
    "  ldr r12, 2f\n"
    "  bx r12\n"
    "  .align 2\n"
    "2: .word 0x00249a25\n"
);
extern void shutsnd_sel_tramp(void);
#endif

static void patch_table(int enable)
{
#ifdef __arm__
    if (enable) {
        if (!shutsnd_orig_saved) {
            if (p_peek32(SHUTSND_ENT20 + 0u) != SHUTSND_SLOT || p_peek32(SHUTSND_ENT20 + 16u) != 1u) return;
            shutsnd_orig_ptr  = p_peek32(SHUTSND_ENT20 + 4u);
            shutsnd_orig_len  = p_peek32(SHUTSND_ENT20 + 8u);
            shutsnd_orig_vptr = p_peek32(SHUTSND_ENT20 + 12u);
            shutsnd_orig_saved = 1;
        }
        p_poke32(SHUTSND_ENT20 + 4u, (u32)shutsnd_pcm);
        p_poke32(SHUTSND_ENT20 + 8u, shutsnd_pcm_len);
        p_poke32(SHUTSND_ENT20 + 12u, (u32)&shutsnd_vol_pair);
        dcache_clean((void *)(SHUTSND_ENT20 & ~63u), 64u);
        shutsnd_tab_patched = 1;
    } else if (shutsnd_tab_patched && shutsnd_orig_saved) {
        p_poke32(SHUTSND_ENT20 + 4u, shutsnd_orig_ptr);
        p_poke32(SHUTSND_ENT20 + 8u, shutsnd_orig_len);
        p_poke32(SHUTSND_ENT20 + 12u, shutsnd_orig_vptr);
        dcache_clean((void *)(SHUTSND_ENT20 & ~63u), 64u);
        shutsnd_tab_patched = 0;
    }
#else
    (void)enable;
#endif
}

int shutsnd_apply(void)
{
    if (!shutsnd_cfg_on) {
        shutsnd_active = 0;
        shutsnd_remove();
        set_str(shutsnd_st, sizeof shutsnd_st, tr("Custom shutter sound off"));
        if (!shutsnd_loaded) shutsnd_inf[0] = 0;
        return 0;
    }

    int rc = shutsnd_load();
    if (rc < 0) {
        shutsnd_active = 0;
        shutsnd_loaded = 0;
        shutsnd_remove();
        return rc;
    }
    update_vol();

#ifdef __arm__
    u8 b_sel[4], b_loop[4];

    if (enc_b(SHUTSND_SEL_SITE, (u32)&shutsnd_sel_tramp, 0, b_sel) < 0 ||
        enc_b(SHUTSND_LOOP_SITE, (u32)&shutsnd_on_loop, 1, b_loop) < 0) {
        set_str(shutsnd_st, sizeof shutsnd_st, tr("Shutter sound patch mismatch"));
        set_str(shutsnd_inf, sizeof shutsnd_inf, tr("Error"));
        return -1;
    }
    if (!shutsnd_patched) {
        if (!same4(SHUTSND_SEL_SITE, SEL_ORIG) || !same4(SHUTSND_LOOP_SITE, LOOP_ORIG)) {
            shutsnd_active = 0;
            shutsnd_loaded = 0;
            set_str(shutsnd_st, sizeof shutsnd_st, tr("Shutter sound patch mismatch"));
            set_str(shutsnd_inf, sizeof shutsnd_inf, tr("Error"));
            return -1;
        }
        patch_table(1);
        if (!shutsnd_tab_patched) {
            set_str(shutsnd_st, sizeof shutsnd_st, tr("Shutter sound patch mismatch"));
            set_str(shutsnd_inf, sizeof shutsnd_inf, tr("Error"));
            return -1;
        }
        p_code_patch(SHUTSND_SEL_SITE, b_sel, 4u);
        p_code_patch(SHUTSND_LOOP_SITE, b_loop, 4u);
        shutsnd_patched = 1;
    } else {
        patch_table(1);
    }
#endif
    shutsnd_active = 1;
    set_str(shutsnd_st, sizeof shutsnd_st, tr("Custom shutter sound on"));
    return 0;
}

void shutsnd_remove(void)
{
    shutsnd_active = 0;
#ifdef __arm__
    if (shutsnd_patched) {
        p_code_patch(SHUTSND_SEL_SITE, SEL_ORIG, 4u);
        p_code_patch(SHUTSND_LOOP_SITE, LOOP_ORIG, 4u);
        shutsnd_patched = 0;
    }
#endif
    patch_table(0);
}

void shutsnd_test_play(void)
{
    if (shutsnd_load() < 0) {
        shutsnd_loaded = 0;
        return;
    }
    update_vol();
    patch_table(1);
    shutsnd_stats[3]++;
#ifdef __arm__
    ((void (*)(u32, u32))(SHUTSND_PLAY_FN | 1u))(SHUTSND_SLOT, 1u);
    if (!shutsnd_active) {
        os_sleep_ms(30u);   /* let audio task dequeue cmd=0 & latch DMA ptr/len before restoring slot 20 */
        patch_table(0);
    }
#else
    if (!shutsnd_active) patch_table(0);
#endif
    set_str(shutsnd_st, sizeof shutsnd_st, tr("Playing custom shutter sound"));
}

const char *shutsnd_status(void)
{
    return shutsnd_st[0] ? shutsnd_st : tr("Custom shutter sound off");
}

const char *shutsnd_info(void)
{
    return shutsnd_inf[0] ? shutsnd_inf : 0;
}
