/* gx80_state.h - read-only shooting/status state accessors for a HUD mod.
 * Panasonic DMC-GX80, firmware v1.2 ONLY (v1.3 data is shifted; do not use there).
 * Pass `night2HUD`, 19 Nov 2026. Static analysis + RAM dumps, NOT tested on the camera.
 * Full evidence, addresses and status tags: map/shooting-state.md.
 *
 * Rules for using this header:
 *  - Every accessor is a plain volatile load (byte/halfword/word, naturally aligned => atomic).
 *    Safe from any task, including our own task and the key-scan hook (task 14). No locking needed.
 *  - Only items tagged CERTAIN or LIKELY in the map have an accessor here. Where only the storage is
 *    certain but the value meaning is not, the accessor returns the raw code (suffix _raw).
 *  - Exposure values (Tv/Av/ISO/EC) are the camera's SETTING working copies (what M/S/A use and what the
 *    Wi-Fi API reads back). Whether they also hold the AE result displayed in P/iA is UNRESOLVED (map §1.1).
 *  - Nothing here writes camera state. Writers (setters) are documented in the map, not wrapped here.
 *  - Freestanding: no libc, no floats, no division instructions, no 64-bit division.
 *    Build check: clang --target=armv7a-none-eabi -mthumb -ffreestanding -O2 -c
 */
#ifndef GX80_STATE_H
#define GX80_STATE_H

typedef unsigned int   st_u32;
typedef signed int     st_s32;
typedef unsigned short st_u16;
typedef signed short   st_s16;
typedef unsigned char  st_u8;
typedef unsigned long long st_u64;

#define ST_R8(a)   (*(volatile st_u8  *)(a))
#define ST_R16(a)  (*(volatile st_u16 *)(a))
#define ST_RS16(a) (*(volatile st_s16 *)(a))
#define ST_R32(a)  (*(volatile st_u32 *)(a))
#define ST_RS32(a) (*(volatile st_s32 *)(a))

/* ---- base addresses ---------------------------------------------------------------------------- */
#define ST_S    0x01f600c8u   /* settings working copy; S+off <-> U 0x40000+(off-0xe8) for off-0xe8 < 0x358 */
#define ST_S2   0x01f5d0c8u   /* UI/camera working struct (S2 = S - 0x3000) */
#define ST_EVT  0x01f562c0u   /* UI-side copy of the last 0x40-byte key event (built by task 14) */
#define ST_KS   0x01fc88bcu   /* raw key-scan struct (task 14, rewritten every 10 ms by 0x164f82) */

/* ================================================================================================
 * 1. Exposure settings (working copies)                                     map §1
 * ================================================================================================ */
/* Shutter Tv, APEX x 256 (0 = 1 s, 0x700 = 1/125, -1536 = 60 s); 0x4000 = Bulb. CERTAIN (setter 0x36a0b6
 * writes it; Wi-Fi readback 0x39c152). */
static inline int st_tv_apex256(void)  { return ST_RS16(ST_S + 0x2bc); }
/* Aperture Av, APEX x 256 (0 = F1.0, 0x500 = F5.6). CERTAIN (setter 0x36a066, readback 0x39c162). */
static inline int st_av_apex256(void)  { return ST_RS16(ST_S + 0x2ba); }
/* Lens aperture limits, APEX x 256 (leaf getters 0x2783a0 / 0x2783d0 read these; dump 392 = F1.7, 2304 = F22).
 * Lens block pointer *(u32*)0x01fc8dd4 -> fields read by the getters. CERTAIN values via getters; the
 * accessors below read the getters' result by calling them (Thumb, any task, no side effects). */
