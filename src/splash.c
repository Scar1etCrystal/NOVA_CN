/* splash.c -- Custom power-off splash screen (replaces stock LUMIX logo on UI screen 18).
 *
 * Preloads a:\SPLASH.BIN ("SPL1" container holding Panasonic type 7/8/9 sprite payload + optional
 * 256-entry premultiplied 0xRRGGBBAA palette) into RAM and redirects screen 18's draw callback
 * pointer at SPLASH_CB_SITE (postboot1 0x00b20be4, identical in v1.2 and v1.3).
 * Abnormal shutdown warnings ([0x00040426] == 0) always fall back to the stock warning handler. */
#include "splash.h"
#include "i18n.h"
#ifdef __arm__
#include "gx80.h"
#endif

#define SPLASH_PATH      "a:\\SPLASH.BIN"
#define SPLASH_CB_SITE   0x00b20be4u
#define SPLASH_CB_ORIG   0x00a438f1u
#define SPLASH_DRAW_FN   0x009f86deu
#define SPLASH_GET_W     0x009f7490u
#define SPLASH_GET_H     0x009f7496u
#define SPLASH_WARN_FLAG 0x00040426u
#define SPLASH_PO_STATE  0x01d78ca8u   /* v1.2 power-off state struct -> v1.3 0x01d78cb0u */
#define SPLASH_MAGIC     0x314c5053u   /* 'SPL1' LE */
#define SPLASH_MAX_PIX4  1382400u      /* 720 * 480 * 4 */

#ifdef NOVA_NO_THEME2
#define SPLASH_BUF_MAX (38u * 1024u)
static u8 splash_buf[SPLASH_BUF_MAX] FAR __attribute__((aligned(16)));
#else
#define SPLASH_BUF_MAX 4096u
static u8 splash_buf[SPLASH_BUF_MAX] __attribute__((aligned(16)));
#endif

typedef struct {
    u16 type, w_half, h_half, pad;
    u32 data_va, pal_va;
} spl_desc_t;

static spl_desc_t splash_desc __attribute__((aligned(64)));

int splash_cfg_on;
int splash_cfg_hold;

static int splash_patched;
static int splash_loaded;
static u16 splash_mode;
static u16 splash_w_px;
static u16 splash_h_px;
static char splash_st[64];
static char splash_inf[24];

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

static char *put_u(char *dst, u32 v)
{
    char t[12];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) *dst++ = t[--n];
    *dst = 0;
    return dst;
}

static void fmt_dim(u16 w, u16 h)
{
    char *p = put_u(splash_inf, w);
    *p++ = 'x';
    put_u(p, h);
}

static int splash_load(void)
{
    if (p_fopen(SPLASH_PATH) != 0) {
        set_str(splash_st, sizeof splash_st, tr("Missing SPLASH.BIN on card"));
        set_str(splash_inf, sizeof splash_inf, tr("No SPLASH.BIN"));
        return -2;
    }
    int fsz = p_fsize();
    u32 tot = 0;
    int overflow = (fsz > (int)SPLASH_BUF_MAX);
    if (!overflow) {
        while (tot < SPLASH_BUF_MAX) {
            u32 want = SPLASH_BUF_MAX - tot;
            if (want > 2048u) want = 2048u;
            int r = p_fread(splash_buf + tot, want);
            if (r <= 0) break;
            tot += (u32)r;
            if (tot == SPLASH_BUF_MAX) {
                u8 extra;
                if (p_fread(&extra, 1u) > 0) overflow = 1;
                break;
            }
            if ((u32)r < want) break;
        }
    }
    p_fclose();

    if (overflow) {
        set_str(splash_st, sizeof splash_st, tr("SPLASH.BIN too large (max 38 KB)"));
        set_str(splash_inf, sizeof splash_inf, tr("Too big"));
        return -3;
    }
    if (tot < 24u || rd32le(splash_buf) != SPLASH_MAGIC) {
        set_str(splash_st, sizeof splash_st, tr("Invalid SPLASH.BIN format"));
        set_str(splash_inf, sizeof splash_inf, tr("Invalid file"));
        return -4;
    }

    u16 spr_type = rd16le(splash_buf + 4);
    u16 w_half   = rd16le(splash_buf + 6);
    u16 h_half   = rd16le(splash_buf + 8);
    u16 mode     = rd16le(splash_buf + 10);
    u32 pal_off  = rd32le(splash_buf + 12);
    u32 data_off = rd32le(splash_buf + 16);
    u32 data_len = rd32le(splash_buf + 20);

    if ((spr_type != 7u && spr_type != 8u && spr_type != 9u) ||
        w_half < 1u || w_half > 360u || h_half < 1u || h_half > 240u ||
        (u32)w_half * (u32)h_half * 16u > SPLASH_MAX_PIX4 ||
        data_len == 0u || data_off < 24u || data_off > tot || data_len > tot - data_off) {
        set_str(splash_st, sizeof splash_st, tr("Invalid SPLASH.BIN format"));
        set_str(splash_inf, sizeof splash_inf, tr("Invalid file"));
        return -4;
    }
    if (spr_type == 7u) {
        if (pal_off < 24u || (pal_off & 3u) != 0u || pal_off > tot || (tot - pal_off) < 1024u) {
            set_str(splash_st, sizeof splash_st, tr("Invalid SPLASH.BIN format"));
            set_str(splash_inf, sizeof splash_inf, tr("Invalid file"));
            return -4;
        }
    }

    splash_desc.type   = spr_type;
    splash_desc.w_half = w_half;
    splash_desc.h_half = h_half;
    splash_desc.pad    = 0u;
    splash_desc.data_va = (u32)(splash_buf + data_off);
    splash_desc.pal_va  = (spr_type == 7u) ? (u32)(splash_buf + pal_off) : 0u;
    splash_mode  = mode;
    splash_w_px  = (u16)(w_half * 2u);
    splash_h_px  = (u16)(h_half * 2u);
    splash_loaded = 1;

#ifdef __arm__
    dcache_clean(splash_buf, (tot + 63u) & ~63u);
    dcache_clean(&splash_desc, 64u);
#endif
    fmt_dim(splash_w_px, splash_h_px);
    return 0;
}

