/* boot.h -- NOVA start-up stages (fw.c nova_task, slim phase 2) and the start-up indicator (phase 3). */
#pragma once
#include "plat.h"
enum { NB_NONE, NB_ENTRY = 1, NB_WAIT = 2, NB_INIT = 3, NB_RUNNING = 4, NB_READY = 5, NB_SKIPPED = 8, NB_SAFE = 9,
       NB_WRONGFW = 10 };          /* port13: the camera runs another firmware than this build (fwid.h): inert, nothing installed */
int  nova_running(void);                 /* 1 = hooks installed, features live (stage RUNNING or READY) */
int  nova_boot_stage(void);
void boot_led(int stage);                /* start-up indicator: a stage was reached */
void boot_led_tick(u32 now);             /* called from NOVA's task loop */
void boot_progress(int step);            /* bring-up step 1..3 done (start-up chip dots, LED blinking) */
void nova_boot_stamp(int id);            /* b28: bring-up split timings into the trace (ids 0..9, fw.c) */
int  feat_boot_chip(int *kind, int *alpha);
void feat_boot_apply(void);              /* feat.c: settings from NOVA.CFG applied once at start-up (never in a skipped start) */
