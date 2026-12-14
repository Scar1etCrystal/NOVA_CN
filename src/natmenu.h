/* natmenu: model of the GX80 v1.2 native settings menu + access to the camera's real settings (pass eveMENU).
 * Freestanding (plat.h only: p_peek*, p_poke*, p_call, p_ui_call, p_memcpy, p_recording). No libc, no float, no 64-bit division.
 * Item table generated from the firmware (natmenu_table.inc, see map/native-menu-model.md).
 *
 * Contexts: nm_get / nm_available / nm_value_* / nm_string are plain memory reads or pure firmware lookups -> any task.
 *           nm_set / nm_open_native / nm_action / nm_refresh / nm_close_native queue work for the camera's UI task
 *           (p_ui_call) and return a ticket (>0) or an NM_E_* error (<0). The change is visible to nm_get once the UI task
 *           has run the job (normally within ~30 ms). */
#pragma once
#include "plat.h"

enum { NM_K_LIST = 1, NM_K_SCREEN, NM_K_LISTSCREEN, NM_K_SPECIAL };           /* how the native row behaves on MENU/SET */
enum { NM_C_PLAIN = 1,  /* (a) value list, firmware level-2 handler writes the value (+mirror), no other side effects seen */
       NM_C_APPLY,      /* (b) value list, the same handler also runs the setter's side effects (sensor mode, AF area, ...) */
       NM_C_NATIVE,     /* (c) needs the native editor screen: nm_open_native() */
       NM_C_ACTION };   /* (d) action with its own native confirmation dialog: nm_action() */
enum { NM_G_NONE = 0, NM_G_FIELD, NM_G_MAP, NM_G_PB1 };                        /* how nm_get reads the current value */
enum { NM_PB1_REC = 0, NM_PB1_PLAY = 1, NM_PB1_SETUP = 2, NM_PB1_CUSTOM = 3, NM_PB1_MP = 7 };
enum { NM_P_REC = 1, NM_P_MP = 2, NM_P_CUSTOM = 4, NM_P_SETUP = 8, NM_P_PLAY = 16 };   /* nm_item.pages bits */
/* native row state byte (MenuRefreshStates 0x2152cc): 0 removed, 1 hidden, 2 greyed, 3 drawn, 4 enabled, 5 drawn/no cursor */
enum { NM_ST_REMOVED = 0, NM_ST_HIDDEN = 1, NM_ST_GREY = 2, NM_ST_SHOWN = 3, NM_ST_ENABLED = 4, NM_ST_NOCURSOR = 5 };
enum { NM_E_RANGE = -1, NM_E_CLASS = -2, NM_E_VALUE = -3, NM_E_UNAVAIL = -4, NM_E_BUSY = -5, NM_E_UI = -6, NM_E_ICON = -7,
       NM_E_SCREEN = -8 /* natm: nm_poll only: the commit opened a firmware screen -> treat as a hand-over */ };

/* natm (20 Nov 2026, map/natmenu-fix.md): every refusal / failure has a distinct reason code, shown as "(E<code>)" by the
 * S9 menu and logged with the firmware return value in the ring nm_diag (symbol in nova.sym, layout below). */
enum { NM_R_OK = 0,
       NM_R_RANGE = 10,      /* bad item index */
       NM_R_CLASS = 11,      /* not a value-list item (needs nm_open_native / nm_action) */
       NM_R_VALUE = 12,      /* value not in the item's list */
       NM_R_ROW = 13,        /* row state not selectable (extra = state byte: 0 removed 1 hidden 2 grey 5 no cursor) */
       NM_R_VSTATE = 14,     /* value state in the native sub-list not 4 (extra = state byte) */
       NM_R_REC = 15,        /* recording (p_recording) */
       NM_R_SIG = 16,        /* firmware signature mismatch (extra = signature index, fwret = word found) */
       NM_R_NOHOOK = 17,     /* UI-task hook not installable (p_ui_call -1: site 0xa355c is not "bl 0x2b903e") */
       NM_R_QFULL = 18,      /* UI-task queue full (p_ui_call -2: the UI task is not running queued jobs) */
       NM_R_TIMEOUT = 19,    /* the queued job did not run within 1.5 s (UI task blocked / hook not reached) */
       NM_R_NOTAKE = 20,     /* commit ran, value read back differs (extra = value read back, fwret = handler r0) */
       NM_R_SCREEN = 21,     /* commit / open changed the UI app (a firmware screen opened; extra = new app id) */
       NM_R_LIST = 22,       /* hand-over refused: plain value list (no firmware screen to open) */
       NM_R_NOSCREEN = 23,   /* hand-over: the firmware screen did not appear within 1.5 s (extra = app id seen) */
       NM_R_PAGE = 24,       /* item has no native page / handler */
       NM_R_HANDOVER = 25 }; /* a hand-over to a firmware screen is still active */
enum { NM_OP_INIT = 1, NM_OP_SET, NM_OP_OPEN, NM_OP_ACTION, NM_OP_REFRESH, NM_OP_CLOSE, NM_OP_JOBSET, NM_OP_JOBOPEN, NM_OP_POLL, NM_OP_UI };
#define NM_LOG_N 32
typedef struct { u32 t; u8 op, reason; u16 item; u16 value, app; u32 fwret; i32 extra; } nm_logent;   /* 20 bytes */
typedef struct { u32 magic;          /* 'NMDG' 0x47444d4e once anything was logged */
                 u32 n;              /* entries written so far; entry k is e[k % NM_LOG_N] */
                 u32 last_reason, sig_fail, jobs_run, refusals, ok_commits, pad;
                 nm_logent e[NM_LOG_N]; } nm_diag_t;
