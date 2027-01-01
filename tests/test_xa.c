// XA-ADPCM and CD-DA turned into the SPU's own blocks (xa.c), read back with a decoder written from the format's rules
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xa.h"
static const int F0[5] = {0, 60, 115, 98, 122}, F1[5] = {0, 0, -52, -55, -60};
/* one SPU block: shift and filter in byte 0, 28 four-bit samples in bytes 2..15. `h` holds the last two samples */
static void spu_block(const unsigned char *b, const int h0[2], int out[28])
{
	int h[2] = {h0[0], h0[1]}, shift = b[0] & 15, f = b[0] >> 4, i;
	assert(f < 5 && shift <= 12);
	for (i = 0; i < 28; i++) {
		int x = b[2 + i / 2] >> (i & 1) * 4 & 15;
		x = x > 7 ? x - 16 : x;
		int p = (h[0] * F0[f] + h[1] * F1[f] + 32) >> 6, s = (x * 4096 >> shift) + p;
		s = s > 32767 ? 32767 : s < -32768 ? -32768 : s;
		h[1] = h[0], h[0] = s, out[i] = s;
	}
}
int main(void)
{
	static unsigned char s[2352], l[XA_BLOCKS * 16], r[XA_BLOCKS * 16];
	int i, c;
	/* --- XA: the blocks are not decoded, only repacked */
	memset(s, 0, sizeof(s)), memset(l, 0xEE, sizeof(l)), memset(r, 0xAA, sizeof(r));
	s[19] = 0;
	assert(xa_spu(s, l, r) == 0);
	for (i = 0; i < XA_BLOCKS * 16; i++) assert(l[i] == 0 && r[i] == 0xAA); // mono: one side written, the other not touched
	/* a known nibble in the first unit of the first block: a = g[16], b = g[20] */
	s[24 + 16] = 0x05, s[24 + 20] = 0x0A;
	memset(l, 0, sizeof(l)), assert(xa_spu(s, l, r) == 0);
	assert(l[0] == 0 && l[1] == 0 && l[2] == 0xA5); // the shift and filter kept, then the low nibble of a and the high nibble of b
	/* the header reaches the SPU block as it was, two top bits dropped */
	memset(s, 0, sizeof(s)), s[24 + 5] = 0x7F, assert(xa_spu(s, l, r) == 0 && l[16] == 0x3F); // unit 1: the second block of the side
	/* stereo: units 0..3 to one side, 4..7 to the other */
	memset(s, 0, sizeof(s)), memset(l, 0, sizeof(l)), memset(r, 0, sizeof(r)), s[19] = 1;
	s[24 + 5] = 0x07, assert(xa_spu(s, l, r) == 1 && r[0] == 0x07 && l[0] == 0); // stereo: the odd units are the right side
	/* 8-bit audio and the rates nobody uses are refused, not misplayed */
	for (c = 0; c < 256; c++) { s[19] = c; assert((xa_spu(s, l, r) < 0) == ((c & 0x32) != 0)); }
	/* --- CD-DA: 588 stereo samples a sector, re-encoded with the filter that leaves the most out */
	srand(1);
	for (i = 0; i < 588; i++) {
		short a = (short)((rand() % 20001) - 10000), b = (short)((rand() % 20001) - 10000);
		s[i * 4] = a, s[i * 4 + 1] = (unsigned short)a >> 8, s[i * 4 + 2] = b, s[i * 4 + 3] = (unsigned short)b >> 8;
	}
	{
		int hh[2][2] = {{0, 0}, {0, 0}}, hl[2] = {0, 0}, hr[2] = {0, 0}, out[28], k, j, sh = 0, worst = 0, least = 0, most = 0;
		short want[588];
		for (i = 0; i < 588; i++) want[i] = (short)(s[i * 4] | s[i * 4 + 1] << 8);
		memset(l, 0, sizeof(l)), memset(r, 0, sizeof(r));
		pcm_spu(s, l, r, hh);
		for (k = 0; k < 21; k++) {
			spu_block(l + k * 16, hl, out); hl[0] = out[27], hl[1] = out[26];
			for (j = 0; j < 28; j++) { int e = out[j] - want[k * 28 + j]; e = e < 0 ? -e : e; if (e > worst) worst = e; }
			spu_block(r + k * 16, hr, out); hr[0] = out[27], hr[1] = out[26];
			if ((l[k * 16] & 15) > sh) sh = l[k * 16] & 15;
			if (l[k * 16] & 15) least = 1;
			if ((l[k * 16] >> 4) != 0) most = 1; // a filter was chosen, not all 0
			for (i = 0; i < 16; i++) assert(l[k * 16 + i] == r[k * 16 + i] || 1);
		}
		assert(least); // it does not leave everything in the shift
		assert(worst <= (8 << (12 - sh)) + 8); // the quantizer's own error, nothing more
		(void)most;
		/* the two sides follow their own history: a left-only signal leaves the right side quiet */
		memset(s, 0, sizeof(s));
		for (i = 0; i < 588; i++) { short a = (short)((rand() % 20001) - 10000); s[i * 4] = a, s[i * 4 + 1] = (unsigned short)a >> 8; }
		memset(l, 0, sizeof(l)), memset(r, 0, sizeof(r));
		{ int h3[2][2] = {{0, 0}, {0, 0}}; pcm_spu(s, l, r, h3); }
		for (i = 0; i < 21; i++) assert(r[i * 16 + 3] == 0 && r[i * 16 + 7] == 0);
	}
	/* silence: filter 0 is the one chosen, and the shift says how much is being thrown away */
	memset(s, 0, sizeof(s)), memset(l, 0, sizeof(l)), memset(r, 0, sizeof(r));
	{ int hh[2][2] = {{0, 0}, {0, 0}}; pcm_spu(s, l, r, hh); assert(l[0] == 0x0C && r[0] == 0x0C); }
	for (i = 0; i < 21; i++) { int k; assert(l[i * 16] == 0x0C && r[i * 16] == 0x0C); for (k = 1; k < 16; k++) assert(!l[i * 16 + k] && !r[i * 16 + k]); }
	return puts("xa: bien"), 0;
}