static inline int st_av_open_apex256(void)  { return ((int (*)(void))(0x2783a0u | 1))(); }
static inline int st_av_close_apex256(void) { return ((int (*)(void))(0x2783d0u | 1))(); }
/* Exposure compensation index, u8: 15 = 0 EV, 1/3 EV steps, 0..30 = -5..+5 EV. LIKELY (dump 15). */
static inline int st_ec_index(void)    { return ST_R8(ST_S + 0x2b6); }
static inline int st_ec_thirds(void)   { return st_ec_index() - 15; }
/* ISO setting index, u8 (U 0x4006a). Storage CERTAIN (setter 0x28e4bc). 0 = AUTO, 1 = i.ISO: LIKELY
 * (ISO popup list 0x1d20c74 = {0,1,5,6..24,26,28,29,30,32}). Index -> ISO number mapping: UNRESOLVED. */
static inline int st_iso_index_raw(void) { return ST_R8(ST_S + 0x152); }
static inline int st_iso_is_auto(void)   { int i = st_iso_index_raw(); return i == 0 || i == 1; }

/* Shooting mode index (S2+0x348, = mode-dial code for PASM). CERTAIN storage; P/A/S/M grouping CERTAIN
 * (0x2b1a00), M = 0x12 CERTAIN (bulb only allowed there, 0x28d67e); P/A/S order LIKELY. */
#define ST_MODE_P 0x0b
#define ST_MODE_A 0x10
#define ST_MODE_S 0x11
#define ST_MODE_M 0x12
static inline int st_mode(void)          { return ST_R8(ST_S2 + 0x348); }
static inline int st_mode_is_pasm(void)  { int m = st_mode(); return m == 0x0b || m == 0x10 || m == 0x11 || m == 0x12; }
static inline int st_is_bulb(void)       { return st_tv_apex256() == 0x4000 && st_mode() == ST_MODE_M; }
/* Physical mode-dial code from the last key event (+0x2a). CERTAIN. Ladder-2 codes P 0x0b, A 0x10, S 0x11,
 * M 0x12, Creative Video 0x0d (LIKELY); iA 0x16; other ladder-1 codes 0x09/0x13/0x1e/0x17 unnamed. */
static inline int st_mode_dial(void)     { return ST_R8(ST_EVT + 0x2a); }

/* White balance mode, u8 (S2+0x34d). Storage CERTAIN (Wi-Fi WB set path 0x39be5c / 0x36599c);
 * 0 = AWB LIKELY (dump 0); 0x0d = colour-temperature mode CERTAIN (then Kelvin below is used). */
static inline int st_wb_mode_raw(void)   { return ST_R8(ST_S2 + 0x34d); }
static inline int st_wb_kelvin(void)     { return ST_R16(ST_S + 0x142); }   /* U 0x4005a, LIKELY K */

/* Drive mode code, u8 (S2+0x37e; copies U 0x401cf / S+0x2b7; setter 0x229aec). Storage CERTAIN.
 * Codes compared in firmware: 6,8,9,11,12,13,14,15; 13 = 4K Photo LIKELY; others UNRESOLVED. */
static inline int st_drive_raw(void)     { return ST_R8(ST_S2 + 0x37e); }

/* Focus mode, u8 (S+0x2b8 = U 0x401d0; written by 0x380c00). CERTAIN storage. Menu order 4,6,5,3:
 * 4 AFS, 6 AFF, 5 AFC, 3 MF = LIKELY. Effective value (after mode rules) at 0x1f607e5. */
#define ST_FOCUS_AFS 4
#define ST_FOCUS_AFF 6
#define ST_FOCUS_AFC 5
#define ST_FOCUS_MF  3
static inline int st_focus_mode(void)    { return ST_R8(0x1f607e0u + 5); }
/* AF area mode, u8 (S+0xfe = U 0x16), menu list {0,2,7,8,3,4} = Face, Tracking, 49-area, Custom multi,
 * 1-area, Pinpoint: LIKELY (6 choices, manual order). */
