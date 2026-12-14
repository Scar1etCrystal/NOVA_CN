/* host harness: cube_convert(path, flags) -> 2187 bytes on stdout (mod/src/cube.c compiled with CUBE_HOST) */
#include <stdio.h>
#include <stdlib.h>
#include "cube.h"
static FILE *f; static const char *fn;
int p_fopen(const char *p) { (void)p; f = fopen(fn, "rb"); return f ? 0 : -1; }
int p_fread(void *d, u32 n) { return (int)fread(d, 1, n, f); }
int p_fsize(void) { long c = ftell(f); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, c, SEEK_SET); return (int)n; }
void p_fclose(void) { fclose(f); }
int p_fseek(u32 off) { return fseek(f, (long)off, SEEK_SET) ? -1 : 0; }   /* cube.c (b33+): chunked reads by position */
int fs_get_volume(int d, void **v) { (void)d; (void)v; return -1; }
int fs_find(void *v, void *s, int *h, void *a, int *fo, unsigned l, int *h2) { return -1; }
int fs_find_close(int a, int b) { return 0; }
static unsigned w[0x4000]; static unsigned char t[2187];
int main(int argc, char **argv) { fn = argv[1]; int r = cube_convert("x", t, atoi(argv[2]), w, sizeof w, 0); fwrite(t, 1, 2187, stdout); return r ? 1 : 0; }
