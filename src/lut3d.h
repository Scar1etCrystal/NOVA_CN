/* lut3d.h - edit the GX80 (fw 1.2) IP register image from the hardware-push hook.
 * Pass nightLUT, 19 Nov 2026. See map/lut3d-and-sections.md.
 * Freestanding: no libc, no floats, no 64-bit division.
 *
 * All functions take the register image pointer returned by 0xf7024 (0x210c bytes, 4-byte aligned)
 * and must be called on EVERY push (the builder rewrites the image for each frame).
 */
#ifndef LUT3D_H
#define LUT3D_H

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;

/* ---- 3D LUT (section image+0x14e4, size 0xc20) ----
 * Table format of `lut`: 729 entries x 3 bytes {Y, Cb, Cr}, each 0..63 (6 bit; 63 = full scale,
 * chroma neutral = 32). Entry index = (iy*9 + icb)*9 + icr, where the lattice input of index n is
 * 8-bit code 32*n (n = 8 means 255) for Y and 128 + 32*(n-4) (clipped 0..255) for Cb/Cr.
 * Hardware lattice axes: a = Y, b = Cr, c = Cb (LIKELY, see .md); identity entry = {8*iy, 8*icb, 8*icr}
 * clipped to 63.
 */
#define LUT3D_SEC        0x14e4u
#define LUT3D_NODES      729u
#define LUT3D_PACKED_U16 (2u * LUT3D_NODES)     /* 1458 u16 = 2916 bytes = section +0x0c..+0xb70 */

/* Pack a 729x3 table into the hardware node order (u16 a, u16 bc per node). */
void lut3d_pack(u16 *packed /* LUT3D_PACKED_U16 */, const u8 *lut);

/* Write section 0x14e4 for custom mode 7 from an already packed table (fast: ~3 KB copy).
 * `serial` identifies the table content: change it whenever the table changes, keep it constant
 * otherwise (the firmware reloads the 729 nodes only when the 8-byte signature changes or the mode
 * changes). */
void lut3d_apply_packed(u8 *image, const u16 *packed, u32 serial);

/* Convenience: pack + apply in one call (729-node packing loop each call). */
void lut3d_install(u8 *image, const u8 *lut, u32 serial);

/* Override the flags byte after lut3d_install/apply (default 0x05 = what the firmware uses for mode 7 and
 * the identity modes). Control register value = b0 | b1<<1 | b0<<2 | b3<<3. ROM toning modes use 0x07
 * (absolute Y/Cb/Cr output, this is how Monochrome removes chroma), Creative-Control filters 0x0f
 * (bit3 = nodes are signed 6-bit DELTAS added to the input, LIKELY). Use 0x07 if 0x05 turns out to leave
 * chroma untouched on the camera (bit1 meaning unproven). */
void lut3d_set_flags(u8 *image, u8 flags);

/* Switch the 3D LUT off in this image (mode 0, flags 0) - what the builder does for Standard.
 * Not needed when the hook simply stops editing (the builder rewrites mode 0 each frame). */
void lut3d_disable(u8 *image);

/* ---- tone curve (sections 0x5c and 0x68) ----
 * rec = 42-byte gamma record (HIDDEN_FUNCTIONS.md section 14): bytes 0..13 = 28 width nibbles
 * (low nibble first), bytes 14..41 = 28 u8 increments. Written to both banks exactly as the
 * builder 0x161a7c does when both source records are equal. Enables (+0x60/+0x64) are left as built. */
void tone_install(u8 *image, const u8 *rec);

/* ---- chroma saturation (section 0x800): scales the 4 gains (128 = 1.0) by sat_percent/100,
 * clamped to 0..255 (the firmware's own clamp). 100 = unchanged, 0 = no chroma. */
void chroma_install(u8 *image, int sat_percent);

/* ---- white balance shift: scales gain index 0 (B), 1..2 (Gb/Gr), 3 (R) by percent/100
 * from the builder's untouched copy (+0x4c..+0x52) into +0x10, +0x2e and +0x44 (idempotent). */
void wb_scale(u8 *image, int r_percent, int b_percent);
void wb_scale3(u8 *image, int r_percent, int g_percent, int b_percent);

#endif
