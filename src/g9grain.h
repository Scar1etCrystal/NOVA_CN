/* g9grain.h - G9G: Panasonic "Lumix" Grain + Authentic Film Grain + Date Watermark (streamed). */
#pragma once
#ifdef G9G_HOST
typedef unsigned int u32; typedef unsigned short u16; typedef unsigned char u8; typedef int i32; typedef short i16; typedef signed char i8;
#else
#include "plat.h"
typedef signed char i8;
#endif

enum { G9G_OFF = 0, G9G_LOW = 1, G9G_STD = 2, G9G_HIGH = 3 };
enum { G9G_ENG_FILM = 0, G9G_ENG_G9 = 1 };
enum { G9G_SZ_FINE = 0, G9G_SZ_MED = 1, G9G_SZ_COARSE = 2 };
enum { G9G_STAMP_OFF = 0, G9G_STAMP_7SEG = 1, G9G_STAMP_DOT = 2 };
enum { G9G_HAL_OFF = 0, G9G_HAL_LOW = 1, G9G_HAL_STD = 2, G9G_HAL_HIGH = 3 };

#define G9G_CFG_ON          0x80000000u
#define G9G_CFG_STAMP       0x40000000u
#define G9G_CFG_HAL         0x20000000u
#define G9G_CFG_STAMP_SHIFT 2u
#define G9G_CFG_HAL_SHIFT   4u
#define G9G_MAXW  4800u          /* widest band accepted (GX80 L = 4592) */
#define G9G_STRIP 2400u          /* strip width: ring = 3 x (G9G_STRIP + 4) bytes */

extern int g9g_cfg_engine;       /* 0 = Authentic film, 1 = Classic G9 */
extern int g9g_cfg_size;         /* 0 = Fine, 1 = Medium, 2 = Coarse */
extern int g9g_cfg_chroma;       /* 0 = Off (luma only), 1 = Auto (subtle color negative dye clouds) */
extern int g9g_cfg_stamp;        /* 0 = Off, 1 = 7-segment, 2 = Dot matrix */
extern int g9g_cfg_hal;          /* 0 = Off, 1 = Low, 2 = Standard, 3 = High */
extern int g9g_cfg_bw_hint;      /* 1 = known monochrome film/style */

int  g9g_sigma(int level, int cls);
void g9g_kernel(int cls, int k[3]);
u32  g9g_work_bytes(void);
int  g9g_band(const u8 *src, u8 *dst, u32 w, u32 h, u32 stride, int level, int cls, u32 seed);
int  g9g_band_step(const u8 *src, u8 *dst, u32 w, u32 h, u32 stride, int level, int cls, u32 seed, u32 step);
u32  g9g_noise_index(u32 seed, u32 nx, u32 ny);
void g9g_gauss_table(int sigma, u8 *t1024);
void g9g_chroma_band(const u8 *src_y, const u8 *src_c, u8 *dst_c, u32 w, u32 h, u32 stride, int fmt, int level, int cls, u32 seed);
void g9g_halation_band(const u8 *src_y, const u8 *src_c, u8 *dst_y, u8 *dst_c, u32 w, u32 h, u32 stride, int fmt, int level, int is_bw, u32 row0, u32 H, const u8 *full_y, const u8 *full_c);
void g9g_stamp_band(u8 *dst_y, u8 *dst_c, u32 w, u32 h, u32 stride, int fmt, u32 W, u32 H, u32 row0, int style, int yr, int mon, int day);

#ifndef G9G_HOST
int  g9g_hook_set(int level);
int  g9g_hook_set2(int level, int stamp);
int  g9g_hook_set3(int level, int stamp, int hal);
void g9g_hook_off(void);
int  g9g_hook_on(void);
int  nova_g9_blend(u32 *rq);
extern volatile u32 nova_g9_cfg;
extern volatile u32 nova_g9_step;
extern volatile u32 nova_g9_stats[9];
#endif
