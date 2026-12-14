/* g9_folder.c -- feature 8: folder / file name settings, safe part only (pass nightG9F-SET). plat.h only, no patches. */
#include "g9ports.h"

#define DCF_STATE     0x03e213e0u   /* pb2 data: +0 u16 next file number, +2 u16 folder number, +0xc drive */
#define U_FOLDER      0x00040844u
#define U_FILE        0x00040846u
#define U_PERFOLDER   0x0004084au
#define EEP_PANA      0x00052f20u   /* "_PANA" (folder suffix) at +0, "PANA" (file prefix source) at +8 */
#define FW_NORESET    0x003b33d0u   /* Setup "No.Reset" action: firmware confirmation dialog (eveMENU class d) */
#define FW_NEXTNUM    0x00ed9086u   /* pb2 next-number logic (signature only) */
#define FW_SETFLAG    0x00ed9188u   /* U 0x4041c |= r0 (signature only) */

static const u8 sig_noreset[8] = { 0x2f,0x20,0x10,0xb5,0x80,0xf6,0x0d,0xff };   /* movs r0,#0x2f; push; bl 0x2341f2 */
static const u8 sig_setflag[8] = { 0xf1,0x49,0x30,0xb1,0xa1,0xf2,0x1c,0x42 };   /* ldr r1,=0x4041c; cbz; subw */
static int inited = -1;
static g9fo_cfg cfg;

static int same_mem(u32 a, const u8 *b, u32 n) { for (u32 i = 0; i < n; i++) if (p_peek8(a + i) != b[i]) return 0; return 1; }

int g9fo_init(void)
{
    if (!same_mem(FW_NORESET, sig_noreset, 8) || !same_mem(FW_SETFLAG, sig_setflag, 8)) return inited = G9P_ERR_VERSION;
    if (p_peek8(EEP_PANA) != '_' || p_peek8(EEP_PANA + 1) != 'P' || p_peek8(EEP_PANA + 8) != 'P') return inited = G9P_ERR_VERSION;
    return inited = 0;
}
int g9fo_apply(const g9fo_cfg *c) { if (!c || c->show_info > 1) return G9P_ERR_ARG; cfg = *c; return 0; }
void g9fo_remove(void) { }
int g9fo_show_info(void) { return cfg.show_info; }
int g9fo_get(g9fo_info *o)
{
    if (inited || !o) return G9P_ERR_VERSION;
    o->next_file = p_peek16(DCF_STATE); o->folder = p_peek16(DCF_STATE + 2);
    o->saved_folder = p_peek16(U_FOLDER); o->saved_file = p_peek16(U_FILE); o->per_folder = p_peek16(U_PERFOLDER);
    o->prefix = p_peek8(EEP_PANA + 8);
    o->valid = (o->folder >= 100 && o->folder <= 999 && o->next_file <= 9999) ? 1 : 0;
    return 0;
}
int g9fo_name(char *d)
{
    g9fo_info i;
    if (g9fo_get(&i) || !i.valid) return G9P_ERR_STATE;
    u32 f = i.folder, n = i.next_file;
    d[0] = (char)i.prefix;
    d[1] = (char)('0' + f / 100); d[2] = (char)('0' + f / 10 % 10); d[3] = (char)('0' + f % 10);
    d[4] = (char)('0' + n / 1000); d[5] = (char)('0' + n / 100 % 10); d[6] = (char)('0' + n / 10 % 10); d[7] = (char)('0' + n % 10);
    d[8] = '.'; d[9] = 'J'; d[10] = 'P'; d[11] = 'G'; d[12] = 0;
    return 0;
}
int g9fo_new_folder(void)
{
    if (inited) return G9P_ERR_VERSION;
    if (p_recording()) return G9P_ERR_STATE;
    return p_ui_call(FW_NORESET | 1u, 0, 0, 0, 0) < 0 ? G9P_ERR_STATE : 0;
}
