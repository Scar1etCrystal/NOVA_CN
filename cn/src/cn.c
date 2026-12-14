/* cn.c -- the Chinese engine: strings in RAM, glyphs from the card, both cached.
 *
 * The camera has ~50 KiB of free RAM above NOVA's image (the same arena src/i18n.c uses; the exact figure comes out of
 * cn/build-cn.sh), and the Chinese glyph set is 900 KB, so glyphs cannot be resident. What is resident:
 *
 *   strtab   nstr x {u32 id, u16 offset}   sorted by FNV-1a of the English text, exactly like src/i18n.c
 *   pool     the UTF-8 translations                       (~19 KB)
 *   slot     256 probe entries {tag, gi, off, len, by, h}
 *   gblob    the RLE bytes the slots point at: a prefilled hot prefix, then scratch for the rest
 *
 * Measuring text never touches the card: every character in the set is one em wide, so the advance is px*16 and a
 * missing glyph only matters when it is actually drawn. Drawing a glyph that is not cached costs two small reads
 * (the 8-byte index entry, then the RLE), and never more than once per glyph for as long as the screen stays put.
 *
 * File format: cn/tools/mkzh.py. */
#include "cn.h"
#include "i18n.h"
#include "feat.h"
#include "natmenu.h"
#include "unhook.h"

#ifdef CN_HOST
int  cn_io_open(const char *path); int cn_io_read(void *dst, u32 n); int cn_io_seek(u32 off); void cn_io_close(void);
#else
#define cn_io_open  p_fopen
#define cn_io_read  (p_fr_site = 1u, p_fread)   /* b59: tag the read as a glyph fetch */
#define cn_io_seek  p_fseek
#define cn_io_close p_fclose
#endif

#define CN_PATH  "a:\\NOVAZH.BIN"
#define CN_PATH2 "a:\\NOVAZH2.BIN"        /* b37: stride pack, one SD command per glyph instead of two */
#define CN_NSLOT 256                     /* probe table; b48: back to 256. b33 cut it to 128 because 4-bit glyphs are
                                          * 156 B, so the arena filled long before the table did and the slot table was
                                          * pure overhead. The 1-bit pack is 28-71 B a glyph: a whole screen now fits
                                          * the arena, so nothing is ever evicted and the table saturates instead --
                                          * 127/128 slots live, probe() walking its 16 slots without finding an empty
                                          * one, and every insert overwriting a live entry that is read back next
                                          * frame. Costs 1280 B of glyph space; the screen needs 7740 of 10240. */
#define CN_PROBE 16                      /* linear probing: at ~40% load the average probe is 1.3 */
#define CN_HOTMAX 48                     /* glyphs prefilled per font at most (the hot prefix of the file) */

typedef struct { u8 id, px; u16 n; u32 idx, blob, blob_len; u16 hot; u16 stride; } cnf_t;
/* b37: stride != 0 means the pack keeps each glyph as an 8-byte header followed by its bitmap at a fixed stride, so
 * fetch() reads header and bitmap in ONE command. The reference pack spends two commands per miss (index, then
 * bitmap); on a C4 card that is ~5 ms each, and a scrolling frame misses ~27 glyphs -- 54 commands, i.e. the whole
 * frame. The struct is still 20 B, exactly the pack's record size, so nothing else changes. */
/* tg = tag << 16 | gi, tag = font id + 1 (0 = empty). The glyph index used to be 10 bits, which silently stopped
 * caching the moment the pack grew past 1024 characters: the top bit of gi spilled into the tag, probe() then saw a
 * different font and refetched the glyph on every frame. 16 bits costs 1 KiB of slot table and removes the cliff. */
/* b31: packed, 10 bytes instead of 12 -- on a 12 KiB arena that is 512 B, i.e. three more glyphs for nothing.
 * Everything that writes tg goes through SLOT_SET: prefill used to pack (id << 10 | gi) while fetch packed
 * (id << 16 | gi), so every prefilled slot read back as tag 0 (= empty) and the hot prefix was re-fetched from the
 * card the first time each glyph was drawn. */
typedef struct { u32 tg; u16 off, len; u8 by, h; } __attribute__((packed)) cslot;
#define SLOT_TAG(e) ((e)->tg >> 16)
#define SLOT_GI(e)  ((e)->tg & 0xffff)
#define SLOT_SET(e, id, gi) ((e)->tg = ((u32)((id) + 1) << 16) | (u32)((gi) & 0xffff))

static const u8 *strtab; static u16 nstr;
static const char *pool;
static const u16 *cpfreq; static u16 ncp;          /* code points, most used first; index = glyph index */
static cnf_t fnt[8]; static u8 nfnt;
static signed char fmap[8];                        /* font id -> record in fnt[]; -1 = no Chinese store for it */
static cslot *slot;
/* b35: one reference bit per slot -- CLOCK, i.e. LRU without the counters. The bits and the hand live right after
 * the slot table inside the arena: as a BSS array they pushed _end over a 0x200 boundary and took 512 B (four glyphs)
 * of glyph space with them, which is exactly what this change is trying to avoid. */
#define CN_CREF_W ((CN_NSLOT + 31) / 32)
#define CREFW(i)  (((u32 *)(slot + CN_NSLOT))[(i) >> 5])
#define CREF_T(i) (CREFW(i) & (1u << ((i) & 31)))
#define CREF_S(i) (CREFW(i) |= 1u << ((i) & 31))
#define CREF_C(i) (CREFW(i) &= ~(1u << ((i) & 31)))
#define HAND (*(u16 *)((u8 *)(slot + CN_NSLOT) + CN_CREF_W * 4))
static u8 *gblob; static u32 gcap, gused, ghot;
static u8 *near_blob; static u32 near_cap; static u8 *far_blob; static u32 far_cap;   /* b64: image arena / static scratch */
/* b77: the hot prefix of a stride pack, held as one contiguous run read with a single command. It deliberately does
 * NOT go into the slot table: a screen's worth of prefetched glyphs would fill the 256 entries and bring back the
 * b48 saturation (an insert overwriting a live entry, read back from the card every frame). Instead `gi < hot_n[id]`
 * locates a prefetched glyph arithmetically, and only glyphs outside the run compete for the table. */
