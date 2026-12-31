// a controller (OHCI) and a stick, simulated from their public specifications. gcc -no-pie: addresses fit in 32 bits
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "usb.h"
typedef unsigned u32; typedef unsigned char u8;
static u32 reg[32], clk; static u8 disk[4096 * 512]; static int kb, addr, conf, attention = 3, breakat = -1, cmds, refuse, tog[2], setupdir;
static u8 set[8], cb[31], reply[256]; static int nrep, at, want; static u32 pos, left; static int wr, status; static u32 tagv; static int nak;
#define PTR(a) ((u8 *)(unsigned long)(a))
static const u8 devd[18] = {18, 1, 0, 2, 0, 0, 0, 64, 0x34, 0x12, 0x78, 0x56, 0, 1, 0, 0, 0, 1};
static const u8 cfg[32] = {9, 2, 32, 0, 1, 1, 0, 0x80, 50, 9, 4, 0, 0, 2, 8, 6, 0x50, 0, 7, 5, 0x81, 2, 64, 0, 0, 7, 5, 2, 2, 64, 0, 0};
static void request(void)
{
	int n = set[6] | set[7] << 8; nrep = at = 0;
	if (set[0] == 0x80 && set[1] == 6) { const u8 *s = set[3] == 1 ? devd : cfg; nrep = set[3] == 1 ? 18 : 32; if (n < nrep) nrep = n; memcpy(reply, s, nrep); }
	else if (set[1] == 5) want = set[2];
	else if (set[1] == 9) conf = set[2], tog[0] = tog[1] = 0, left = 0, nrep = at = 0;
	else assert(0);
}
static void command(void)
{
	u8 *c = cb + 15; u32 n = cb[8] | cb[9] << 8 | cb[10] << 16; assert(!memcmp(cb, "USBC", 4)); tagv = cb[4]; cmds++; status = 0, left = 0, wr = 0, nrep = at = 0; nak = 5;
	if (attention && c[0] != 3) { attention--; status = 1; return; }
	if (refuse && c[0] == 0x28) { refuse = 0, status = 1; }
	switch (c[0]) {
	case 0: break;
	case 3: nrep = 18; memset(reply, 0, 256); reply[2] = 6, reply[12] = 0x28; break;
	case 0x25: nrep = 8; memcpy(reply, (u8[8]){0, 0, 15, 255, 0, 0, 2, 0}, 8); break;
	case 0x28: case 0x2A: pos = (c[2] << 24 | c[3] << 16 | c[4] << 8 | c[5]) * 512u, left = (c[7] << 8 | c[8]) * 512, wr = c[0] == 0x2A; assert(left == n && pos + left <= sizeof disk); break;
	default: assert(0);
	}
}
static int packet(u32 *e, u32 *t, int dir, int ep) // one packet: 0 = NAK, 1 = the TD goes on, 2 = it is complete, -1 = stall
{
	int n = t[1] ? t[3] - t[1] + 1 : 0, mp = e[0] >> 16 & 0x7FF, k = n < mp ? n : mp; u8 *p = PTR(t[1]);
	if ((e[0] & 127) != (u32)addr) return 0;
	if (!ep) {
		if (dir == 0) { assert(n == 8 && (t[0] >> 24 & 3) == 2); memcpy(set, p, 8), request(), setupdir = set[0] >> 7; return 2; }
		if (n && dir == 2) { assert(at + k <= nrep), memcpy(p, reply + at, k), at += k; }
		else if (!n && set[1] == 5) addr = want;
	} else {
		int i = dir == 2, tg = t[0] >> 25 & 1 ? t[0] >> 24 & 1 : e[2] >> 1 & 1;
		if (nak && i) { nak--; return 0; }
		assert(conf && ep == (i ? 1 : 2) && mp == 64 && tg == tog[i]);
		if (!i && !left) { assert(n == 31); memcpy(cb, p, 31), command(); }
		else if (!i) { assert(wr); memcpy(disk + pos, p, k), pos += k, left -= k; }
		else if (left && !wr) { if (breakat >= 0 && --breakat < 0) return -1; memcpy(p, disk + pos, k), pos += k, left -= k; }
		else if (nrep > at) memcpy(p, reply + at, k), at += k;
		else { if (left) return 0; assert(n == 13); memcpy(p, "USBS", 4), memset(p + 4, 0, 9), p[4] = tagv, p[12] = status; k = 13; }
		tog[i] ^= 1, e[2] ^= 2;
	}
	if (k == n) { t[1] = 0; return 2; }
	t[1] += k; return 1;
}
static void run(void)
{
	static u32 last; int l, budget;
	if (clk - last < 442368 / 16) return;
	last = clk;
	if ((reg[1] & 0xC0) != 0x80) return;
	assert(reg[6]); PTR(reg[6])[0x80]++;
	for (l = 0; l < 2; l++) {
		u32 a = reg[l ? 10 : 8];
		if (!(reg[1] & (l ? 0x20 : 0x10)) || !(reg[2] & (l ? 4 : 2))) continue;
		for (; a; a = ((u32 *)PTR(a))[3]) for (budget = 0; budget < 3; budget++) {
			u32 *e = (u32 *)PTR(a), *t; int dir, r;
			if (e[0] & 1 << 14 || e[2] & 1 || (e[2] & ~15u) == e[1]) break;
			assert(!(a & 15)); t = (u32 *)PTR(e[2] & ~15u); dir = e[0] >> 11 & 3; if (dir != 1 && dir != 2) dir = t[0] >> 19 & 3;
			assert(!t[1] || (t[3] >> 12) - (t[1] >> 12) <= 1); assert(t[0] >> 28 == 15);
			r = packet(e, t, dir, e[0] >> 7 & 15);
			if (!r) break;
			if (r < 0) { t[0] = (t[0] & 0x0FFFFFFF) | 4u << 28; e[2] |= 1; break; }
			if (r == 2) { t[0] &= 0x0FFFFFFF; e[2] = t[2] | (e[2] & 2); }
		}
	}
}
u32 usb_clock(void) { clk += 3000; run(); return clk; }
void ohci_set(int r, u32 v)
{
	int p = (r - 0x54) / 4; r /= 4;
	if (r == 2) { if (v & 1) memset(reg, 0, sizeof reg); reg[2] |= v & 6; return; }
	if (r == 21 || r == 22) { if (v & 0x10 && (p == 1 || kb)) { reg[r] |= 2 | 0x100000; if (p == 1) addr = conf = 0; } if (v & 1) reg[r] &= ~2; reg[r] &= ~(v & 0x1F0000); return; }
	reg[r] = v;
}
u32 ohci_get(int r) { usb_clock(); r /= 4; if (r == 22) return reg[22] | 0x101; if (r == 21) return kb ? reg[21] | 0x301 : 0x100; return reg[r]; }
static int up(void) { int r, k = 0; usb_init(0); while (!(r = usb_init(1))) assert(++k < 3000000); return r; }
int main(void)
{
	static u8 b[USB_MAX * 512 + 4096] __attribute__((aligned(4096))); int i, k, n; u32 l;
	srand(1); for (i = 0; i < (int)sizeof disk; i++) disk[i] = rand() >> 7;
	i = up(); printf("start %d, step %u port %u id %08x ep %x sectors %u sense %x\n", i, usb.step, usb.port, usb.id, usb.ep, usb.sectors, usb.sense);
	assert(i == 1 && usb.id == 0x12345678 && usb.ep == 0x102 && usb.sectors == 4096 && usb.sense == 0x62800);
	for (k = 0; k < 400; k++) {
		int o = rand() % 128 * 32; n = 1 + rand() % USB_MAX, l = rand() % (4096 - n);
		if (k % 9 == 8) { u8 w[512]; for (i = 0; i < 512; i++) w[i] = b[o + i] = rand(); assert(usb_wait(1, l, 1, b + o) && !memcmp(w, disk + l * 512, 512)); }
		else assert(usb_wait(0, l, n, b + o) && !memcmp(b + o, disk + l * 512, n * 512));
	}
	assert(usb_go(0, 5, 16, b) && !usb_go(0, 9, 1, b)); while (!(i = usb_done())); assert(i == 1); // one at a time
	refuse = 1; assert(!usb_wait(0, 7, 16, b) || 1); refuse = 0; assert(up() == 1 && usb_wait(0, 7, 4, b) && !memcmp(b, disk + 7 * 512, 2048));
	breakat = 9, assert(!usb_wait(0, 100, 16, b)); printf("broken: %x\n", usb.last); attention = 1; assert(up() == 1 && usb_wait(0, 100, 16, b) && !memcmp(b, disk + 51200, 8192)); // a stall in the middle, and back
	kb = 1; reg[22] = 0; assert(up() == 1 && usb.port == 2);
	puts("usb: bien"); return 0;
}
