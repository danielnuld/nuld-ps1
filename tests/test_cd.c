// the PS1's CD controller (cd.c) as the BIOS and a game talk to it, with an image behind it and no console
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cd.h"
static unsigned char img[4096][2352];
static unsigned img_len = 4096, now, line, calls, xas, cdda, secs, last_sec = ~0u;
static void irqline(int l) { line = l, calls++; }
static int sector(cd_u32 l, cd_u8 *b)
{
	if (l >= img_len) return 0;
	last_sec = l, secs++;
	memcpy(b, img[l], 2352);
	return 1;
}
static void xa(const cd_u8 *s) { xas++; (void)s; }
static void track(const cd_u8 *s) { cdda++; (void)s; }
static cd_u32 toc3[4];
static cd_host H;
static void tick(cd_u32 us) { now += us; cd_tick(now); }
static void send(int c, const unsigned char *p, int n)
{
	int i;
	cd_write(0, 0);
	for (i = 0; i < n; i++) cd_write(2, p[i]);
	cd_write(0, 0), cd_write(1, c);
}
static int pending(void) { return cd_state() >> 28 & 15; }
static void get(unsigned char *b, int n) { int i; for (i = 0; i < n; i++) b[i] = cd_read(1); }
static void ack(void) { cd_write(0, 1), cd_write(3, 0x47), tick(400); }
/* waits for the answer of an interrupt number, takes its bytes, and acknowledges it */
static void take(int number, unsigned char *b, int n)
{
	int i;
	for (i = 0; i < 500 && !pending(); i++) tick(100);
	if (pending() != number) fprintf(stderr, "take(%d): got %d after %d ticks, now %u\n", number, pending(), i, now);
	assert(pending() == number);
	if (b) get(b, n);
	ack();
}
int main(void)
{
	unsigned char b[16];
	int i;
	for (i = 0; i < 4096; i++) { int k; for (k = 0; k < 2352; k++) img[i][k] = (unsigned char)(i + k); }
	toc3[0] = 0, toc3[1] = 500, toc3[2] = 900;
	memset(&H, 0, sizeof(H));
	H.sector = sector, H.irq = irqline, H.xa = xa, H.sectors = 4096, H.cdda = track, H.toc = toc3, H.tracks = 3;
	cd_reset(&H);
	assert(!pending() && !calls && cd_live() == 0);

	/* Getstat: the drive says it is there and idle, and raises the line once enabled */
	send(0x01, 0, 0);
	tick(500), assert(!pending()); // not yet: the answer waits its time
	tick(600), assert(pending() == 3);
	get(b, 1), assert(b[0] == 0x02);
	cd_write(0, 1), cd_write(2, 0x1F); // enable all: the line is raised
	assert(calls >= 1 && line);
	cd_write(0, 1), cd_write(2, 0);
	ack(), assert(!pending());

	/* GetID: two answers, the second only after the first is taken */
	send(0x1A, 0, 0);
	take(3, b, 1), assert(b[0] == 0x02);
	take(2, b, 8), assert(b[0] == 2 && b[2] == 0x20 && !memcmp(b + 4, "SCEA", 4));

	/* Setloc then GetlocP: where the head was told to go, in the BCD the drive speaks */
	{ unsigned char p[3] = {0x00, 0x03, 0x00}; send(0x02, p, 3); }
	take(3, b, 1);
	send(0x11, 0, 0);
	take(3, b, 8);
	{ unsigned char want[8] = {1, 1, 0, 0, 0, 0, 2, 0}; assert(!memcmp(b, want, 8)); }

	/* ReadN: the sector comes off the card, an answer is raised, and the FIFO gives it in mode 2 form 1 */
	send(0x06, 0, 0);
	take(3, b, 1);
	assert(last_sec == 75 && secs == 1); // the head was already looking for it while the answer came
	take(1, b, 1);
	cd_write(0, 0), cd_write(3, 0x80);
	{
		static unsigned char out[2400]; int n = cd_dma(out, 2400);
		assert(n == 2340); // mode 0x20: the whole sector from byte 12
		for (i = 0; i < n; i++) assert(out[i] == img[75][12 + i]);
		assert(cd_dma(out, 4) == 0); // nothing more until the next sector
	}
	/* the next sector comes 13333 us after the last, and the head has moved on */
	tick(14000), assert(pending() == 1 && last_sec == 76), take(1, b, 1);

	/* Stop: the head goes idle and no more answers come for data */
	send(0x08, 0, 0);
	take(3, b, 1);
	take(2, b, 1);
	tick(60000), assert(!pending());

	/* a command with the wrong number of parameters is refused, and says why */
	{ unsigned char p[2] = {0x00, 0x02}; send(0x02, p, 2); }
	take(5, b, 2), assert(b[0] == 0x01 && b[1] == 0x20); // idle: motor off, so the status is 01 after the error bit
	/* a command that is not a command */
	send(0x3F, 0, 0);
	take(5, b, 2), assert(b[1] == 0x40);

	/* the lid: everything that reads is refused, and the drive says so once */
	send(0x08, 0, 0), take(3, b, 1), take(2, b, 1); // the head done, so nothing else is on its way
	cd_lid(1);
	assert(!cd_live());
	tick(1000);
	send(0x06, 0, 0);
	take(5, b, 2), assert(b[0] == 0x11 && b[1] == 0x80); // lid open: stat 10h, plus the error bit
	cd_lid(0), tick(1000);
	send(0x01, 0, 0);
	take(3, b, 1), assert(b[0] == 0x12); // still says the lid was open
	send(0x01, 0, 0);
	take(3, b, 1), assert(b[0] == 0x02); // and does not again

	/* the tracks: how many, and where each starts, in the image's own time */
	send(0x13, 0, 0);
	take(3, b, 3), assert(b[0] == 0x02 && b[1] == 1 && b[2] == 0x03);
	{ unsigned char p[1] = {0x02}; send(0x14, p, 1); }
	take(3, b, 4), assert(b[0] == 0x02 && b[1] == 0x00 && b[2] == 0x08 && b[3] == 0x50); // 650 frames: 0:08:50
	{ unsigned char p[1] = {0x09}; send(0x14, p, 1); }
	take(5, b, 2), assert(b[1] == 0x10); // there is no track 9

	/* Play an audio track: its sectors go to the sound, not to the FIFO, and Mute says so */
	{ unsigned char p[1] = {0x02}; send(0x03, p, 1); }
	take(3, b, 1);
	assert(cd_live());
	tick(200000);
	assert(cdda > 0 && xas == 0 && !pending());
	cd_write(0, 0), cd_write(3, 0x80), assert(cd_dma(b, 4) == 0); // audio never enters the data FIFO
	assert(!cd_muted());
	send(0x0B, 0, 0), take(3, b, 1), assert(cd_muted());
	send(0x0C, 0, 0), take(3, b, 1), assert(!cd_muted());
	send(0x0A, 0, 0), take(3, b, 1), take(2, b, 1);
	tick(50000), assert(!cd_live() && !pending()); // Init: quiet, as the BIOS expects

	/* an image that ends under the head: the drive reports a read error, not a hang */
	img_len = 76;
	{ unsigned char p[3] = {0x00, 0x03, 0x00}; send(0x02, p, 3); }
	take(3, b, 1);
	send(0x06, 0, 0);
	take(3, b, 1);
	take(1, b, 1); // the last sector there is
	take(5, b, 2), assert(b[0] == 0x06 && b[1] == 0x04); // the one after it cannot be read: the drive says so
	return puts("cd: bien"), 0;
}
