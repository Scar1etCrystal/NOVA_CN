#pragma once
#include "plat.h"

extern int splash_cfg_on;
extern int splash_cfg_hold;

int         splash_apply(void);
void        splash_remove(void);
const char *splash_status(void);
const char *splash_info(void);
