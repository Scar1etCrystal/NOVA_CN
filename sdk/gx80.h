/* GX80 firmware v1.2 entry points (program linked at 0x00020000). Thumb unless noted. */
#pragma once
typedef unsigned int u32; typedef unsigned short u16; typedef unsigned char u8;
typedef struct { u8 raw[0x20]; } fs_file;                       /* object filled by fs_open */
#define FW(ret, name, addr, ...) static ret (* const name)(__VA_ARGS__) = (ret (*)(__VA_ARGS__))((addr) | 1)
FW(int,  fs_open,  0x31777c, fs_file *f, const char *path, int mode, int access); /* read: (2,0)  write/create: (1,1); 0 = ok */
FW(int,  fs_read,  0x317888, fs_file *f, void *buf, u32 len);                      /* bytes read or 0x8000xxxx */
FW(int,  fs_write, 0x3178c6, fs_file *f, const void *buf, u32 len);
FW(int,  fs_close, 0x31787a, fs_file *f);
FW(void, os_sleep_ms, 0x2e53c, u32 ms);
FW(void, indicator_set, 0x243c2e, int id, int state);          /* ids 0 and 3 are the ones blinked by the boot updater */
typedef struct { u32 open_rc, bytes_read, ret, tries, user[4]; } loader_status;   /* lives at 0x3f100 */

/* ---- kernel (uITRON-style API on a ThreadX-like core), firmware v1.2 ---- */
typedef struct { u32 tskatr; u32 exinf; void (*task)(u32 exinf); u32 itskpri; u32 stksz; void *stk; } T_CTSK;
#define TA_ACT 2                                   /* start the task immediately */
FW(int,  acre_tsk, 0x2cc70, const T_CTSK *pk);     /* returns task id (>0) or negative error; pri 1..511, stksz >= 200, stk NULL = kernel allocates */
FW(int,  dly_tsk,  0x2e53c, u32 ticks);            /* same function as os_sleep_ms */
FW(u32,  sys_ticks, 0x325e8, void);                /* kernel tick counter */
FW(int,  get_pri,  0x2e680, int tskid, int *pri);  /* tskid 0 = self */
FW(int,  chg_pri,  0x2ce18, int tskid, int pri);
/* ---- caches (ARM-mode routines) ---- */
static void (* const dcache_clean)(void *addr, u32 len) = (void (*)(void *, u32))0x43413c;
static void (* const icache_invalidate_all)(void)       = (void (*)(void))0x434250;
/* interrupt lock (ARM-mode routines): irq_lock returns the previous state for irq_restore */
static u32  (* const irq_lock)(void)       = (u32 (*)(void))0x31ccc;
static void (* const irq_restore)(u32 st)  = (void (*)(u32))0x31d60;
