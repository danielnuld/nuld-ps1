#include "xa.h"
int xa_spu(const unsigned char *s, unsigned char *left, unsigned char *right)
{
	const unsigned char *g = s + 24;
	unsigned char *o[2] = {left, right};
	int c = s[19], n, u, i, st = c & 1;
	if (c & 0x32) return -1; // ponytail: 8-bit or unknown rates would need a real decoder
	for (n = 0; n < 18; n++, g += 128)
		for (u = 0; u < 8; u++) { // unit u: header at g[4 + u], samples in nibble u of each 4-byte row
			unsigned char *d = o[st & u];
			d[0] = g[4 + u] & 0x3F, d[1] = 0;
			for (i = 0; i < 14; i++) {
				unsigned char a = g[16 + i * 8 + u / 2], b = g[20 + i * 8 + u / 2];
				d[2 + i] = u & 1 ? a >> 4 | (b & 0xF0) : (a & 15) | (b & 15) << 4;
			}
			o[st & u] = d + 16;
		}
	return c;
}
