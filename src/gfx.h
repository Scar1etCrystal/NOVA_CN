#pragma once
#include "plat.h"
#include "assets.h"
#define RGB(r,g,b)  (0xff000000u | ((u32)(r) << 16) | ((u32)(g) << 8) | (u32)(b))
#define RGBA(r,g,b,a) (((u32)(a) << 24) | ((u32)(r) << 16) | ((u32)(g) << 8) | (u32)(b))
#define ALPHA(c,a) (((c) & 0xffffffu) | ((u32)(a) << 24))
extern u32 *g_fb;                                   /* 720x480 back buffer, 0xAARRGGBB */
void g_init(u32 *backbuffer);
void g_band(u32 *buf, int y0, int h);                 /* render rows y0..y0+h into buf (row 0 of buf = y0) */
void g_target(u32 *buf, int x0, int y0, int w, int h, int stride);   /* render the rect (x0,y0,w,h) into buf (stride in words) */
void g_to_osd(u32 *px, int w, int h, int stride);    /* 0xAARRGGBB -> OSD word 0xRRGGBBAA in place (alpha 0 -> 0) */
void g_clear(u32 c);
void g_fill(int x, int y, int w, int h, u32 c);     /* alpha in c is honoured (blend over what is there) */
void g_rrect(int x, int y, int w, int h, int r, u32 c);
void g_rframe(int x, int y, int w, int h, int r, int t, u32 c);
void g_vgrad(int x, int y, int w, int h, u32 top, u32 bottom);
int  g_text(const font *f, int x, int y, const char *s, u32 c);      /* y = top of line; returns advance */
int  g_text_w(const font *f, const char *s);
void g_text_r(const font *f, int xr, int y, const char *s, u32 c);   /* right aligned */
void g_text_c(const font *f, int xc, int y, const char *s, u32 c);   /* centred */
void g_icon(const icon *set, int id, int x, int y, u32 c);
void g_line(int x0, int y0, int x1, int y1, int thick, u32 c);
void g_plot(int x, int y, u32 c);
void g_clip(int x, int y, int w, int h); void g_noclip(void);
u32  g_band_hash(void);
void g_present(u32 *osd0, u32 *osd1, int stride_bytes, int opaque_only);   /* convert to the camera's OSD format */
/* ---- added for the restyled menu (M-Film film OS primitives) ---- */
/* text with the baseline at y and extra spacing `track` in 1/16 px (letter-spaced small caps use 40..64) */
int  g_textb(const font *f, int x, int y, const char *s, u32 c, int track);
int  g_textb_w(const font *f, const char *s, int track);
int  g_textb_c(const font *f, int xc, int y, const char *s, u32 c, int track);
int  g_textb_r(const font *f, int xr, int y, const char *s, u32 c, int track);
int  g_textb_fit(const font *f, int x, int y, const char *s, u32 c, int track, int maxw);   /* cut with an ellipsis */
void g_upper(char *d, const char *s, int n);                       /* phase 4: translated, upper case (UTF-8, Latin / Cyrillic / Greek) */
int  g_textb_cfit(const font *f, int xc, int y, const char *s, u32 c, int track, int maxw);
void g_disc(int cx8, int cy8, int r8, u32 c);                     /* anti-aliased; centre and radius in 1/256 px */
void g_ring(int cx8, int cy8, int r8, int t8, u32 c);
void g_line8(int x0_8, int y0_8, int x1_8, int y1_8, int w8, u32 c);
void g_convex(const int *xy8, int n, u32 c);                      /* convex polygon, either winding, up to 12 vertices */
void g_tri(int cx, int cy, int size, int dir, u32 c);             /* arrow head: dir 0 right, 1 down, 2 left, 3 up */
void g_dim(int x, int y, int w, int h, int k);                    /* scale the colour already there by k/256 */
void g_icon_scaled(const icon *set, int id, int x, int y, int size, u32 c);   /* nearest-neighbour bigger icon */
int  g_rows(int *y0, int *y1);                                    /* rows of the current band inside the clip; 0 = none */
void g_getclip(int *x0, int *y0, int *x1, int *y1);
u32 *g_row(int y);                                                /* pixels of row y (caller checks g_rows) */
u32  g_mix(u32 dst, u32 c, u32 a);                                /* c over dst at coverage a 0..255 */
int  g_isqrt(u32 v);
int  g_sin(int a); int g_cos(int a);                              /* a: 65536 = full turn; result 4096 = 1.0 */
