// ps1.elf: NULD starts it with a PS1 game, and it becomes a PS1 that reads that game from the SD or the USB. NULD's curtain while it loads.
// argv: itself, "usb" or "mx4sio", "PS1/Game.bin" or "POPS/Game.VCD", then the language and the screen: "es", "en" or "pt", + "-crt" for a TV that takes 240p, then NULD's version, and the buttons that open the in-game menu, in hex as libpad numbers them
// Linked at 1800000h: show() stays in RAM under PS1DRV (1000000h packed, 200000h unpacked).
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <iopcontrol.h>
#include <iopheap.h>
#include <sbv_patches.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include "gfx.h"
#include "splash.h"
#include "menu.h"
#include "rep.h"
#include "irx_bin.h"
#define W(a) (*(vu32 *)(a))
static rep_t got; static int lang, crt; static char title[80];
static const char *const say[][3] = {
	{"PREPARANDO LA CONSOLA", "GETTING THE CONSOLE READY", "PREPARANDO O CONSOLE"},
	{"BUSCANDO EL JUEGO", "LOOKING FOR THE GAME", "PROCURANDO O JOGO"},
	{"LISTO", "READY", "PRONTO"},
	{"Esta consola no puede jugar así. Elige el emulador en las opciones del juego", "This console can't play this way. Choose the emulator in the game's options", "Este console não pode jogar assim. Escolha o emulador nas opções do jogo"},
	{"La SD o la USB no contesta. Revisa que esté bien puesta", "The SD card or USB drive doesn't answer. Check that it's plugged in", "O cartão SD ou USB não responde. Verifique se está bem encaixado"},
	{"No se encontró el juego", "The game wasn't found", "O jogo não foi encontrado"},
	{"El archivo está muy fragmentado. Cópialo otra vez a la SD o la USB", "The file is too fragmented. Copy it again to the SD card or USB drive", "O arquivo está muito fragmentado. Copie de novo para o cartão SD ou USB"},
	{"El archivo no es un disco de PS1 completo (.bin de 2352 bytes por sector, o .VCD)", "The file isn't a whole PS1 disc (.bin with 2352-byte sectors, or .VCD)", "O arquivo não é um disco de PS1 completo (.bin de 2352 bytes por setor, ou .VCD)"},
};
enum { S_WAIT, S_FIND, S_READY, S_OLD, S_CARD, S_NONE, S_PIECES, S_DISC };
static void msg(int k, int code)
{
	static char b[200];
	snprintf(b, sizeof(b), code ? "%s\n%s (%d)" : "%s\n%s", title, say[k][lang], code);
	splash_msg(b);
}
static void fail(int k, int code) // says why, and back to the console's own menu: with FMCB that is NULD again
{
	msg(k, code), sleep(10);
	splash_stop(), gfx_shutdown(), SifExitRpc();
	LoadExecPS2("rom0:OSDSYS", 0, NULL);
	for (;;);
}
static void fetch(void)
{
	int i;
	DI(), ee_kmode_enter();
	for (i = 0; i < (int)sizeof(got) / 4; i++) ((u32 *)&got)[i] = __builtin_bswap32(W(0xBC000000 + REP_AT + i * 4)); // the PowerPC is big endian
	ee_kmode_exit(), EI();
}
// PS1DRV shows each frame through 200AE8h; byte 85 of its argument is the mode: 0 interlaced, 1 interlaced with every line in both fields, 2 240p.
// HDMI adapters may lose the signal in 240p: 2 becomes 1, the same picture as 480i.
void show0(u8 *s);
void show(u8 *s) { u8 m = s[85]; if (m == 2 && !menu_240) s[85] = 1; show0(s); s[85] = m; menu_over(); }
__asm__(".set noreorder\n.globl show0\nshow0:\n addiu $sp,-176\n j 0x200AF0\n move $15,$4\n.set reorder\n");
__asm__(".set noreorder\n.globl tramp\ntramp:\n addiu $sp,-32\n sq $ra,16($sp)\n jal menu_hook\n nop\n lq $ra,16($sp)\n sq $16,0($sp)\n j 0x2078D4\n nop\n.set reorder\n"); // and into the wait it took the place of
void tramp(void);
void unpacked(void) // instead of PS1DRV's own jump into what it unpacked
{
	if (W(0x2078CC) == 0x27BDFFE0 && W(0x2078D0) == 0x7FB00000) W(0x2078CC) = 0x08000000 | (u32)tramp >> 2, W(0x2078D0) = 0; // PS1DRV's wait for the PS1: the in-game menu
	if (W(0x200AE8) == 0x27BDFF50 && W(0x200AF0) == 0x7FB300A0) {
		W(0x200AE8) = 0x08000000 | (u32)show >> 2, W(0x200AEC) = 0;
	}
	FlushCache(0), FlushCache(2);
	__asm__ volatile("j 0x200000\n nop");
}
static void ask(int usb, const char *file, int combo) // see `ask` in ppc.c
{
	int i;
	for (i = 0; i < (int)sizeof(irx_bin) - 192; i++) if (!memcmp(irx_bin + i, "NULD-PS1-ASK", 12)) {
		irx_bin[i + 12] = usb, irx_bin[i + 13] = combo >> 8, irx_bin[i + 14] = combo, irx_bin[i + 15] = combo >> 16, strncpy((char *)irx_bin + i + 16, file, 175);
		return;
	}
}
int main(int argc, char **argv)
{
	static char *arg[2] = {"cdrom0:\\PSX.EXE;1", "???"};
	const char *file = argc > 2 ? argv[2] : "", *o = argc > 3 ? argv[3] : "es", *p = strrchr(file, '/');
	t_ExecData e = {0};
	int id, ret = 0, r;
	lang = o[0] == 'e' && o[1] == 'n' ? 1 : o[0] == 'p' ? 2 : 0, crt = strstr(o, "crt") != NULL;
	snprintf(title, sizeof(title), "%s", p ? p + 1 : file);
	if ((p = strrchr(title, '.'))) title[p - title] = 0;
	if ((p = strstr(title, " (")) && p > title) title[p - title] = 0;
	ask(argc > 1 && !strcmp(argv[1], "usb"), file, argc > 5 ? strtol(argv[5], NULL, 16) : 0);
	menu_lang = lang, menu_240 = crt, strcpy(menu_title, title);
	SifInitRpc(0);
	if (argc > 4) splash_ver = argv[4];
	gfx_init(), gfx_crt(crt);
	splash_start(), msg(S_WAIT, 0);
	while (!SifIopReset("", 0));
	while (!SifIopSync());
	SifInitRpc(0), SifInitIopHeap(), SifLoadFileInit(), sbv_patch_enable_lmb();
#ifndef FAKE
	for (r = 0, ret = 13; r < 7 && ret == 13; r++) {
		if (r == 2) msg(S_FIND, 0);
		do id = SifExecModuleBuffer(irx_bin, sizeof(irx_bin), r ? 2 : 0, r ? "x" : NULL, &ret);
		while (id >= 0 && ret > 0 && ret & 0x40000000);
	}
	if (ret != 13 || id < 0) fail(S_OLD, ret);
	fetch();
	if (got.magic != REP_MAGIC || got.sdinit || got.sdfail) fail(S_CARD, got.sdinit);
	if (got.found) fail(got.found == 8 ? S_PIECES : got.found == 6 ? S_DISC : S_NONE, got.found);
	if (got.sector0 != 1) fail(S_DISC, 0);
#endif
	r = SifLoadElf("rom0:PS1DRV", &e);
	if (r || W(0x100021C) != 0x08080000) fail(S_OLD, 1); // not the PS1DRV this was written for
#ifndef PLAIN
	W(0x100021C) = 0x08000000 | (u32)unpacked >> 2;
#endif
	msg(S_READY, 0), usleep(500000);
	splash_stop(), gfx_shutdown();
	SifLoadFileExit(), SifExitRpc();
	FlushCache(0), FlushCache(2);
	ExecPS2((void *)e.epc, (void *)e.gp, 2, arg);
	return 0;
}
