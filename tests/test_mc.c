// talks to mc.c as a game does. With an argument: writes an empty card there
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mc.h"
static unsigned char o[160];
static int say(const unsigned char *t, int n) { int i, a = 1; mc_select(); for (i = 0; i < n && a; i++) a = mc_byte(t[i], o + i); return i; } // how many bytes until the card stops asking
static int wr(int f, const unsigned char *d, int spoil)
{
	unsigned char t[138] = {0x81, 'W', 0, 0, f >> 8, f}; int i;
	memcpy(t + 6, d, 128), t[134] = t[4] ^ t[5]; for (i = 0; i < 128; i++) t[134] ^= d[i];
	t[134] ^= spoil; assert(say(t, 138) == 138 && o[2] == 0x5A && o[3] == 0x5D && o[135] == 0x5C && o[136] == 0x5D); return o[137];
}
static int rd(int f, unsigned char *d)
{
	unsigned char t[140] = {0x81, 'R', 0, 0, f >> 8, f}, x; int i, n = say(t, 140);
	assert(o[6] == 0x5C && o[7] == 0x5D);
	if (n < 140) { assert(n == 10 && o[8] == 0xFF && o[9] == 0xFF); return 0; }
	for (x = o[8] ^ o[9], i = 0; i < 128; i++) x ^= o[10 + i];
	assert((o[8] << 8 | o[9]) == f && x == o[138]); memcpy(d, o + 10, 128); return o[139];
}
int main(int c, char **v)
{
	static unsigned char ref[131072], a[128], b[128]; unsigned dirty[8] = {0}; int i, k, f;
	mc_format();
	if (c > 1) { FILE *h = fopen(v[1], "wbx"); assert(h && fwrite(mc_data, 131072, 1, h) == 1 && !fclose(h)); return 0; }
	memcpy(ref, mc_data, 131072);
	assert(rd(0, a) == 'G' && a[0] == 'M' && a[1] == 'C' && a[127] == 0x0E && o[1] == 8);
	assert(rd(1, a) == 'G' && a[0] == 0xA0 && a[127] == 0xA0);
	for (i = 0; i < 20000; i++) {
		f = rand() % 1024;
		for (k = 0; k < 128; k++) a[k] = rand();
		if (rand() % 5 == 0) assert(wr(f, a, 1 + rand() % 255) == 'N');
		else assert(wr(f, a, 0) == 'G' && o[1] == (i ? o[1] : 8)), memcpy(ref + f * 128, a, 128), dirty[f / 128] |= 1u << (f / 4 & 31);
		if (rand() % 7 == 0) { unsigned char t[60] = {0x81, 'W', 0, 0, 0, f}; say(t, 6 + rand() % 50); } // let go halfway: nothing changes
		f = rand() % 1024; assert(rd(f, b) == 'G' && !memcmp(b, ref + f * 128, 128));
	}
	assert(!memcmp(ref, mc_data, 131072) && !memcmp(dirty, mc_dirty, 32));
	assert(!rd(0x400, b) && !rd(0xFFFF, b) && wr(0x400, a, 0) == 0xFF && !memcmp(ref, mc_data, 131072));
	{ unsigned char t[10] = {0x81, 'S'}; assert(say(t, 12) == 10 && o[9] == 0x80 && o[6] == 4); }
	{ unsigned char t[3] = {0x81, 'x'}; assert(say(t, 3) == 2); }
	return puts("memory card: bien"), 0;
}
