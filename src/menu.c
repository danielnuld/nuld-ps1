// The in-game menu's picture. The reader (ppc.c) reads the buttons and decides; this only shows what it says.
// PS1DRV uses the GS's first read circuit alone: the menu goes on the second, over the game dimmed by PMODE, and the game's picture is never touched.
#include <kernel.h>
#include <sifrpc.h>
#include <sifdma.h>
#include <iopcontrol.h>
#include <libcdvd.h>
#ifdef STEPS
#include <debug.h>
static int scr;
#define SAY(...) do { if (!scr) init_scr(), scr = 1; scr_printf(__VA_ARGS__); } while (0)
#else
#define SAY(...)
#endif
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include "gfx.h"
#include "rep.h"
#include "menu.h"
#define W(a) (*(vu32 *)(a))
#define GS(r) (*(vu64 *)(0x12000000 + (r)))
#define PW 256
#define PH (ROWS * 20 + 32)
#define FBP 0x1E8 // 8 KB pages: GS memory PS1DRV leaves alone (looked for in it with games running)
#define DIM 0x48 // how much of the game shows behind, of 0xFF
int menu_lang, menu_240; char menu_title[80];
static u16 px[PW * PH] __attribute__((aligned(64)));
extern const unsigned char font_atlas[];
static const char *const say[][3] = {
	{"Continuar", "Continue", "Continuar"},
	{"Cambiar disco", "Change disc", "Trocar disco"},
	{"Reiniciar consola", "Restart console", "Reiniciar console"},
	{"Apagar consola", "Power off", "Desligar console"},
	{"Cambiando disco...", "Changing disc...", "Trocando disco..."},
	{"Un momento...", "One moment...", "Um momento..."},
};
static u16 mix(u16 a, u16 b, int k) // a over b, k of 15
{
	int i, o = 0;
	for (i = 0; i < 15; i += 5) o |= (((a >> i & 31) * k + (b >> i & 31) * (15 - k)) / 15) << i;
	return o | 0x8000;
}
#define RGB(r, g, b) ((r) >> 3 | (g) >> 3 << 5 | (b) >> 3 << 10 | 0x8000)
static void box(int x, int y, int w, int h, u16 c) { int i, j; for (j = y; j < y + h; j++) for (i = x; i < x + w; i++) px[j * PW + i] = c; }
static int text(int x, int y, const char *s, u16 c, int max) // UI font. x where it ends
{
	extern const unsigned short font_extras[];
	int g, i, j;
	while (*s) {
		const gfx_glyph *q;
		if (!(*s & 0x80)) g = *s++ - 32;
		else { // of UTF-8, the two-byte letters the fonts have
			int c = (s[0] & 31) << 6 | (s[1] & 63);
			for (g = 0; g < GFX_GLYPHS - 95 && font_extras[g] != c; g++) {}
			g += 95, s += s[1] ? 2 : 1;
		}
		if (g < 0 || g >= GFX_GLYPHS) continue;
		q = &gfx_font_ui.g[g];
		if (x + q->adv > max) break;
		for (j = 0; j < q->h; j++) for (i = 0; i < q->w; i++) {
			int u = q->u + i, v = q->v + j, k = font_atlas[(v * 512 + u) / 2] >> (u & 1) * 4 & 15, X = x + q->xo + i, Y = y + q->yo + j;
			if (k && X >= 0 && X < PW && Y >= 0 && Y < PH) px[Y * PW + X] = mix(c, px[Y * PW + X], k);
		}
		x += q->adv;
	}
	return x;
}
static void draw(const u32 *m) // m: menu[] of rep.h
{
	const u16 bg = RGB(4, 6, 14), acid = RGB(200, 255, 40), white = RGB(240, 240, 240), gray = RGB(150, 155, 165);
	int discs = m[2] >> 16, y = 27, r;
	char b[24];
	box(0, 0, PW, PH, bg), box(0, 0, PW, 1, acid), box(0, PH - 1, PW, 1, acid), box(0, 0, 1, PH, acid), box(PW - 1, 0, 1, PH, acid);
	text(10, 4, menu_title, white, PW - 10), box(10, 23, PW - 20, 1, gray);
	if (m[0] > 1) { text(10, PH / 2 - 2, say[m[0] == 2 ? 4 : 5][menu_lang], acid, PW - 10); return; }
	for (r = 0; r < ROWS; r++) {
		int on = m[1] == (u32)r;
		if (r == 1 && discs < 2) continue;
		if (on) box(6, y, PW - 12, 19, RGB(30, 40, 20)), box(6, y, 3, 19, acid);
		text(16, y + 1, say[r][menu_lang], on ? acid : white, PW - 60);
		if (r == 1) snprintf(b, sizeof(b), "< %d / %d >", (int)(m[2] & 255) + 1, discs), text(PW - 76, y + 1, b, on ? acid : gray, PW - 8);
		y += 20;
	}
}
static int upload(void) // straight into the GIF, only when PS1DRV has nothing on its way there. 1 = done
{
	static u64 head[12] __attribute__((aligned(16)));
	int i, n = PW * PH * 2 / 16;
	const u128 *s;
	head[0] = 4 | 1ull << 60, head[1] = 0xE;
	head[2] = (u64)(FBP * 32) << 32 | (u64)(PW / 64) << 48 | 2ull << 56, head[3] = 0x50; // BITBLTBUF: CT16
	head[4] = 0, head[5] = 0x51, head[6] = PW | (u64)PH << 32, head[7] = 0x52, head[8] = 0, head[9] = 0x53;
	head[10] = n | 1 << 15 | 2ull << 58, head[11] = 0;
	DI();
	if (W(0x1000A000) & 0x100 || W(0x10009000) & 0x100 || W(0x10003020) & 0x1F000FE0 || W(0x10003C00) & 0x1F000003) { EI(); return 0; } // PS1DRV sends through VIF1: nothing of its may be halfway
	for (i = 0, s = (const u128 *)head; i < 6 + n; i++) {
		if (i == 6) s = (const u128 *)px;
		while ((W(0x10003020) >> 24 & 31) > 14) {}
		__asm__ volatile("lq $8,0(%0)\n sq $8,0(%1)\n sync.l" ::"r"(s++), "r"(0x10006000) : "$8", "memory"); // whole: the FIFO takes 128 bits at once
	}
	EI();
	return 1;
}
#ifdef FAKE
static void state(u32 *m) { static u32 n; n++; m[0] = n > 60 * FAKE && n < 60 * (FAKE + 20) ? 1 : 0, m[1] = n / 90 % 4, m[2] = 3 << 16 | (n / 200 % 3); }
#else
static void state(u32 *m)
{
	int i;
	DI(), ee_kmode_enter();
	for (i = 0; i < 4; i++) m[i] = __builtin_bswap32(W(0xBC000000 + REP_AT + offsetof(rep_t, menu) + i * 4));
	ee_kmode_exit(), EI();
}
#endif
#ifdef RESTART
static u32 ticks(void) { u32 t; __asm__ volatile("mfc0 %0,$9" : "=r"(t)); return t; }
static void bye(int off) // the other processor is leaving PS1 mode: wait for its PS2 start, then the console's own menu. Blue: waiting; red: it did not start
{
	static u8 inbox[256] __attribute__((aligned(64)));
	int i, up = 0;
#ifdef STEPS
	u32 seen[8] = {0};
#endif
	DI(), GS(0xE0) = 0x400000, GS(0) = 0xA5; // only the background colour
	ee_kmode_enter();
	W(0xB000F590) = W(0xB000F520) | 0x10000;
	for (i = 0; i < 10; i++) W(0xB0000000 + ((const u16 []){0x8000, 0x9000, 0xA000, 0xB000, 0xB400, 0xC000, 0xC400, 0xC800, 0xD000, 0xD400})[i]) = 0; // no DMA half way
	W(0xB000F590) = W(0xB000F520) & ~0x10000;
	W(0xB000F010) = W(0xB000F010); // PS1DRV's interrupts off
	W(0xB000F200) = (u32)inbox & 0x1FFFFFFF, W(0xB000F220) = 0x30000; // where the IOP says hello, and that it may
	W(0xB000F230) = W(0xB000F230); // forget what it had said
	__asm__ volatile("sync.l\n sync.p");
	for (i = 0; i < 1500 && !(up = W(0xB000F230) & 0x40000); i++) { // 15 s
		u32 t = ticks(); while (ticks() - t < 2949120);
#ifdef STEPS
		if (W(0xBC1F0000) - 0x4E554C44 < 8) for (int k = 0; k < 8; k++) seen[k] = W(0xBC1F0000 + k * 4);
#endif
	}
	ee_kmode_exit();
	if (!up) { GS(0xE0) = 0xFF; for (;;) {} }
	SifSetReg(0x80000002, 0), SifSetReg(0x80000000, 0); // nothing of the old conversation
	EI();
	SAY("NULD PS1: back to the PS2, step by step  (%s)\n\n drive %x %08x %x   %08x %x\n waited %d  sif %x\n\n", off ? "power off" : "restart", seen[0], seen[1], seen[2], seen[3], seen[4], i, W(0x1000F240));
	SAY(" 1 talk to the other processor\n"); SifInitRpc(0);
	SAY(" 2 start it again, the usual way\n"); while (!SifIopReset("", 0)); while (!SifIopSync()); SifInitRpc(0);
#ifndef STEPS
	if (off)
#endif
	{
		SAY(" 3 the drive's chip\n"); sceCdInit(SCECdINoD);
#ifdef STEPS
		sceCdCLOCK c = {0}; int ok = sceCdReadClock(&c), d = sceCdGetDiskType();
		SAY("   clock %d: %02x:%02x:%02x  disc %x\n\n PHOTO NOW. In 30 seconds: %s\n", ok, c.hour, c.minute, c.second, d, off ? "power off" : "the console's menu");
		for (i = 0; i < 3000; i++) { u32 t = ticks(); while (ticks() - t < 2949120); }
#endif
		if (off) { u32 st = 0; SAY(" 4 power off\n"); i = sceCdPowerOff(&st); SAY("   %d %x\n", i, st); for (i = 0; i < 300; i++) { u32 t = ticks(); while (ticks() - t < 2949120); } }
	}
	SAY(" 5 the console's menu\n"); SifExitRpc();
	LoadExecPS2("rom0:OSDSYS", 0, NULL); // also when the power stays on: better than a black screen
}
#endif
static int up;
void menu_over(void) { if (up) GS(0) = 0x10027 | DIM << 8; } // both circuits, the game at DIM and the menu at the rest
void menu_hook(void)
{
	static u32 last, was[4], ready; u32 m[4], t;
	menu_over();
	__asm__ volatile("mfc0 %0,$9" : "=r"(t));
	if (t - last < 4915200) return; // 60 times a second
	last = t, state(m);
#ifdef RESTART
	if (m[0] == 3 && m[3]) bye(m[3] == 3);
#endif
	if (!m[0] || m[0] > 3) { // closed, or no answer yet
		if (was[0]) GS(0) = 0x100A5 | (*(vu8 *)0x70001832 ? 0xFF00 : 0), was[0] = ready = up = 0; // what PS1DRV itself keeps there
		return;
	}
	if (!ready || memcmp(m, was, sizeof(was))) draw(m), ready = 0, memcpy(was, m, sizeof(was));
	if (!ready && !(ready = upload())) return;
	GS(0x90) = FBP | (PW / 64) << 9 | 2 << 15;
	GS(0xA0) = (u64)(572 + 256) | (u64)(menu_240 ? 25 + 60 : 2 * (25 + 60)) << 12 | 7ull << 23 | (u64)(PW * 8 - 1) << 32 | (u64)(menu_240 ? PH - 1 : PH * 2 - 1) << 44;
	up = 1, menu_over();
}