static u16 hot_n[8]; static u32 hot_base[8];
/* b83: the prewarm pool -- a fixed buffer that is not the arena and not the slot table.
 *
 * cn_warm() used to insert into the ordinary cache: forty glyphs meant forty allocate() calls, each one able to hit
 * evict_one() (two laps of a 256-entry scan) or compact() (a quadratic walk of the whole live set), and the table it
 * inserted into is only 256 entries while a page's pickers can want more than that. Whatever the card cost, that
 * housekeeping was paid on the frame that had to show the sheet, which is why the batch read did not visibly help.
 *
 * The pool is keyed by (font, glyph index), sorted, and lives in its own buffer: a prewarmed glyph costs a memcpy and
 * one binary search. It cannot evict anything, nothing evicts it, and it does not spend slot entries the draw path
 * needs -- so the sheet's characters are still there when the sheet is opened, however long the page was browsed.
 *
 * b170: 10 KiB held about 128 CJK glyphs at ~80 B each, and CN_WARMN stopped a call at 96, so a page whose labels run
 * past ~120 characters prewarmed only its upper rows. The rest were fetched from the card while the frame was being
 * composed -- the list is drawn top-down, so the shortage showed up as the page unrolling band by band, worst of all on
 * the first open of a menu (nothing warm at all). 196 KB of RAM sits unused above _end; 40 KiB holds ~512 glyphs, which
 * covers a page plus its picker. The pool is not touched per frame, so the size costs nothing at runtime. */
#define CN_POOLB 40960
#define CN_POOLN 512
typedef struct { u16 key, off, len; u8 by, h; } __attribute__((packed)) pent;   /* key = font << 10 | gi */
static u8 pool_buf[CN_POOLB];
static pent pool_dir[CN_POOLN];
static u16 pool_n, pool_used;
/* b85: the pool's own counters, so a run on the camera can say whether it filled and whether the draw path found it.
 * [0] cn_warm calls, [1] entries stored, [2] cn_io_open failures, [3] runs read, [4] pool hits at draw time,
 * [5] characters a call wanted. Zero everywhere means warm_page() never ran. */
volatile u32 cn_wstats[6];
#define POOL_KEY(id, gi) ((u16)(((id) << 10) | ((gi) & 1023)))
static void pool_reset(void) { pool_n = 0; pool_used = 0; }
static pent *pool_find(u16 key)
{
    int lo = 0, hi = pool_n;
    while (lo < hi) { int m = (lo + hi) >> 1; u16 k = pool_dir[m].key;
        if (k == key) return &pool_dir[m]; if (k < key) lo = m + 1; else hi = m; }
    return 0;
}
static void prefill(int wide);
static int loaded; static u32 gen = 1;
static glyph g_tmp;
volatile u32 cn_stats[8];
u32 cn_diag[6];                                    /* arena / hot / scratch cap / peak / live / lookups, for the host */

extern const font F_XS, F_SM, F_MD, F_MDB, F_LG, F_ROW, F_XL;
static const font CN_NONE;                 /* b322: slot 8 was the S9 typeface; the S9 menu is gone */
static const glyph *fkey(int i) { static const font *const F[8] = { &F_XS, &F_SM, &F_MD, &F_MDB, &F_LG, &F_ROW, &F_XL, &CN_NONE }; return F[i]->g; }
/* font -> pack index; F_XL (50 px) has no Chinese store: it only draws film names, and falls back to F_LG like i18n.c */
static int font_id(const font *f)
{
    for (int i = 0; i < 8; i++) if (f->g == fkey(i)) return i == 6 ? 4 : i;
    return -1;
}

#ifdef CN_HOST
static u8 host_arena[51712] __attribute__((aligned(64)));   /* the SD-boot payload's free RAM (measured, cn/build-cn.sh) */
static u8 *arena_base(u32 *len) { *len = sizeof host_arena; return host_arena; }
#else
extern char _end[];
/* Up to the warm-restart journal, the same limit src/i18n.c uses. Taken from unhook.h rather than written out here:
 * it is a firmware address, and a second copy of it would have to be relocated by hand for a firmware-v1.3 build
 * (tools/port13/mkv13.py rewrites unhook.h; it cannot know that a literal in this file means the same thing). */
#define CN_ARENA_END ((u32)NJ_AT)
static u8 *arena_base(u32 *len) { u32 a = ((u32)_end + 63) & ~63u; *len = CN_ARENA_END > a ? CN_ARENA_END - a : 0; return (u8 *)a; }
#endif

static int rd16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u32 fnv(const char *s) { u32 h = 0x811c9dc5u; while (*s) h = (h ^ (u8)*s++) * 0x01000193u; return h; }

/* b64: while the menu is open the glyph cache moves to the PC tools' scratch (64 KiB at 0x910000..0x920000), which is
 * free in normal use. Pool 3 proved too small to lease reliably (its largest free block dips to ~147 KiB in the menu,
 * so a 140 KiB lease only ever succeeds once and then starves both the canister textures and the glyph cache). Static
 * RAM instead: 64 KiB instead of the 12 KiB the image can spare, so the whole screen's glyphs stay resident and gliding
 * a list costs no card reads -- SD latency was the whole extra frame time while scrolling (5.8 reads x ~7 ms). */
#define CN_FAR_AT   0x00910000u          /* PC tools' scratch (nova.ld asserts _end below it; free in normal use) */
#define CN_FAR_CAP  0xffffu              /* slot offsets are u16: the glyph blob tops out at 65535 B */
static void area_use(int far)
{
    gblob = far ? far_blob : near_blob;
    gcap = far ? far_cap : near_cap;
    if (gcap > 0xffffu) gcap = 0xffffu;
    gused = ghot = 0;
    for (int i = 0; i < 8; i++) hot_n[i] = 0;               /* b77: the runs live in the blob being replaced */
    if (slot) {
        for (int i = 0; i < CN_NSLOT; i++) slot[i].tg = 0;
        for (int i = 0; i < CN_CREF_W; i++) CREFW(i) = 0;
        HAND = 0;
    }
    cn_diag[2] = gcap;
}
void cn_area(int on)
{
    if (on) {
        if (far_blob || !loaded) return;
        if (CN_FAR_CAP > near_cap) { far_blob = (u8 *)CN_FAR_AT; far_cap = CN_FAR_CAP; area_use(1); prefill(1); }   /* b77: the menu's first frame is the cold one -- fill the runs before it draws, or ten bands each stop to read */
    }
    /* b78: closing the menu no longer hands the arena back. area_use(0) wiped every slot and dropped hot_n[], so the
     * next open paid for the whole prefill again (49 KiB, seven SD commands) and started its first frame cold -- that
     * is why the curtain came down on every open, not just the first one after boot. The 64 KiB at 0x910000 is NOVA's
     * own scratch and nothing else asks for it, so runs and slots just stay warm; cn_area_forget() is still there to
     * give it up for real when the image is reloaded. */
}
void cn_area_forget(void) { far_blob = 0; far_cap = 0; pool_reset(); if (loaded) area_use(0); }