static inline int st_af_area_raw(void)   { return ST_R8(ST_S + 0xfe); }
/* Metering mode (S+0x158 = U 0x70; Wi-Fi type 0x10 readback). Menu order 1,2,0 = Multi, Centre, Spot: LIKELY. */
static inline int st_metering_raw(void)  { return ST_R8(ST_S + 0x158); }
/* Photo style (S+0x161 = U 0x79). CERTAIN: 0 Std 1 Vivid 2 Natural 3 Mono 4 L.Mono 5 Scenery 6 Portrait 7 Custom. */
static inline int st_photo_style(void)   { return ST_R8(ST_S + 0x161); }
/* Picture quality code (S2+0x350): menu values 0,1,4,5,3; 3 = RAW only LIKELY (capacity check, map §2.2). */
static inline int st_quality_raw(void)   { return ST_R8(ST_S2 + 0x350); }
/* Picture size (S2+0x34e, u16, bit 15 masked by firmware) and aspect (S2+0x358: 0x100 4:3, 0x200 3:2,
 * 0x300 16:9, 0x400 1:1 LIKELY). */
static inline int st_picsize_raw(void)   { return ST_R16(ST_S2 + 0x34e) & 0x7fff; }
static inline int st_aspect_raw(void)    { return ST_R16(ST_S2 + 0x358); }
/* Movie recording quality index (U 0xef = S+0x1d7), LIKELY. */
static inline int st_movie_quality_raw(void) { return ST_R8(ST_S + 0x1d7); }
/* Burst rate (U 0x14 = S+0xfc), self-timer (U 0x78 = S+0x160): storage CERTAIN, codes unnamed. */
static inline int st_burst_rate_raw(void) { return ST_R8(ST_S + 0xfc); }
static inline int st_selftimer_raw(void)  { return ST_R8(ST_S + 0x160); }

/* ================================================================================================
 * 2. Status                                                                   map §2
 * ================================================================================================ */
/* Camera mode: 1 = recording (shooting) mode, CERTAIN (0x2b04c8 returns 6 if [+0x28]!=0, else [+8]). */
static inline int st_cam_mode(void)      { return ST_R32(0x01d78cd0u) ? 6 : (int)ST_R32(0x01d78cb0u); }
/* Movie recording in progress: S2+0x3d1 (normal movie) or S2+0x8f7 (4K-Photo/Post-Focus burst recording).
 * CERTAIN (set 1 by rec start 0x29470a, cleared by 0x294e06; same test as firmware 0x294b0e(0)). */
static inline int st_recording(void)     { return ST_R8(ST_S2 + 0x3d1) != 0 || ST_R8(ST_S2 + 0x8f7) != 0; }
/* Elapsed recording time, s32 seconds (S2+0x3c8; -1 right after start). CERTAIN storage, LIKELY units. */
static inline int st_rec_seconds(void)   { int s = ST_RS32(ST_S2 + 0x3c8); return s < 0 ? 0 : s; }
/* Remaining movie time, seconds (S2+0x3b4; firmware switches to S2+0x3c0 in some 4K-photo states,
 * see 0x222480). LIKELY (dump 1799 = 29:59). */
static inline int st_rec_remaining_s(void) { return ST_RS32(ST_S2 + 0x3b4); }
/* Remaining shots: S2+0x3ac, or S2+0x3bc when [0x1f607e9]==9 (exactly firmware 0x22279a). CERTAIN code,
 * dump 2413 (consistent with free space / RAW size). */
static inline int st_shots_left(void)    { return ST_RS32(ST_S2 + (ST_R8(0x1f607e9u) == 9 ? 0x3bc : 0x3ac)); }

/* SD card (single slot = index 0). CERTAIN code (0x2b4a0c / 0x2b4954 / 0x2b4ad0); dump: state 2, free
 * 0x5a350 clusters of 0x20000 bytes = 45 GiB. Cluster interpretation LIKELY. */
