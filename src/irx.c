#include <irx.h>
#include <loadcore.h>
#include <thbase.h>
#include "ppc_bin.h"
IRX_ID("ps1t1", 1, 0);
#define B(a) (*(volatile unsigned char *)(a))
#define W(a) (*(volatile unsigned int *)(a))
int _start(int argc, char **argv) // puts the PowerPC code in place and calls it once
{
	unsigned int i, r;
	if (!(W(0x1F801450) & 0x80000000)) return 5; // an older console: its IOP is a real one
	if (argc < 2) for (i = 0; i < sizeof(ppc_bin); i++) {
		B(0xA14000 + i) = ppc_bin[i];
		if (i % 100 == 0) DelayThread(1000);
	}
	if (argc < 2) for (i = 0; i < sizeof(ppc_bin); i++) if (B(0xA14000 + i) != ppc_bin[i]) return 9;
	W(0xABFBD8) = 0xA14000;
	r = W(0x1F8FFF60);
	if (r >> 28 == 5) return 0x40000001 | (r & 0xFFFFFFF) << 2; // not finished: the last sector read
	return r == 0xFEEDFACE ? 13 : r == 0xBAD00001 ? 17 : 21;
}