void cn_unload(void)
{
    strtab = 0; pool_n = pool_used = 0; pool = 0; cpfreq = 0; nstr = ncp = 0; nfnt = 0;
    slot = 0; gblob = 0; gcap = gused = ghot = 0; loaded = 0; gen++; near_blob = 0; near_cap = 0;

}

/* ---- glyph cache ---- */
/* A full mix, not a masked product. (cp * K) & 511 depends only on cp & 511, so taking the low bits made the table
 * behave as if it had 512 entries shared by characters 512 code points apart: on the home screen that alone turned
 * 90 distinct glyphs into 18870 card reads and 18 ms per frame. Two multiply/shift rounds cost nothing next to that. */
static u32 slot_of(int id, unsigned cp)
{
    u32 h = cp * 2654435761u;
    h ^= h >> 16; h *= 2246822519u; h ^= h >> 13;
    return (h ^ ((u32)id * 0x9e3779b1u)) & (CN_NSLOT - 1);
}
/* A linear scan, on the miss path only: ~90 misses per screen against ~300 comparisons each is nothing next to one
 * card read, and it buys back the 2.4 KB a sorted copy of the table would take out of the glyph arena. */
static int find_gi(unsigned cp)
{
    for (int i = 0; i < ncp; i++) if (cpfreq[i] == cp) return i;
    return -1;
}
/* Direct mapping meant two glyphs that hashed to the same entry evicted each other on every single frame -- 90
 * distinct glyphs cost 18870 card reads. Linear probing removes the eviction: a glyph only ever leaves the table when
 * the table is full, and then the home slot gives way (which may orphan a probe chain; that self-heals with one read
 * and only happens under load). */
static cslot *probe(int id, unsigned cp, int *hit)
{
    u32 h = slot_of(id, cp), i = h;
    for (int n = 0; n < CN_PROBE; n++, i = (i + 1) & (CN_NSLOT - 1)) {
        cslot *e = &slot[i];
        if (!SLOT_TAG(e)) { *hit = 0; return e; }
        if (SLOT_TAG(e) == (u16)(id + 1) && cpfreq[SLOT_GI(e)] == cp) { *hit = 1; return e; }
    }
    *hit = 0; return &slot[h];
}
/* b36: same walk, keyed by glyph index. fetch() only has gi, and after an eviction moved entries around it has to ask
 * again where the new entry belongs -- e comes from a probe done before the removal and can point at a slot that has
 * since been filled by a shifted neighbour. */
static cslot *probe_gi(int id, int gi, int *hit)
{
    u32 h = slot_of(id, cpfreq[gi]), i = h;
    for (int n = 0; n < CN_PROBE; n++, i = (i + 1) & (CN_NSLOT - 1)) {
        cslot *e = &slot[i];
        if (!SLOT_TAG(e)) { *hit = 0; return e; }
        if (SLOT_TAG(e) == (u16)(id + 1) && SLOT_GI(e) == (u16)gi) { *hit = 1; return e; }
    }
    *hit = 0; return &slot[h];
}
/* b36: linear probing needs a proper delete. Clearing a slot's tag punches a hole in the middle of a probe chain and
 * every entry that probed through it becomes unfindable -- it is still in the arena, still accounted for, but the
 * lookup walks past the hole to an empty slot and reports a miss, so the glyph is read again and the entry is
 * duplicated. Measured while gliding: 103 lookups, ~22 genuinely absent, 41 misses -- the other 19 were orphans.
 * Backward shift moves the tail of the cluster down into the hole, which keeps every chain intact. */
static u32 home_of(const cslot *e) { return slot_of((int)SLOT_TAG(e) - 1, cpfreq[SLOT_GI(e)]); }
static void slot_remove(int i)
{
    int hole = i;
    for (int n = 1; n < CN_NSLOT; n++) {
        int j = (i + n) & (CN_NSLOT - 1); cslot *e = &slot[j];
        if (!SLOT_TAG(e)) break;
        if ((((u32)hole - home_of(e)) & (CN_NSLOT - 1)) >= (((u32)j - home_of(e)) & (CN_NSLOT - 1))) continue;   /* its chain does not cross the hole */
        slot[hole].tg = e->tg; slot[hole].off = e->off; slot[hole].len = e->len;   /* field by field: a struct
                                                    assignment of a packed 10-byte slot calls __aeabi_memcpy */
        slot[hole].by = e->by; slot[hole].h = e->h;
        if (CREF_T(j)) CREF_S(hole); else CREF_C(hole);
        hole = j;
    }
    slot[hole].tg = 0;
    CREF_C(hole);
}
static void scratch_reset(void)
{
    for (;;) {                                               /* last resort: drop every scratch entry, hot prefix stays */
        int k = -1;
        for (int i = 0; i < CN_NSLOT && k < 0; i++) if (SLOT_TAG(&slot[i]) && slot[i].off >= ghot) k = i;
        if (k < 0) break;
        slot_remove(k);
    }
    gused = ghot; cn_stats[6]++;
}
/* b36: CLOCK as before, but delete through slot_remove, and hand the victim's bytes straight to the new glyph when it
 * fits. Reusing the offset means no hole, no compact() and no gused growth -- and a full screen used to call compact()
 * (a 77 x 128 slot scan plus a 12 KB pack) once per eviction, ~40 times a frame. */