extern nm_diag_t nm_diag;
int  nm_last_reason(void);                  /* reason code of the last refusal / failure (NM_R_*) */
void nm_note(int op, int item, int value, int reason, u32 fwret, int extra);   /* add an entry (used by s9menu for E23) */
int  nm_value_opens_screen(int item, u16 value);   /* 1: committing this value opens a firmware screen (HDR SET, C1..C3 ...) */
/* commit progress of the last nm_set (call from NOVA's task, e.g. every menu tick):
 * 0 nothing pending / still running, 1 committed and read back, NM_E_SCREEN the commit opened a firmware screen (hand
 * over to it), NM_E_UI timeout / not taken (nm_last_reason() tells which); *item = the item concerned */
int  nm_poll(int *item);

typedef struct {
    u16 value;      /* stored code, as in the native sub-list */
    u16 label_sid;  /* firmware string id of the value label (an icon string: glyph-set-2 code(s)) */
    u16 glyph;      /* first glyph code of label_sid (what the native menu draws) */
    u16 help_sid;   /* firmware help string for this value, 0xffff = none */
    u16 raw;        /* NM_G_MAP: masked raw byte that means this value; 0xffff = unknown */
    const char *text;   /* English text of the glyph (S9 wording for pictograms); 0 = none */
} nm_value;

typedef struct {
    u16 id;         /* native item id (shared Rec/MP/Custom/Setup id space, or Playback space when play==1) */
    u8  kind, cls, pages, get_mode, play;
    u16 title_sid, help_sid;
    u8  pb1_kind;   /* argument of the firmware value getter pb1 0xa578e4 */
    u32 get_addr;   /* NM_G_FIELD / NM_G_MAP: byte in the program's settings mirror (0x1f601b0 + U offset) */
    u8  get_mask, get_shift;
    u16 val_first, val_count;
    u32 entry[2];   /* RAM address of the row in its native page table(s): state byte = entry + 2 */
    u32 sub[2];     /* native sub-list (value list with state bytes), 0 = none */
    u8  page_idx[2];/* menu page index (0 Rec, 9 MP, 1 Custom, 2 Setup, 3 Playback), 0xff = none */
    u32 native_fn;  /* informational: screen function the native row opens (nm_open_native runs the row's own handler) */
} nm_item;

typedef struct { u16 item; const char *name; u8 match; } nm_s9_row;          /* match 0 same, 1 similar, 2 GX80-only */
typedef struct { const char *name; u16 first, count; } nm_s9_subtab;            /* rows nm_s9_rows[first..] */
typedef struct { const char *name; u16 first, count; } nm_s9_tab;               /* subtabs nm_s9_subtabs[first..] */

extern const nm_item nm_items[];
extern const nm_s9_row nm_s9_rows[];
extern const nm_s9_subtab nm_s9_subtabs[];
extern const nm_s9_tab nm_s9_tabs[];
int nm_init(void);                          /* verify firmware v1.2 code/data signatures: 0 ok, -1 mismatch (all calls then refuse)
                                               natm: only immutable bytes (code words; page-table row id/type/sub, never the
                                               live state byte +2); re-evaluated while it fails, never cached as a failure */
int nm_item_count(void);
int nm_s9_tab_count(void);
int nm_find(u16 key);                       /* key = id | 0x8000 for the Playback space -> item index or -1 */
u16 nm_key(int item);

/* strings: firmware string table in the CURRENT camera language (UTF-16 in RAM -> UTF-8). Returns length or NM_E_*. */
int nm_string(u16 sid, char *buf, int max);
int nm_language(void);                      /* current UI language index (0 Japanese, 1 English, 5 Italian, ...) */
int nm_title(int item, char *buf, int max); /* firmware title of the item in the current language */
int nm_help(int item, char *buf, int max);

int nm_available(int item, int which_page); /* native state byte of row (which_page 0/1 = first/second page it is on) */
int nm_value_available(int item, u16 value);/* state byte of the value in the native sub-list (4 = selectable), -1 unknown */
int nm_get(int item);                       /* current value code or -1 */
const nm_value *nm_value_info(int item, u16 value);
const nm_value *nm_value_at(int item, int k);       /* k-th value of the item's list (0..val_count-1), 0 = none (added by eveS9UI) */
int nm_value_text(int item, u16 value, char *buf, int max);   /* English label text of a value (or "#glyph") */

int nm_set(int item, u16 value);            /* classes PLAIN/APPLY: queue the firmware's own level-2 commit; ticket or NM_E_* */
int nm_open_native(int item);               /* queue: run the row's native MENU/SET handler (opens the firmware screen) */
int nm_action(int item);                    /* same for actions (Format, Reset, ...): the firmware asks for confirmation */
int nm_refresh(void);                       /* queue MenuRefreshStates 0x2152cc (re-evaluate all availability rules) */
int nm_close_native(void);                  /* queue 0x3cf4e4: back to the recording screen + re-apply chain (menu-close path) */
int nm_native_app(void);                    /* current firmware UI app id (1 rec screen, 2 native menu, others = sub-screens) */

/* My Menu (S9 model): stored in NOVA's config */
#define NM_MY_MAX 23
typedef struct { u8 count, flags; u16 key[NM_MY_MAX]; } nm_mymenu;          /* flags bit0 = display from My Menu */
int nm_my_add(nm_mymenu *m, u16 key);       /* append; 0 ok, -1 full, -2 already present */
int nm_my_del(nm_mymenu *m, int pos);
void nm_my_clear(nm_mymenu *m);
int nm_my_move(nm_mymenu *m, int from, int to);
