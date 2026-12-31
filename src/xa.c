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
void pcm_spu(const unsigned char *s, unsigned char *left, unsigned char *right, int h[2][2])
{
	static const short F0[5] = {0, 60, 115, 98, 122}, F1[5] = {0, 0, -52, -55, -60};
	unsigned char *o[2] = {left, right}; int x[30], c, n, i, f, v, r, peak, best, bf, sh, p;
	for (n = 0; n < 21; n++, s += 112) for (c = 0; c < 2; c++, o[c - 1] += 16) {
		x[0] = h[c][1], x[1] = h[c][0];
		for (i = 0; i < 28; i++) v = s[i * 4 + c * 2] | s[i * 4 + c * 2 + 1] << 8, x[i + 2] = (v ^ 0x8000) - 0x8000;
		for (best = 0x7FFFFFFF, bf = f = 0; f < 5; f++) { // the filter that leaves the least to say
			for (peak = 0, i = 2; i < 30 && peak < best; i++) { r = x[i] - ((x[i - 1] * F0[f] + x[i - 2] * F1[f] + 32) >> 6); if (r < 0) r = -r; if (r > peak) peak = r; }
			if (peak < best) best = peak, bf = f;
		}
		for (sh = 12; sh && best > 7 << (12 - sh); sh--) {}
		o[c][0] = bf << 4 | sh, o[c][1] = 0;
		for (i = 0; i < 28; i++) {
			p = (h[c][0] * F0[bf] + h[c][1] * F1[bf] + 32) >> 6;
			r = (x[i + 2] - p + (1 << (12 - sh) >> 1)) >> (12 - sh); // against what will really sound, so that errors do not pile up
			r = r > 7 ? 7 : r < -8 ? -8 : r;
			v = p + r * (1 << (12 - sh)), v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
			h[c][1] = h[c][0], h[c][0] = v;
			if (i & 1) o[c][2 + i / 2] |= (r & 15) << 4; else o[c][2 + i / 2] = r & 15;
		}
	}
}
