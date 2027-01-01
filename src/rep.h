#include "snd.h"
// what the PowerPC side reports: in its own RAM, which the EE sees at 1C000000h + this, in PS1 mode too. Big endian.
#define REP_AT 0xA7F000
#define REP_MAGIC 0x50533127
#define NLOG 40
#ifdef RESTART // ponytail: the way back to PS2 mode does not work on the console yet (the IOP does not start): left out of the menu until it does
#define ROWS 4
#else
#define ROWS 2 // continue, change disc
#endif
typedef unsigned int u32r;
typedef struct {
	u32r magic, resets, mode, sdinit, found, bytes, pieces, sector0; // sector0: 1 when the image starts as a PS1 disc does
	u32r ticks, cmds, irqs, sectors, dmas, late, opens, badcrc, sdfail, slowest;
	u32r log[NLOG]; // command << 24 and its parameters; the first 16, then the latest
	char name[32];
	u32r now; // the PowerPC's clock at the last tick
	u32r reads, lba, mark; // how far the search got: card reads begun, the last one's sector, 1 asked 2 answered 3 done
	u32r used, waits; // the PowerPC's clock spent in ticks; ticks that left the wires to a controller
	u32r cd, istat, imask, sr, epc; // cd_state(), the PS1's interrupts and where the last one found it
	u32r us, sec; // how long this has been running
	u32r xas; // XA sectors read
	snd_info snd;
	u32r save, saves, unsaved, talks, odd, mclong, mcodd[6], ports, port[12], nudged, stuckat, stuckp, stucks; // save: 1 = the game's memory card file is in use. Sectors written, writes that failed, conversations; those cut short (command, bytes, frame) and the longest in us
	u32r run[24], bad[24]; // every 10 seconds: cycles of the PS1 / 1000 (338688 = full speed) and sectors that came damaged
	u32r part[7]; // the PowerPC's clock / 16 spent on: the card, the sound, the drive and its sectors, handing data to the PS1; and of the card's: waiting for the SIO2, emptying it, the CRC
	u32r polls, polled; // reads of the drive's registers, and how many in the first 40 seconds
	u32r usb[20]; // USBPROBE: see usb_probe
	u32r menu[4]; // for the EE (menu.c): 0 closed, 1 open, 2 changing the disc, 3 restarting the console; the row; discs << 16 | the one in the drive << 8 | the one chosen; what the EE has to do: 2 restart, 3 power off
#ifdef WHERE
	u32r pcs[12], voice[24][2], ram[24], ch4[4]; // where the PS1 was at the last interrupts; each voice: start << 16 | level, where it repeats; the code around the last place
#endif
} rep_t;