static int evict_one(void)
{
    /* b40: CLOCK needs a second lap. With one lap the hand only clears reference bits and never evicts, so evict_one
     * always returned 0 and allocate() fell through to scratch_reset(), dropping all ~84 live glyphs on every miss. */
    for (int lap = 0; lap < 2; lap++) {
        for (int n = 0; n < CN_NSLOT; n++) {
            int i = HAND; HAND = (u16)((HAND + 1) & (CN_NSLOT - 1));
            cslot *e = &slot[i];
            if (!SLOT_TAG(e) || e->off < ghot) continue;         /* the hot prefix is never evicted */
            if (CREF_T(i)) { CREF_C(i); continue; }
            slot_remove(i); cn_stats[6]++; return 1;
        }
    }
    return 0;
}
static u32 steal(u32 need)
{
    /* b40: no reference bit is cleared here -- steal() only asks for a block big enough, and clearing on a failed size
     * test would throw away recency information the next evict_one() needs to pick the right victim. */
    for (int n = 0; n < CN_NSLOT; n++) {
        int i = HAND; HAND = (u16)((HAND + 1) & (CN_NSLOT - 1));
        cslot *e = &slot[i];
        if (!SLOT_TAG(e) || e->off < ghot) continue;
        if (CREF_T(i)) continue;
        if ((((u32)e->len + 3) & ~3u) < need) continue;          /* too small to hold it: let it live, look on */
        u32 off = e->off;
        slot_remove(i); cn_stats[6]++;
        return off;
    }
    return 0;
}
/* b48: where a fetched glyph goes. probe_gi() walks CN_PROBE slots and, finding no empty one, hands back the HOME
 * slot -- but that slot may still hold a live entry, and the insert then overwrote it. The owner was never evicted,
 * so it was simply lost, and the next frame read it back from the card; with the 1-bit pack the table reached 127 of
 * 128 and 15.9% of lookups missed for exactly this reason. Make room with a real eviction and ask again.
 * Returns the slot to write, or 0 when the glyph is already in the table (nothing to store). */
static cslot *ins_probe(int id, int gi)
{
    int h = 0; cslot *t = probe_gi(id, gi, &h);
    if (h) return 0;
    if (!SLOT_TAG(t)) return t;
    if (!evict_one()) return t;                 /* nothing can be evicted: overwrite rather than lose the glyph */
    h = 0; t = probe_gi(id, gi, &h);            /* the eviction shifted neighbours, so probe again */
    return h ? 0 : t;
}
/* b31: throwing the whole scratch away used to be the only way to make room, and on a full working set it fired
 * once per frame -- every glyph on screen was read back from the card, which on a C4 card is the entire frame time.
 * A gliding list keeps almost the same glyphs on screen, so dropping entries instead keeps them resident and only the
 * few that actually entered the view are read. b35 selects the victim with CLOCK rather than by allocation offset
 * (offsets stop meaning "oldest" once the arena is full and entries are re-allocated over and over). RESET still runs
 * as the last resort, when nearly every entry is still live. */
/* Glyphs come and go in a screen's working set, and a replacement is rarely the same size as what it replaces, so the
 * arena collects holes. Measured on the home screen: 78 live glyphs worth 11 KB sat in a full 36 KB arena, and the
 * resulting reset threw away a working set that would have fitted three times over. Packing them down is enough, and
 * the live set is small enough that the quadratic scan (78 x 1024) costs less than a single card read. */
static void mv(u8 *d, const u8 *s, u32 n) { if (d < s) { for (u32 i = 0; i < n; i++) d[i] = s[i]; } else { for (u32 i = n; i--;) d[i] = s[i]; } }
/* b37: p_fread hands the request straight to fs_read, which returns at a cluster boundary. A stride run can cross
 * one, so keep asking until it is full -- each extra call is another command, which is why the runs are kept short. */
static int io_fill(u8 *d, u32 n)
{
    u32 got = 0;
    while (got < n) { int r = cn_io_read(d + got, n - got); if (r <= 0) break; got += (u32)r; }
    return (int)got;
}
static void compact(void);
/* Space for one glyph. Returns 1 when *out is the bump pointer (gused may then be shrunk after the real length is
 * known), 0 when the bytes were taken from a dead entry, -1 when nothing could be found. */
