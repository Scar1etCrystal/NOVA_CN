/* cn_hooks.c -- the public names src/i18n.h promises, re-defined over the real implementation.
 *
 * src/i18n.c is compiled through cn/src/i18n_renamed.c, so its symbols are real_tr(), real_i18n_glyph(), ... and
 * this file owns the normal names. Nothing else in the firmware knows the Chinese add-on exists: gfx.c, s9menu.c,
 * pages.c and feat.c keep calling tr() / i18n_glyph() / i18n_tick() and get Chinese when it is selected.
 *
 * The real loader keeps its state in statics and its data in the same free RAM we use, so before we take the arena
 * over (or hand it back) the real side is told to forget everything: cfg.lang is forced to 1 for the duration of a
 * real i18n_init(), which unloads without reading any file (src/i18n.c: load() returns early for li <= 1). */
#include "cn.h"
#include "i18n.h"
#include "feat.h"

extern const char *real_tr(const char *en);
extern const glyph *real_i18n_glyph(const font *f, unsigned cp, const u8 **blob);
extern int  real_i18n_adv16(const font *f, unsigned cp);
int cn_adv16(const font *f, unsigned cp);
extern void real_i18n_init(void);
extern void real_i18n_tick(void);
extern int  real_i18n_lang(void);
extern int  real_i18n_nlangs(void);
extern const char *real_i18n_lang_name(int i);
extern u32  real_i18n_generation(void);
extern int  real_i18n_wanted(void);

static int want_last = -1;

static void real_forget(void)
{
    int save = cfg.lang; cfg.lang = 1; real_i18n_init(); cfg.lang = save;
}

void cn_init(void) { want_last = -1; cn_tick(); }
void cn_tick(void)
{
    int w = cn_wanted(); if (!w) w = real_i18n_wanted();
    if (w == want_last) return;                        /* like the real one: no retry until the wish changes */
    want_last = w;
    if (w == CN_LANG) { if (!cn_active()) { real_forget(); cn_load(); } }
    else { if (cn_active()) cn_unload(); real_i18n_init(); }
}

const char *tr(const char *en) { return cn_active() ? cn_tr(en) : real_tr(en); }

const glyph *i18n_glyph(const font *f, unsigned cp, const u8 **blob)
{
    if (cn_active()) { const glyph *g = cn_glyph(f, cp, blob); if (g) return g; }
    return real_i18n_glyph(f, cp, blob);
}

/* b34: text16 asks this before resolving a glyph for measurement. Chinese answers with the pack's constant advance
 * (no cache lookup, no card read); every other language says "measure the normal way". */
int i18n_adv16(const font *f, unsigned cp)
{
    if (cn_active()) { int a = cn_adv16(f, cp); if (a) return a; }
    return real_i18n_adv16(f, cp);
}

void i18n_init(void)
{
    if (cn_wanted() == CN_LANG) real_forget(); else real_i18n_init();
    cn_init();
}
void i18n_tick(void) { cn_tick(); }
int i18n_lang(void) { return cn_active() ? CN_LANG : real_i18n_lang(); }
int i18n_nlangs(void) { return real_i18n_nlangs() + 1; }
const char *i18n_lang_name(int i) { const char *n = cn_lang_name(i); return n ? n : real_i18n_lang_name(i); }
u32 i18n_generation(void) { return cn_active() ? (cn_generation() | 0x40000000u) : real_i18n_generation(); }
int i18n_wanted(void) { int w = cn_wanted(); return w ? w : real_i18n_wanted(); }
