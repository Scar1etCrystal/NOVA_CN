#pragma once
#include "plat.h"

extern int shutsnd_cfg_on;
extern int shutsnd_cfg_slot;
extern int shutsnd_cfg_vol;

int         shutsnd_apply(void);
void        shutsnd_remove(void);
void        shutsnd_test_play(void);
const char *shutsnd_status(void);
const char *shutsnd_info(void);