static int allocate(u32 need, u32 *out)
{
    if (gused + need > gcap) { u32 off = steal(need); if (off) { *out = off; return 0; } }
    while (gused + need > gcap) { if (!evict_one()) break; compact(); }
    if (gused + need <= gcap) { *out = gused; gused += need; return 1; }
    scratch_reset();
    if (gused + need <= gcap) { *out = gused; gused += need; return 1; }
    return -1;
}
static void compact(void)
{
    u32 w = ghot, last = 0, live = 0; int have = 0;
    for (;;) {
        int best = -1; u32 bo = 0xffffffffu;
        for (int i = 0; i < CN_NSLOT; i++) { const cslot *e = &slot[i];
            if (!SLOT_TAG(e) || e->off < ghot) continue;
            if ((have && e->off <= last) || e->off >= bo) continue;
            bo = e->off; best = i; }
        if (best < 0) break;
        cslot *e = &slot[best]; u32 len = e->len;
        if (e->off != w) mv(gblob + w, gblob + e->off, len);
        e->off = (u16)w; w += (len + 3) & ~3u; last = bo; have = 1; live++;
    }
    gused = w; cn_diag[4] = live | ((w - ghot) << 10);
}
static int fetch(int id, int gi, cslot *e)
{
    const cnf_t *F = &fnt[fmap[id]]; u8 ib[8]; int ok = 0;
    /* the platform has one sequential stream at a time (src/plat.h), and it is not ours to keep: open per glyph */
    if (cn_io_open(F->stride ? CN_PATH2 : CN_PATH)) return 0;
    if (F->stride) {
        /* b37: header and bitmap sit in one run of F->stride bytes, so a miss costs a single SD command. The run is
         * reserved whole and shrunk to the bitmap's real length once the header is in hand -- the padding never stays
         * in the arena, it only has to fit while the run is being read. */
        u32 len = F->stride, goff = F->blob + (u32)gi * F->stride, dst = 0;
        if (goff + len > F->blob + F->blob_len) len = F->blob + F->blob_len - goff;
        int bumped = allocate(len, &dst);
        if (bumped >= 0 && !cn_io_seek(goff)) {
            int got = io_fill(gblob + dst, len);
            u16 ln = got >= 8 ? rd16(gblob + dst) : 0;
            if (ln && ln <= 1023 && 8u + ln <= (u32)got) {
                /* the run is {u16 len, u8 by, u8 h, u32 pad} then the bitmap: by/h are at 2 and 3, NOT at 4 and 5 --
                 * b37 read the padding there, got h = 0, and drew every Chinese glyph with no height at all */
                u8 by = gblob[dst + 2], hh = gblob[dst + 3];
                cslot *t = ins_probe(id, gi);                  /* b48: makes room instead of overwriting a live one */
                if (!t) { if (bumped) gused = dst; ok = 1; }
                else {
                    mv(gblob + dst, gblob + dst + 8, ln);          /* drop the inline header, bitmap stays put */
                    SLOT_SET(t, id, gi); t->off = (u16)dst; t->len = ln; t->by = by; t->h = hh;
                    if (bumped) gused = dst + ((ln + 3) & ~3u);
                    cn_stats[4]++; cn_stats[7]++; ok = 1;
                }
            }
        }
        if (!ok && bumped > 0) gused = dst;
    } else if (!cn_io_seek(F->idx + (u32)gi * 8) && cn_io_read(ib, 8) == 8) {
        u32 o4 = rd32(ib); u16 ln = rd16(ib + 4);
        if (ln && ln <= 1023 && o4 * 4 + ln <= F->blob_len) {
            u32 need = (ln + 3) & ~3u, dst = 0;
            /* overwrite the entry being evicted when it is big enough: a replacement then costs no space at all */
            if (SLOT_TAG(e) && e->off >= ghot && (((u32)e->len + 3) & ~3u) >= need) dst = e->off;
            else {
                if (gused + need > gcap) dst = steal(need);          /* b36: take a dead entry's bytes, no packing */
                while (!dst && gused + need > gcap) {
                    if (!evict_one()) break;
                    compact();
                    if (gused + need <= gcap) { dst = gused; gused += need; }
                }
                if (!dst && gused + need <= gcap) { dst = gused; gused += need; }
                if (!dst) { scratch_reset(); if (gused + need <= gcap) { dst = gused; gused += need; } }
            }
            if (dst && !cn_io_seek(F->blob + o4 * 4) && cn_io_read(gblob + dst, ln) == (int)ln) {
                cslot *t = ins_probe(id, gi);                     /* b48: evicts when the probe window is full */
                if (!t) ok = 1;
                else {
                    SLOT_SET(t, id, gi); t->off = (u16)dst; t->len = ln; t->by = ib[6]; t->h = ib[7];
                    cn_stats[4]++; cn_stats[7]++; ok = 1;
                }
            }
        }
    }
    cn_io_close();
    return ok;
}
/* b81: load the glyphs behind a picker's strings before the frame that shows them.
 *
 * One miss is four platform calls on the same file (open / seek / read / close) and the option rows of the video pages
 * resolve forty-odd characters that have never been drawn, so opening one of those panels spent a third of a second
 * doing nothing and then showed it -- the same "the screen paints itself" the menu had, one level down. Here the
 * characters become pack indices, get sorted, and are read as a few contiguous runs behind ONE open: the same forty
 * glyphs cost a couple of commands instead of a hundred and sixty. They go through the ordinary slot table (the caller
 * is a picker, forty entries, so b48's saturation -- an insert overwriting a live entry -- is not in play), which also
 * means every later frame finds them there and nothing has to know this ran. */
#define CN_WARMN 256                     /* the most glyphs one call will gather (b170: was 96, a page needs more) */
#define CN_WARMB 1024                    /* stack buffer for one contiguous run (b170: was 512 -- longer runs, fewer reads) */
static u32 u8_next(const char **p)
{
    const u8 *s = (const u8 *)*p; u32 c = *s;
    if (c < 0x80) { *p += 1; return c; }
    if ((c & 0xe0) == 0xc0) { *p += 2; return (c & 0x1fu) << 6 | (s[1] & 0x3fu); }
    if ((c & 0xf0) == 0xe0) { *p += 3; return (c & 0x0fu) << 12 | (s[1] & 0x3fu) << 6 | (s[2] & 0x3fu); }
    if ((c & 0xf8) == 0xf0) { *p += 4; return (c & 7u) << 18 | (s[1] & 0x3fu) << 12 | (s[2] & 0x3fu) << 6 | (s[3] & 0x3fu); }
    *p += 1; return c;
}
/* b83: same scan as b82, different destination -- the pool instead of the arena. No allocate(), so no eviction and no
 * compact() can land in the middle of the frame that has to show the sheet, and no slot entry is spent, so a page
 * prewarmed once is still warm however long it is browsed. */
