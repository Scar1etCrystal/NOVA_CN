#pragma once

extern int level_cfg_size;   /* 0=Stock, 1=Compact, 2=Mini */
extern int level_cfg_nobg;   /* 0=Keep translucent backdrop (default), 1=Hide backdrop */

int level_apply(void);
void level_remove(void);
const char *level_status(void);