static inline int st_card_state_raw(void)  { return ST_R8(0x01d78682u); }          /* 0 = no card */
static inline int st_card_present(void)    { return st_card_state_raw() != 0; }
static inline int st_card_protected(void)  { return ST_R8(0x01d78681u) == 1; }
static inline int st_card_busy(void)       { return ST_R8(ST_S2 + 0x474) != 0; }   /* Wi-Fi sd_access, LIKELY */
static inline st_u32 st_card_free_clusters(void) { return ST_R32(0x01d78698u); }
static inline st_u32 st_card_cluster_bytes(void) { return ST_R32(0x01d786a0u); }
static inline st_u32 st_card_free_mb(void) {
    st_u32 c = st_card_free_clusters(), b = st_card_cluster_bytes() >> 10;   /* KiB per cluster */
    if (c == 0xffffffffu) return 0;
    return (st_u32)(((st_u64)c * b) >> 10);                                  /* 64-bit multiply only */
}

/* Battery. UI copy of the battery state code (0x1d7866c, written by UI handler 0x2d2498 from the task-14
 * message). CERTAIN storage; mapping CERTAIN from the Wi-Fi getstate encoder (postboot5 0x13dd3b2):
 * 1 -> 3 bars, 2 -> 2, 3 -> 1, 4/5/6 -> 0 (5/6 start the shut-down sequence), 0/7 -> unknown. */
static inline int st_battery_code_raw(void) { return ST_R8(0x01d7866cu); }
static inline int st_battery_bars(void) {
    switch (st_battery_code_raw()) { case 1: return 3; case 2: return 2; case 3: return 1;
                                     case 4: case 5: case 6: return 0; default: return -1; }
}
/* Battery voltage, u16 in 10 mV units (task-14 struct 0x1d76ba4+0x16; copied to U 0x40a00). LIKELY
 * (dump 781 = 7.81 V; EEPROM thresholds 0x25b/0x294/0x2aa). */
static inline int st_battery_10mv(void)  { return ST_R16(0x01d76ba4u + 0x16); }

/* Temperatures in kelvin (task-14 ADC monitor, 3-sample averages). LIKELY (dump 297 K / 309 K). */
static inline int st_temp_a_kelvin(void) { return ST_R16(0x00040a26u); }   /* read by battery code */
static inline int st_temp_b_kelvin(void) { return ST_R16(0x00040a22u); }   /* read by camera control */

/* Lens attached (0x293ff4: [0x1d78bf4]==1). CERTAIN code, dump 1. Focal range mm from the lens block. */
static inline int st_lens_attached(void) { return ST_R8(0x01d78bf4u) == 1; }
static inline int st_lens_wide_mm(void)  { st_u32 p = ST_R32(0x01fc8dd4u); return p ? ST_R16(p + 0x30) : 0; }
static inline int st_lens_tele_mm(void)  { st_u32 p = ST_R32(0x01fc8dd4u); return p ? ST_R16(p + 0x32) : 0; }
static inline const char *st_lens_name(void) { st_u32 p = ST_R32(0x01fc8dd4u); return p ? (const char *)(p + 0x0a) : ""; }
/* Focus motor position (0..~5674 for the 25/1.7; not a distance). CERTAIN position, no metres. */
static inline int st_focus_pos(void)     { return ST_RS16(0x0206e264u + 0x4ca); }

/* Date/time: live struct 0x1d783d8 {u16 year; u8 mon, day, hour, min, sec; ...}. Firmware copies it with
 * IRQs masked (0x2b7ec8). CERTAIN copy routine, LIKELY layout (dump 2026-11-18 19:36:58). */
typedef struct { st_u16 year; st_u8 mon, day, hour, min, sec, pad; st_u16 w8, w10; } st_rtc_t;
static inline void st_rtc_get(st_rtc_t *t) { ((void (*)(void *))(0x2b7ec8u | 1))(t); }  /* any task */

/* Display output (0x288b08). LIKELY: LVF active / HDMI connected. */
static inline int st_evf_active(void)    { return ST_R8(ST_S2 + 0x24) != 0; }
static inline int st_hdmi_active(void)   { return ST_R8(ST_S2 + 0x2c) != 0; }

