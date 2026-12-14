/* i18n_renamed.c -- upstream src/i18n.c, compiled under other names.
 *
 * The build compiles this file instead of src/i18n.c (which stays untouched): the public entry points come out as
 * real_tr(), real_i18n_glyph(), ... and cn/src/cn_hooks.c defines the normal names on top of them. Nothing else in
 * the firmware changes, and there is no linker trick -- the same wiring works for the camera build and the PC
 * simulator.
 *
 * If upstream ever adds an entry point to i18n.h, add it here and in cn_hooks.c. */
#define tr               real_tr
#define i18n_glyph       real_i18n_glyph
#define i18n_adv16       real_i18n_adv16
#define i18n_init        real_i18n_init
#define i18n_tick        real_i18n_tick
#define i18n_lang        real_i18n_lang
#define i18n_wanted      real_i18n_wanted
#define i18n_generation  real_i18n_generation
#define i18n_lang_name   real_i18n_lang_name
#define i18n_nlangs      real_i18n_nlangs
#include "../../src/i18n.c"
