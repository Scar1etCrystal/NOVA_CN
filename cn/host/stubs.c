/* cn/host/stubs.c -- the camera-only pieces of NOVA that the PC simulator does not link.
 * (fw.c owns the RAM layout, the g9_* modules talk to firmware addresses, expo.c needs the camera's video path.) */
volatile unsigned int nova_card_events;
int nova_fs_ok(void) { return 1; }
int c24_fix_extra;
int g9cs_current_crc(int with_slots, unsigned int *crc) { (void)with_slots; if (crc) *crc = 0; return -1; }
unsigned int g9cs_file_crc(int slot) { (void)slot; return 0; }
int g9cs_restore(int slot, int with_slots) { (void)slot; (void)with_slots; return -1; }