/* ================================================================================================
 * 3. Firmware UI state                                                        map §3
 * ================================================================================================ */
static inline int st_ui_app(void)        { return (int)ST_R32(0x01d6dbd4u); }   /* 1 = shooting screen, CERTAIN */
static inline int st_ui_screen(void)     { return ST_R16(0x01d6dba0u); }        /* 0x1001 = rec live view, LIKELY */
static inline int st_menu_level(void)    { return ST_R8(0x01f5fd8au); }         /* 0 when no menu, CERTAIN storage */
/* True when the firmware shows its plain shooting screen (no menu / Q.MENU / playback / popup app). LIKELY. */
static inline int st_fw_plain_liveview(void) {
    return st_cam_mode() == 1 && st_ui_app() == 1 && st_ui_screen() == 0x1001 && st_menu_level() == 0;
}
/* The DISP display mode variable was NOT found (UNRESOLVED) - no accessor. */

/* ================================================================================================
 * 4. Touch panel                                                              map §4
 * Record produced by task 14 every poll (0x3700f6 into 0x01fc3bcc), sent to the UI as msg 0xd240f.
 * Coordinates 0..639 x 0..479 (panel space; LCD 720x480 => x_lcd = x*9/8). CERTAIN layout.
 * ================================================================================================ */
typedef struct {
    st_u16 x, y;      /* point 1, 640x480 space                                  */
    st_u16 xn, yn;    /* point 1 scaled 0..4095                                  */
    st_u16 st;        /* 0 none, 1 press, 3 held/moving, 2 release (last x/y)    */
    st_u16 x2, y2, x2n, y2n, st2;   /* point 2 (two-finger)                     */
    st_u16 gest;      /* raw gesture byte                                        */
} st_touch_t;
#define ST_TOUCH_REC ((volatile const st_touch_t *)0x01fc3bccu)
static inline int st_touch(int *x, int *y) {             /* returns st of point 1; polled copy */
    volatile const st_touch_t *t = ST_TOUCH_REC;
    int s = t->st; *x = t->x; *y = t->y; return s;
}
static inline int st_touch_lcd_x(int x)  { return x + (x >> 3); }   /* *9/8 without division */

/* ================================================================================================
 * 5. Dials (raw key-scan struct, valid right after 0x164f82 returns, i.e. inside the 0x1651da hook)
 * ================================================================================================ */
static inline int st_dial_a_delta(void)  { return ST_RS16(ST_KS + 0x26); }   /* encoder-ISR dial, CERTAIN */
static inline int st_dial_b_delta(void)  { return ST_RS16(ST_KS + 0x2a); }   /* second counter, CERTAIN field */
/* Swallow both dials for this scan (call in the key-scan hook after the original 0x164f82). CERTAIN that
 * the event builder 0x1648fc derives the dial bits from these two fields only. */
static inline void st_dial_swallow(void) { *(volatile st_s16 *)(ST_KS + 0x26) = 0; *(volatile st_s16 *)(ST_KS + 0x2a) = 0; }

/* ================================================================================================
 * 6. String helpers (no libc, no floats, no division)
 * ================================================================================================ */
static inline st_u32 st_udiv10(st_u32 x) { return (st_u32)(((st_u64)x * 0xCCCCCCCDu) >> 35); }
static inline char *st_putu(char *p, st_u32 v) {         /* decimal, returns end, no terminator */
    char b[10]; int n = 0;
    do { st_u32 q = st_udiv10(v); b[n++] = (char)('0' + (v - q * 10)); v = q; } while (v);
    while (n) *p++ = b[--n];
    return p;
}
static inline char *st_put_tenths(char *p, st_u32 t) {   /* t/10 as "a" or "a.b" (".0" dropped) */
    st_u32 q = st_udiv10(t), r = t - q * 10;
    p = st_putu(p, q);
    if (r) { *p++ = '.'; *p++ = (char)('0' + r); }
    return p;
}

