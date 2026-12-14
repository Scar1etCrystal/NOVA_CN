#pragma once

extern int peak_cfg_sens;   /* 0=Off, 1=Boost +1, 2=Boost +2, 3=Ultra, 4=Fixed 8, 5=Fixed 4 */
extern int peak_cfg_noiso;  /* 0=Stock ISO raise, 1=Suppress ISO threshold raise */
extern int peak_cfg_color;  /* 0=Camera, 1=Cyan, 2=Magenta, 3=Neon red, 4=Lime, 5=Pure white, 6=Amber */

int  peaking_apply(void);
void peaking_remove(void);
const char *peaking_status(void);
const char *peaking_info(void);