void cn_warm(const font *f, const char *const *v, int n)
{
    cn_wstats[0]++;
    if (!loaded || !v || n <= 0) return;
    int id = font_id(f); if (id < 0 || fmap[id] < 0) return;
    const cnf_t *F = &fnt[fmap[id]]; u32 st = F->stride; if (!st) return;
    u16 g[CN_WARMN]; int ng = 0;                    /* glyph indices, not keys: the read offset is gi * stride */
    for (int i = 0; i < n; i++) {
        const char *s = cn_tr(v[i]); if (!s) continue;
        while (*s) {
            u32 cp = u8_next(&s); if (cp < 0x2e80) continue;
            int gi = find_gi(cp); if (gi < 0 || (unsigned)gi < hot_n[id]) continue;    /* the prefilled run is already here */
            if (pool_find(POOL_KEY(id, gi))) continue;
            int j = 0; while (j < ng && g[j] != gi) j++;
            if (j < ng || ng >= CN_WARMN) continue;
            int k = ng; while (k > 0 && g[k - 1] > gi) { g[k] = g[k - 1]; k--; } g[k] = gi; ng++;
        }
    }
    if (!ng) return;
    cn_wstats[5] += (u32)ng;
    if (cn_io_open(CN_PATH2)) { cn_wstats[2]++; return; }
    u8 buf[CN_WARMB];
    for (int i = 0; i < ng; ) {
        int m = 1;
        /* a gap of up to three glyphs is cheaper to read through than to pay a second seek for -- 240 wasted
         * bytes against one card command, and the option words of a picker are close but not adjacent in frequency
         * order. Wider gaps start a new run. */
        while (i + m < ng && g[i + m] - g[i + m - 1] <= 4 && ((u32)(g[i + m] - g[i]) + 1) * st <= CN_WARMB) m++;
        u32 bytes = ((u32)(g[i + m - 1] - g[i]) + 1) * st;
        int got = !cn_io_seek(F->blob + (u32)g[i] * st) && io_fill(buf, bytes) == (int)bytes;
        if (got) cn_wstats[3]++;
        if (got)
            for (int j = 0; j < m; j++) {
                u8 *b = buf + (u32)(g[i + j] - g[i]) * st; u16 ln = rd16(b);
                if (!ln || ln > 1023 || 8u + ln > st) continue;
                u16 need = (u16)((ln + 1) & ~1u);
                if (pool_n >= CN_POOLN || pool_used + need > CN_POOLB) continue;   /* full: the draw path fetches it itself */
                int k = pool_n;                                                 /* keep the directory sorted for pool_find() */
                u16 key = POOL_KEY(id, g[i + j]);
                while (k > 0 && pool_dir[k - 1].key > key) {
                    pool_dir[k].key = pool_dir[k - 1].key; pool_dir[k].off = pool_dir[k - 1].off;
                    pool_dir[k].len = pool_dir[k - 1].len; pool_dir[k].by = pool_dir[k - 1].by; pool_dir[k].h = pool_dir[k - 1].h;
                    k--;
                }
                pool_dir[k].key = key; pool_dir[k].off = pool_used; pool_dir[k].len = ln;
                pool_dir[k].by = b[2]; pool_dir[k].h = b[3];
                for (u16 q = 0; q < ln; q++) pool_buf[pool_used + q] = b[8 + q];
                pool_used += need; pool_n++; cn_wstats[1]++;
            }
        i += m;
    }
    cn_io_close();
}
const glyph *cn_glyph(const font *f, unsigned cp, const u8 **blob)
{
    if (!loaded || cp < 0x2e80) return 0;
    int id = font_id(f); if (id < 0 || fmap[id] < 0) return 0;
    const cnf_t *F = &fnt[fmap[id]];
    int hit = 0; cslot *e = probe(id, cp, &hit);
    cn_diag[5]++;
    if (!hit) {
        int gi = find_gi(cp); if (gi < 0) return 0;
        /* b77: inside a prefetched run the address is arithmetic -- no card read, no slot of its own, so the runs can
         * be far bigger than the 256-entry table could hold */
        if (F->stride && (unsigned)gi < hot_n[id]) {
            const u8 *g = gblob + hot_base[id] + (u32)gi * F->stride; u16 ln = rd16(g);
            if (ln && 8u + ln <= F->stride) {
                g_tmp.off = 0; g_tmp.bx = 0; g_tmp.by = (signed char)g[2]; g_tmp.w = F->px; g_tmp.h = g[3];
                g_tmp.adv16 = (unsigned short)(F->px * 16); *blob = g + 8;
                return &g_tmp;
            }
        }
        /* b83: the prewarmed pool sits between the run and the table -- see the note at CN_POOLB */
        { pent *pe = pool_n ? pool_find(POOL_KEY(id, gi)) : 0;
          if (pe) {
              g_tmp.off = 0; g_tmp.bx = 0; g_tmp.by = (signed char)pe->by; g_tmp.w = F->px; g_tmp.h = pe->h;
              g_tmp.adv16 = (unsigned short)(F->px * 16); *blob = pool_buf + pe->off; cn_wstats[4]++;
              return &g_tmp;
          } }
        cn_stats[3]++;
        if (!fetch(id, gi, e)) return 0;
        hit = 0; e = probe(id, cp, &hit);                          /* b36: evictions shift entries, re-read the slot */
        if (!hit) return 0;
    } else cn_stats[2]++;
    CREF_S((int)(e - slot));                                      /* b35: this entry was drawn since the last sweep */
    g_tmp.off = 0; g_tmp.bx = 0; g_tmp.by = (signed char)e->by; g_tmp.w = F->px; g_tmp.h = e->h;
    g_tmp.adv16 = (unsigned short)(F->px * 16);
    *blob = gblob + e->off;
    return &g_tmp;
}

/* b34: the advance of a CJK glyph without touching the card. text16 measures every line in every band it is *not*
 * drawn in, so the same characters were resolved ten times per frame; on a miss that is two SD commands each, and the
 * cache was asked for the whole screen ten times per frame. cn_glyph() reports a constant advance for a pack (F->px),
 * so measuring needs no cache lookup at all. */
int cn_adv16(const font *f, unsigned cp)
{
    if (!loaded || cp < 0x2e80) return 0;
    int id = font_id(f); if (id < 0 || fmap[id] < 0) return 0;
    return (int)fnt[fmap[id]].px * 16;
}
/* ---- strings ---- */
/* No pointer-keyed memo here on purpose. Callers do pass reusable buffers (menu.c builds a tile's subtitle into one
 * char[128] and calls tr() on it once per tile), so a cache that keys on the address alone hands back the previous
 * tile's answer -- or, worse, the buffer itself, which by then holds the new English text. Ten comparisons over 765
 * entries are cheaper than being wrong. */
const char *cn_tr(const char *en)
{
    if (!loaded || !en || !*en) return en;
    u32 h = fnv(en), lo = 0, hi = nstr;
    while (lo < hi) { u32 m = (lo + hi) >> 1; u32 id = rd32(strtab + 6 * m);
        if (id == h) return pool + rd16(strtab + 6 * m + 4); if (id < h) lo = m + 1; else hi = m; }
    return en;
}