/* Firmware Tv display table (copied from program 0x467058, 77 entries, index = round(Tv*3/256) + 33).
 * Entry: bit31 set = exposure in seconds (low 16+ bits = seconds x 10); bit30 also set = long (>= 240 s);
 * bit31 clear = fraction, low bits = denominator x 10 (13 -> "1/1.3", 1250 -> "1/125"). CERTAIN (data). */
static const st_u32 st_tv_tab[77] = {
    0xc0004650u, 0xc0003840u, 0xc0002ee0u, 0xc0002328u, 0xc0001c20u, 0xc0001770u, 0xc00012c0u, 0xc0000e10u,
    0xc0000bb8u, 0xc0000960u, 0x800007d0u, 0x800005dcu, 0x800004b0u, 0x80000384u, 0x800002eeu, 0x80000258u,
    0x800001f4u, 0x80000190u, 0x8000012cu, 0x800000fau, 0x800000c8u, 0x80000096u, 0x80000082u, 0x80000064u,
    0x80000050u, 0x8000003cu, 0x80000032u, 0x80000028u, 0x80000020u, 0x80000019u, 0x80000014u, 0x80000010u,
    0x8000000du, 0x8000000au, 0x0000000du, 0x00000010u, 0x00000014u, 0x00000019u, 0x00000020u, 0x00000028u,
    0x00000032u, 0x0000003cu, 0x00000050u, 0x00000064u, 0x00000082u, 0x00000096u, 0x000000c8u, 0x000000fau,
    0x0000012cu, 0x00000190u, 0x000001f4u, 0x00000258u, 0x00000320u, 0x000003e8u, 0x000004e2u, 0x00000640u,
    0x000007d0u, 0x000009c4u, 0x00000c80u, 0x00000fa0u, 0x00001388u, 0x00001900u, 0x00001f40u, 0x00002710u,
    0x000032c8u, 0x00003e80u, 0x00004e20u, 0x000061a8u, 0x00007d00u, 0x00009c40u, 0x0000c350u, 0x0000fa00u,
    0x00013880u, 0x000186a0u, 0x0001fbd0u, 0x00027100u, 0x00030d40u
};
/* round(n/256) for signed n, ties away from zero, using shifts only */
static inline int st_round256(int n) { return n >= 0 ? (n + 128) >> 8 : -((-n + 128) >> 8); }

/* Shutter: "1/125", "1/1.3", "2.5\"", "60\"", "B". buf >= 12 bytes. Returns length. */
static inline int st_fmt_shutter(char *buf, int tv) {
    char *p = buf;
    if (tv == 0x4000) { *p++ = 'B'; *p = 0; return 1; }
    int i = st_round256(tv * 3) + 33;
    if (i < 0) i = 0; else if (i > 76) i = 76;
    st_u32 e = st_tv_tab[i], v = e & 0x3fffffffu;
    if (e & 0x80000000u) { p = st_put_tenths(p, v >= 100 ? v - (v - st_udiv10(v) * 10) : v); *p++ = '"'; }
    else { *p++ = '1'; *p++ = '/'; p = st_put_tenths(p, v); }
    *p = 0; return (int)(p - buf);
}

/* Aperture: "F5.6", "F1.7", "F11". Nominal 1/3-stop numbers when Av is within 8/256 EV of a third stop,
 * otherwise computed F = 2^(Av/512) to 0.1 (F >= 10 shown as integer). buf >= 8. */
static const st_u16 st_f_nom10[31] = { 10,11,12,14,16,18,20,22,25,28,32,35,40,45,50,56,63,71,80,90,
                                        100,110,130,140,160,180,200,220,250,290,320 };
static const st_u16 st_f_frac[25] = { 10000,10293,10595,10905,11225,11554,11892,12241,12599,12968,13348,13740,
                                       14142,14557,14983,15422,15874,16339,16818,17311,17818,18340,18877,19431,20000 };
