#include "mc.h"
#ifdef __powerpc__ // see snd.c
#define BIG __attribute__((section(".big,\"aw\",@nobits#"), aligned(32)))
#else
#define BIG
#endif
unsigned char mc_data[131072] BIG; unsigned int mc_dirty[8];
static unsigned char cmd, sum, last, bad, fresh = 8, buf[128]; static int at, frame; // fresh: 8 until something is written, so the game knows the card is new to it
void mc_select(void) { at = 0; }
unsigned int mc_where(void) { return (unsigned int)cmd << 24 | (at & 255) << 16 | (frame & 0xFFFF); }
int mc_byte(unsigned char in, unsigned char *out)
{
	static const unsigned char id[8] = {0x5A, 0x5D, 0x5C, 0x5D, 4, 0, 0, 0x80};
	int n = at++, i;
	unsigned char prev = last;
	last = in, *out = 0xFF;
	if (!n) return 1;
	if (n == 1) { cmd = in, *out = fresh; return in == 'R' || in == 'W' || in == 'S'; }
	if (cmd == 'S') { if (n < 10) *out = id[n - 2]; return n < 9; }
	if (n < 4) { *out = id[n - 2]; return 1; }
	if (n == 4) { frame = in << 8, sum = in, *out = 0; return 1; }
	if (n == 5) { frame |= in, sum ^= in, bad = frame > 0x3FF, *out = prev; return 1; }
	if (cmd == 'R') {
		if (n < 8) { *out = id[n - 4]; return 1; } // 5C 5D
		if (n < 10) { *out = bad ? 0xFF : n == 8 ? frame >> 8 : frame; return n == 8 || !bad; }
		if (n < 138) { *out = mc_data[frame * 128 + n - 10], sum ^= *out; return 1; }
		if (n == 138) { *out = sum; return 1; }
		if (n == 139) *out = 'G';
		return 0;
	}
	if (n < 134) { *out = prev, buf[n - 6] = in, sum ^= in; return 1; }
	if (n == 134) { *out = prev; if (sum != in && !bad) bad = 2; return 1; }
	if (n < 137) { *out = id[n - 133]; return 1; } // 5C 5D
	if (n == 137) {
		*out = bad == 1 ? 0xFF : bad ? 'N' : 'G';
		if (bad) return 0;
		for (i = 0; i < 128; i++) mc_data[frame * 128 + i] = buf[i];
		mc_dirty[frame / 128] |= 1u << (frame / 4 & 31), fresh = 0;
	}
	return 0;
}
void mc_format(void) // as the PS1's own BIOS leaves an empty card
{
	int f, i;
	for (i = 0; i < 131072; i++) mc_data[i] = 0;
	for (f = 0; f < 64; f++) {
		unsigned char *p = mc_data + f * 128, x = 0;
		if (!f || f == 63) p[0] = 'M', p[1] = 'C';
		else if (f < 16) p[0] = 0xA0, p[8] = p[9] = 0xFF;
		else if (f < 36) p[0] = p[1] = p[2] = p[3] = p[8] = p[9] = 0xFF;
		else continue;
		for (i = 0; i < 127; i++) x ^= p[i];
		p[127] = x;
	}
}