/* ---- loading ---- */
static const u16 CN_HOT[8] = { 40, 24, 24, 32, 8, 40, 0, 24 };   /* F_XS F_SM F_MD F_MDB F_LG F_ROW F_XL F_S9L */
static const u8 CN_PREFW[8] = { 12, 2, 2, 2, 1, 14, 0, 1 };      /* b77: a face's share of the wide budget (same order) */
/* b78: the pack stamps every face with `hot = 200`, and prefill() clamped to it -- so the b77 budget was computed and
 * then thrown away: F_XS asked for 481 runs and got 200, i.e. 7.2 KiB of a 49 KiB budget, and the first frame still
 * missed most of its subtitles (each miss = one SD command, ~9 ms, ten bands -> "the screen paints itself downwards").
 * The counts below spend the budget where the opening frame actually draws. F_XS carries every subtitle, hint, tab and
 * chip label, so it is taken whole (926 runs, 33 KiB): the home screen cannot miss a run at all. F_MDB (tile titles)
 * and F_ROW (list rows) get the rest in the ratio one screen needs. Total 48976 B of the 65535 B arena; the ~16 KiB
 * left is the working set, which is enough for the couple of hundred glyphs a screen resolves beyond the runs. */
static const u16 CN_PREFN[8] = { 960, 120, 16, 56, 6, 100, 0, 6 }; /* F_XS F_SM F_MD F_MDB F_LG F_ROW F_XL F_S9L */
/* The hot prefix is a compromise: it turns "the first frame draws ~180 glyphs" into one contiguous read per font
 * instead of ~180 opens, but every byte it keeps is a byte the working set cannot. An eighth of the space is enough
 * for the most common characters of a face and leaves the rest for whatever the current screen actually draws -- which
 * is what decides whether the cache stops fetching after the first frame. */
/* b77: `wide` is the menu opening: there the arena is the 64 KiB static scratch and the first frame is the cold one.
 * With the stride pack a miss costs a whole SD command (~7 ms) no matter that the glyph is 36 bytes, so ten bands
 * each stopping to read is exactly the "the screen paints itself from the top" the camera shows. A run of N glyphs is
 * the same one command, so the prefix is now worth a large share of the arena: three quarters of it, weighted towards
 * the 13 px and 24 px faces the menus are drawn with. The rest stays free for whatever the screen asks for. */
static void prefill(int wide)
{
    u8 ib[CN_HOTMAX * 8];
    /* b90: this function seeks without ever opening. On the boot path the stream happened to be open (cn_load_one
     * still holds it), but the call that matters -- cn_area(1), the menu opening onto the 64 KiB static arena -- runs
     * from the input handler with no stream open at all, so every cn_io_seek() below failed, every font hit its
     * `continue`, and the arena came up empty: ghot = 0, cn_stats[5] = 0, hot_n[] all zero. The 48 KiB hot prefix has
     * never been resident since b78. Everything Chinese was being served from the 256-entry slot table, the 10 KiB
     * pool, or the card. Opening here is what makes the wide prefill actually read. */
    if (wide && cn_io_open(CN_PATH2)) return;
    u32 budget = wide ? gcap * 3u / 4u : gcap / 8u;
    int wsum = 0;
    for (int k = 0; k < nfnt; k++) wsum += wide ? CN_PREFW[fnt[k].id] : 1;
    for (int k = 0; k < nfnt; k++) {
        cnf_t *F = &fnt[k];
        u32 per = wide ? budget * CN_PREFW[F->id] / (u32)(wsum ? wsum : 1) : gcap / 8u / (u32)(nfnt ? nfnt : 1);
        if (F->stride) {
            u32 hot = wide ? CN_PREFN[F->id] : 0;
            if (hot > F->n) hot = F->n;                    /* b78: no F->hot clamp -- the pack's 200 is arbitrary and
                                                            * it was silently capping every run to a third of its budget */
            while (hot && gused + hot * F->stride > gcap) hot--;
            if (!hot) continue;
            u32 bytes = hot * F->stride;
            if (cn_io_seek(F->blob) || io_fill(gblob + gused, bytes) != (int)bytes) continue;
            for (u32 i = 0; i < hot; i++) {                    /* a truncated run would serve garbage: cut it at the first bad record */
                const u8 *g = gblob + gused + i * F->stride; u16 ln = rd16(g);
                if (!ln || ln > 1023u || 8u + ln > F->stride) { hot = i; break; }
            }
            if (!hot) continue;
            u32 used_bytes = hot * F->stride;
            hot_base[F->id] = gused; hot_n[F->id] = (u16)hot;
            gused += used_bytes; ghot = gused; cn_stats[5] += used_bytes; cn_diag[1] = ghot;
            continue;
        }
        int hot = CN_HOT[F->id]; if (hot > F->hot) hot = F->hot; if (hot > CN_HOTMAX) hot = CN_HOTMAX;
        if (hot <= 0) continue;
        u32 nb = (u32)hot * 8;
        if (cn_io_seek(F->idx) || cn_io_read(ib, nb) != (int)nb) continue;
        while (hot > 0) {                                  /* the largest prefix that fits this font's share */
            u32 bytes = (rd32(ib + (hot - 1) * 8) * 4 + rd16(ib + (hot - 1) * 8 + 4) + 3) & ~3u;
            if (bytes <= per && gused + bytes <= gcap) break;
            hot--;
        }
        if (hot <= 0) continue;
        u32 bytes = (rd32(ib + (hot - 1) * 8) * 4 + rd16(ib + (hot - 1) * 8 + 4) + 3) & ~3u;
        if (cn_io_seek(F->blob) || cn_io_read(gblob + gused, bytes) != (int)bytes) continue;
        for (int i = 0; i < hot; i++) {
            u32 o4 = rd32(ib + i * 8); u16 ln = rd16(ib + i * 8 + 4);
            if (!ln || o4 * 4 + ln > F->blob_len) continue;
            int hit; cslot *e = probe(F->id, cpfreq[i], &hit);
            e->tg = 0; SLOT_SET(e, F->id, i); e->off = (u16)(gused + o4 * 4);
            e->len = ln; e->by = ib[i * 8 + 6]; e->h = ib[i * 8 + 7];
            CREF_S((int)(e - slot));
        }
        gused += bytes; ghot = gused; cn_stats[5] += bytes; cn_diag[1] = ghot;
    }
    if (wide) cn_io_close();
}
/* ---- one-shot diagnostic: what characters does the firmware's own text actually use? ----
 * The S9 menu draws every row it does not translate with nm_title(), i.e. with the camera's own Chinese, and that
 * text is not in any image we can read offline: the UI app builds a UTF-16 block in RAM at 0x051dcd00 from a
 * compressed resource. Without the character set of that block, deciding what to put in the glyph pack is guesswork
 * (that is how "智能HDR" came out as "?能HDR", and how the pack ended up missing 250 characters the menus do use).
 *
 * Put an empty a:\CNDUMP on the card and the next boot writes a:\CNBITS.BIN: 8192 bytes, one bit per BMP code point,
 * every UTF-16 unit in the block. Nothing happens without that marker, so a normal card never gets written to.
 * < 300 distinct characters means the block was not up yet and nothing is written, so it simply retries. */
