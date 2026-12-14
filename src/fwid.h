/* fwid.h -- which firmware is this camera running?  (port13, 21 Nov 2026)
 *
 * NOVA is built per firmware version (default v1.2; FW=13 ./build.sh -> v1.3, -DNOVA_FW=13). At start-up nova_entry
 * reads four program words that differ between v1.2 and v1.3 and refuses to install anything when the camera's firmware
 * is not the one this binary was built for (fw.c: NB_WRONGFW, inert task: PC mailbox only, no hook, no patch, no file,
 * no firmware call except the kernel calls below, which are byte-identical in both versions).
 *
 * The four sites are BL instructions in code that did not move between v1.2 and v1.3 (shift 0) whose callee moved, so
 * the encoded word differs: v1.2 and v1.3 are told apart by the same reads, and any other version (v1.0, v1.1, a future
 * one) matches neither -> inert. None of the sites is patched by NOVA or by the SD loader. Values checked against
 * decrypted_v12/ and decrypted_v13/ and against the v1.2 RAM dump (port13/fwreloc.py, map/port-v13-feasibility.md).
 *
 * THIS FILE IS VERSION-INDEPENDENT: port13/extract_addrs.py skips it, mkv13.py never rewrites it.
 * Also used by the card dispatcher (fwdisp.c), which needs the file API of both versions. */
#pragma once
#ifndef NOVA_FW
#define NOVA_FW 12
#endif
#define FWID_N 4
static const unsigned int FWID_ADDR[FWID_N] = { 0x000a0080u, 0x000ac160u, 0x000d0208u, 0x000e2204u };
static const unsigned int FWID_V12[FWID_N]  = { 0xfc36f0b4u, 0xf939f209u, 0xfafff0e8u, 0xfa12f17bu };   /* bl 0x1548f0 / 0x2b53d6 / 0x1b880a / 0x25d62c */
static const unsigned int FWID_V13[FWID_N]  = { 0xfc32f0b4u, 0xf98ff209u, 0xfb45f0e8u, 0xfa54f17bu };   /* bl 0x1548e8 / 0x2b5482 / 0x1b8896 / 0x25d6b0 */
/* 12, 13, or 0 (unknown firmware) */
static inline int fwid_detect(void)
{
    int m12 = 1, m13 = 1;
    for (int i = 0; i < FWID_N; i++) {
        unsigned int w = *(volatile const unsigned short *)FWID_ADDR[i] | ((unsigned int)*(volatile const unsigned short *)(FWID_ADDR[i] + 2) << 16);
        m12 &= w == FWID_V12[i]; m13 &= w == FWID_V13[i];
    }
    return m12 ? 12 : m13 ? 13 : 0;
}
/* file API per version (fwdisp.c only): fs_open, fs_read, fs_close  (v1.3 = v1.2 + 0xd4, hash-matched functions) */
static const unsigned int FWID_FS_V12[3] = { 0x0031777cu, 0x00317888u, 0x0031787au };
static const unsigned int FWID_FS_V13[3] = { 0x00317850u, 0x0031795cu, 0x0031794eu };