static inline int st_fmt_aperture(char *buf, int av) {
    char *p = buf; st_u32 f10;
    int k = st_round256(av * 3), d = av * 3 - k * 256;
    if (k >= 0 && k <= 30 && d >= -24 && d <= 24) f10 = st_f_nom10[k];
    else {
        int a = av < 0 ? 0 : av;                    /* below F1.0 clamp (rare) */
        st_u32 whole = (st_u32)a >> 9, r = (st_u32)a & 511;
        st_u32 fi = (r * 24 + 256) >> 9;            /* 0..24 */
        st_u32 x = (st_u32)st_f_frac[fi] << whole;  /* F x 10000, whole <= 6 for F <= 128 */
        f10 = st_udiv10(st_udiv10(st_udiv10(x + 500)));   /* (x+500)/1000 */
    }
    *p++ = 'F';
    if (f10 >= 100) { st_u32 q = st_udiv10(f10 + 5); p = st_putu(p, q); }
    else { st_u32 q = st_udiv10(f10); p = st_putu(p, q); *p++ = '.'; *p++ = (char)('0' + (f10 - q * 10)); }
    *p = 0; return (int)(p - buf);
}

/* ISO number -> "ISO 800" style digits only ("800"); "AUTO" for 0. buf >= 8. */
static inline int st_fmt_iso(char *buf, st_u32 iso) {
    char *p = buf;
    if (!iso) { *p++ = 'A'; *p++ = 'U'; *p++ = 'T'; *p++ = 'O'; }
    else p = st_putu(p, iso);
    *p = 0; return (int)(p - buf);
}
/* Sv x 256 (0 = ISO 100) -> nominal ISO via the firmware's own table (program 0x46718e, 39 entries,
 * index = round(Sv*3/256) + 10). CERTAIN (data, algorithm of 0x132264). */
static const st_u16 st_iso_tab[39] = { 10,12,16,20,25,32,40,50,64,80,100,125,160,200,250,320,400,500,640,800,1000,
    1250,1600,2000,2500,3200,4000,5000,6400,8000,10000,12800,16000,20000,25600,32000,40000,51200,64000 };
static inline st_u32 st_iso_from_sv256(int sv) {
    int i = st_round256(sv * 3) + 10;
    if (i < 0) i = 0; else if (i > 38) i = 38;
    return st_iso_tab[i];
}

/* Exposure compensation in thirds -> "+0.7", "-1.3", "0.0". buf >= 6. */
static inline int st_fmt_ev_thirds(char *buf, int thirds) {
    char *p = buf; int n = thirds;
    if (n > 0) *p++ = '+'; else if (n < 0) { *p++ = '-'; n = -n; }
    int w = 0; while (n >= 3) { n -= 3; w++; }
    p = st_putu(p, (st_u32)w); *p++ = '.'; *p++ = (char)(n == 0 ? '0' : n == 1 ? '3' : '7');
    *p = 0; return (int)(p - buf);
}

/* Seconds -> "MM:SS" or "H:MM:SS" (movie timer / remaining time). buf >= 9. */
static inline int st_fmt_hms(char *buf, int s) {
    char *p = buf; if (s < 0) s = 0;
    int h = 0, m = 0; while (s >= 3600) { s -= 3600; h++; } while (s >= 60) { s -= 60; m++; }
    if (h) { p = st_putu(p, (st_u32)h); *p++ = ':'; }
    *p++ = (char)('0' + (m >= 50 ? 5 : m >= 40 ? 4 : m >= 30 ? 3 : m >= 20 ? 2 : m >= 10 ? 1 : 0));
    *p++ = (char)('0' + (m - st_udiv10((st_u32)m) * 10)); *p++ = ':';
    *p++ = (char)('0' + st_udiv10((st_u32)s)); *p++ = (char)('0' + (s - st_udiv10((st_u32)s) * 10));
    *p = 0; return (int)(p - buf);
}

#endif /* GX80_STATE_H */
