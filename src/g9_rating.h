/* g9_rating.h -- feature 7: playback star rating 1..5 (G9 Playback item 0x220 "Rating", Fn ids 0x41..0x45).
 * Findings: tmp/nightG9F/sections/feature7.md.
 *
 * Mechanism (as on the G9, pb2 0x070536e0): the rating is stored as an XMP packet  <xmp:Rating>N</xmp:Rating>
 * in an APP1 "http://ns.adobe.com/xap/1.0/" segment of the JPEG (readable by Lightroom / Bridge / darktable /
 * digiKam / Windows). The GX80 writes no XMP, but its Exif APP1 is a fixed-size block whose tail after the
 * thumbnail is 0xFF fill (~14..17 KB on every sample). NOVA shortens the Exif APP1 to just past its last referenced
 * byte and turns the fill into an XMP APP1 segment of exactly the same total size: file length, scan data, APP2/MPF
 * and every Exif offset stay unchanged. Later changes overwrite the single rating digit in place.
 * RAW (.RW2): never modified; a sidecar  Pxxxyyyy.XMP  (Adobe convention) is written next to it on request.
 *
 * Self-contained: needs only plat.h; on the camera it calls the firmware file object API directly
 * (fs_open 0x31777c, fs_read 0x317888, fs_write 0x3178c6, fs_seek 0x317902, fs_close 0x31787a -- map/system-api.md
 * §4.2), which plat.h does not export.  Build with -DG9R_HOST for the PC test (the test supplies g9r_io_*).
 * Task context only (file semaphores). Never call while recording or from the image hook.
 */
#pragma once
#include "plat.h"

/* settings (NOVA.CFG, owned by the menu layer) */
typedef struct {
    u8 enable;        /* 0 off, 1 on: Fn ids 0x41..0x45 active                        labels: OFF / ON */
    u8 raw_sidecar;   /* 0 off, 1 write Pxxxyyyy.XMP next to an existing .RW2          labels: OFF / ON */
    u8 pad[2];
} g9rate_cfg;

#define G9R_FN_FIRST 0x41    /* G9 Fn ids: 0x41 = Rating*1 ... 0x45 = Rating*5 */
#define G9R_FN_LAST  0x45

/* return codes (besides G9P_ERR_* style negatives) */
#define G9R_OK          0
#define G9R_E_ARG     (-3)
#define G9R_E_IO      (-4)
#define G9R_E_FORMAT  (-10)  /* not a JPEG / no Exif APP1 / malformed TIFF (nothing written) */
#define G9R_E_NOSLOT  (-11)  /* no safe in-place slot (no 0xFF fill after the Exif data, or a foreign XMP without
                                a one-digit Rating) -- a full rewrite would be needed: refused */
#define G9R_E_WORK    (-12)  /* work buffer too small */
#define G9R_E_VERIFY  (-13)  /* re-read after writing did not show the new rating */
#define G9R_E_NOPATH  (-14)  /* current playback image unknown (see feature7.md, unresolved) */

#define G9R_WORK_MIN  0x10010u   /* work buffer: whole JPEG header up to SOS is parsed (GX80: 51 269 bytes) */

int  g9rate_init(void);                       /* 0 */
int  g9rate_apply(const g9rate_cfg *c);
void g9rate_remove(void);                     /* nothing patched */

/* rating of a JPEG: 0..5 (0 = no rating / unrated), <0 error. path as for p_fopen ("A:\\DCIM\\183_PANA\\P1830495.JPG") */
int  g9_rating_get(const char *path, u8 *work, u32 worklen);
/* set 0..5 (0 = clear). In place only; see header comment. */
int  g9_rating_set(const char *path, int stars, u8 *work, u32 worklen);
/* write/replace the XMP sidecar for a RAW file: rawpath "...\\P1830495.RW2" -> "...\\P1830495.XMP" */
int  g9_rating_sidecar(const char *rawpath, int stars);
/* DCF path builder: folder 100..999, file 1..9999, ext "JPG"/"RW2" -> "A:\\DCIM\\fffxxxxx\\Pfffnnnn.EXT".
 * The 5-char folder suffix (e.g. "_PANA") is passed in because it is not fixed by DCF. */
int  g9_rating_dcf_path(char *dst, u32 cap, int folder, const char *suffix5, int file, const char *ext);
/* Fn action (id 0x41..0x45): rates the LAST SHOT (NOVA runs only in recording mode; playback's current image is not
 * reachable). Refused (-2) while recording, outside the plain shooting screen, or < 4 s after a new file number. */
void g9rate_poll(void);                      /* call from NOVA's task (tracks the last-shot id for the settle gate) */
int  g9_rating_busy(void);                   /* 1 = refuse now */
int  g9_rating_fn(int id, int pressed, u8 *work, u32 worklen);

/* low-level I/O used by the module (camera: firmware fs_* in g9_rating.c; PC test: host shim) */
int  g9r_io_open_rw(const char *path);        /* open existing file read/write, 0 = ok */
int  g9r_io_seek(u32 off);                    /* absolute, 0 = ok */
int  g9r_io_write(const void *src, u32 len);  /* bytes written or <0 */
void g9r_io_close(void);
int  g9r_current_path(char *dst, u32 cap);    /* camera: JPEG of the LAST SHOT (see g9_rating.c); <0 = unknown */
u32  g9r_last_shot_id(void);                  /* folder<<16 | file of the last numbered file */
