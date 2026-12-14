/* g9_folder.h -- feature 8: Folder / File Settings (G9 Setup item 0xf6) for the GX80 v1.2 (pass nightG9F-SET).
 * Findings: tmp/nightG9F/sections/feature8.md.  Shipped part = read-only folder / file-number display + "new folder"
 * through the firmware's own No.Reset screen.  NOT shipped (unsafe): custom 3-char file prefix, custom prefix letter,
 * selecting an arbitrary existing folder (see the section).
 * Names on the GX80: \DCIM\NNN_PANA\P NNN FFFF.ext  -- NNN = folder number (100..999), FFFF = file number 0001..9999
 * (limit U 0x4084a = 999 per folder), built by "%s\%.1s%03d%04d%s" with the folder number passed twice. */
#pragma once
#include "plat.h"

typedef struct {
    u8 show_info;     /* NOVA menu shows "Folder 183 / next P1830490" [OFF, ON] */
    u8 pad[3];
} g9fo_cfg;

typedef struct {
    u16 folder;       /* current folder number (RAM 0x03e213e2), 100..999 */
    u16 next_file;    /* next file number (RAM 0x03e213e0) */
    u16 saved_folder; /* U 0x40844 (persisted copy) */
    u16 saved_file;   /* U 0x40846 */
    u16 per_folder;   /* U 0x4084a files per folder (999) */
    u8  prefix;       /* first char of "PANA" in the EEPROM image (0x52f28) = 'P' */
    u8  valid;        /* 1 = values plausible */
} g9fo_info;

int  g9fo_init(void);                       /* verify v1.2 code signatures; 0 = usable */
int  g9fo_apply(const g9fo_cfg *c);
void g9fo_remove(void);                     /* nothing patched */
int  g9fo_show_info(void);                  /* cfg.show_info for the menu layer */
int  g9fo_get(g9fo_info *o);                /* 0 = ok */
int  g9fo_name(char *dst /* >= 13 */);      /* next still file name "P1830490.JPG"; 0 = ok */
int  g9fo_new_folder(void);                 /* opens the firmware's No.Reset confirmation (UI task); <0 = refused */