#ifdef __arm__
__attribute__((noinline))
static void splash_draw_cb(void)
{
    static const u16 HOLD_10MS[5] = { 0u, 50u, 100u, 150u, 200u };

    if (!splash_cfg_on || !splash_loaded || *(volatile u16 *)SPLASH_WARN_FLAG == 0u) {
        ((void (*)(void))SPLASH_CB_ORIG)();
        return;
    }

    u32 fw = ((u32 (*)(void))(SPLASH_GET_W | 1u))();
    u32 fh = ((u32 (*)(void))(SPLASH_GET_H | 1u))();
    if (fw == 0u || fh == 0u || fw > 2048u || fh > 2048u) {
        ((void (*)(void))SPLASH_CB_ORIG)();
        return;
    }

    int dx = 0, dy = 0, dw = (int)fw, dh = (int)fh;
    if (splash_mode == 1u && splash_w_px && splash_h_px) {
        u32 img_w = splash_w_px, img_h = splash_h_px;
        if (fw * img_h >= fh * img_w) {
            dh = (int)fh;
            dw = (int)((fh * img_w) / img_h);
            if (dw < 2) dw = 2;
            dx = ((int)fw - dw) / 2;
        } else {
            dw = (int)fw;
            dh = (int)((fw * img_h) / img_w);
            if (dh < 2) dh = 2;
            dy = ((int)fh - dh) / 2;
        }
    }

    ((void (*)(int, int, int, int, const void *, int))(SPLASH_DRAW_FN | 1u))(dx, dy, dw, dh, &splash_desc, 0);

    int hidx = splash_cfg_hold;
    if (hidx >= 1 && hidx <= 4) {
        u32 hold = HOLD_10MS[hidx];
        volatile u32 *dly = (volatile u32 *)(SPLASH_PO_STATE + 52u);
        if (*dly < hold) *dly = hold;
    }
}
#endif

int splash_apply(void)
{
    if (!splash_cfg_on) {
        splash_remove();
        set_str(splash_st, sizeof splash_st, tr("Custom shutdown splash off"));
        set_str(splash_inf, sizeof splash_inf, tr("Off"));
        return 0;
    }

    int rc = splash_load();
    if (rc < 0) {
        splash_loaded = 0;
        splash_remove();
        return rc;
    }

#ifdef __arm__
    u32 cb = (u32)&splash_draw_cb | 1u;
    u32 cur = p_peek32(SPLASH_CB_SITE);
    if (cur != SPLASH_CB_ORIG && cur != cb) {
        splash_loaded = 0;
        set_str(splash_st, sizeof splash_st, tr("Splash patch site mismatch"));
        set_str(splash_inf, sizeof splash_inf, tr("Error"));
        return -1;
    }
    if (cur != cb) p_code_patch(SPLASH_CB_SITE, (const u8 *)&cb, 4u);
    splash_patched = 1;
#endif
    set_str(splash_st, sizeof splash_st, tr("Custom shutdown splash on"));
    return 0;
}

void splash_remove(void)
{
#ifdef __arm__
    u32 cb = (u32)&splash_draw_cb | 1u;
    if (splash_patched || p_peek32(SPLASH_CB_SITE) == cb) {
        u32 orig = SPLASH_CB_ORIG;
        p_code_patch(SPLASH_CB_SITE, (const u8 *)&orig, 4u);
    }
#endif
    splash_patched = 0;
}

const char *splash_status(void)
{
    return splash_st[0] ? splash_st : tr("Custom shutdown splash off");
}

const char *splash_info(void)
{
    if (!splash_cfg_on) return tr("Off");
    return splash_inf[0] ? splash_inf : tr("Off");
}