#ifndef CN_HOST
#define CN_TEXT_LO 0x051dcd00u
#define CN_TEXT_HI 0x05204d00u
static void cn_dump_text(void)
{
    if (cn_io_open("a:\\CNDUMP") != 0) return;          /* no marker: not a maintenance boot */
    cn_io_close();
    u32 alen = 0; u8 *bm = arena_base(&alen);
    if (!bm || alen < 8192) return;
    for (u32 i = 0; i < 8192; i++) bm[i] = 0;
    for (u32 a = CN_TEXT_LO; a < CN_TEXT_HI; a += 2) { u16 c = p_peek16(a); bm[c >> 3] |= (u8)(1u << (c & 7)); }
    int n = 0;
    for (u32 i = 0; i < 8192; i++) for (int b = 0; b < 8; b++) n += (bm[i] >> b) & 1;
    if (n > 300) p_file_write("a:\\CNBITS.BIN", bm, 8192);
}
#endif

static int cn_load_one(const char *path)
{
    cn_unload();
#ifndef CN_HOST
    cn_dump_text();
#endif
    u32 alen = 0; u8 *A = arena_base(&alen);
    if (!A || alen < 16384) { cn_stats[1]++; return -1; }
    if (cn_io_open(path)) { cn_stats[1]++; return -2; }
    u8 h[40]; int r = -3;
    if (cn_io_read(h, 40) == 40 && h[0] == 'N' && h[1] == 'Z' && h[2] == 'H' && h[3] == '1' && rd16(h + 4) >= 1 && rd16(h + 4) <= 3) {
        u8 nf = h[6]; u16 nc = rd16(h + 8), ns = rd16(h + 10);
        u32 so = rd32(h + 12), po = rd32(h + 16), pl = rd32(h + 20), co = rd32(h + 24), fo = rd32(h + 28);
        u32 need = (u32)ns * 6 + pl + (u32)nc * 2 + (u32)nf * 20 + CN_NSLOT * sizeof(cslot) + CN_CREF_W * 4 + 4 + 64;
        cn_diag[3] = need;                                     /* b31: how much the tables eat, the host can see it */
        if (nf && nf <= 8 && nc && ns && need < alen) {
            u32 off = 0;
            u8 *st = A + off; off += ((u32)ns * 6 + 3) & ~3u;
            char *plp = (char *)(A + off); off += (pl + 3) & ~3u;
            u16 *cps = (u16 *)(A + off); off += ((u32)nc * 2 + 3) & ~3u;
            cslot *sl = (cslot *)(A + off); off += CN_NSLOT * sizeof(cslot) + CN_CREF_W * 4 + 4; off = (off + 63) & ~63u;   /* b35: CLOCK bits + hand sit between the slots and the blob */
            if (cn_io_seek(so) == 0 && cn_io_read(st, (u32)ns * 6) == (int)((u32)ns * 6) &&
                cn_io_seek(po) == 0 && cn_io_read(plp, pl) == (int)pl &&
                cn_io_seek(co) == 0 && cn_io_read(cps, (u32)nc * 2) == (int)((u32)nc * 2) &&
                cn_io_seek(fo) == 0 && cn_io_read(fnt, (u32)nf * 20) == (int)((u32)nf * 20)) {
                /* the pack's records are ordered by font id but not dense (F_XL is not in it), so index by id */
                for (int i = 0; i < 8; i++) fmap[i] = -1;
                for (int i = 0; i < nf; i++) if (fnt[i].id < 8) fmap[fnt[i].id] = (signed char)i;
                strtab = st; pool = plp; cpfreq = cps; nstr = ns; ncp = nc; nfnt = nf;
                slot = sl; for (int i = 0; i < CN_NSLOT; i++) sl[i].tg = 0;
                for (int i = 0; i < CN_CREF_W; i++) CREFW(i) = 0; HAND = 0;
                gblob = A + off; gcap = alen - off; gused = ghot = 0;
                near_blob = gblob; near_cap = gcap;
                cn_diag[0] = alen; cn_diag[2] = gcap;
                if (gcap > 0xffff) gcap = 0xffff;          /* slot offsets are u16 */
                for (int k = 0; k < nf; k++) if (fnt[k].stride) cn_diag[3] |= 0x80000000u;   /* b37: stride pack in use */
                prefill(0);
                loaded = 1; gen++; cn_stats[0]++; r = 0;
                if (far_blob) area_use(1);
            }
        }
    }
    cn_io_close();
    if (r) { cn_unload(); cn_stats[1]++; }
    return r;
}
int cn_load(void)
{
    int r = cn_load_one(CN_PATH2);                 /* b37: the stride pack halves the commands per glyph */
    if (r) r = cn_load_one(CN_PATH);               /* absent or unreadable: fall back to the reference pack */
    return r;
}

/* ---- language selection ---- */
int cn_active(void) { return loaded; }
u32 cn_generation(void) { return gen; }
int cn_wanted(void)
{
    int l = cfg.lang;
    if (l == CN_LANG) return CN_LANG;
    if (l > 0) return l;                               /* a normal NOVA language (or out of range: the real code decides) */
    int cam = nm_language();
    return (cam == 6 || cam == 7) ? CN_LANG : 0;        /* the camera's two Chinese variants; 0 = let the real one decide */
}
int cn_nlangs(void) { return CN_LANG + 1; }
const char *cn_lang_name(int i) { return i == CN_LANG ? "\xe4\xb8\xad\xe6\x96\x87" : 0; }   /* 中文 */
