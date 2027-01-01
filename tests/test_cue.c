// reads .cue files the way a disc does: one file, so many tracks. No console, no card
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cue.h"
static const char *text; static unsigned len;
static int rd(unsigned i, unsigned char *b)
{
	if (i * 512 >= len) return 0;
	memset(b, 0, 512);
	unsigned n = len - i * 512; if (n > 512) n = 512;
	memcpy(b, text + i * 512, n);
	return 1;
}
static int parse(const char *t, unsigned sectors, unsigned *toc)
{
	text = t, len = strlen(t);
	return cue_tracks(rd, len, sectors, toc);
}
int main(void)
{
	unsigned toc[99];
	int n;
	/* the usual one: data then audio tracks, one file */
	n = parse("FILE \"Game.bin\" BINARY\r\n"
	          "  TRACK 01 MODE2/2352\r\n"
	          "    INDEX 01 00:00:00\r\n"
	          "  TRACK 02 AUDIO\r\n"
	          "    INDEX 01 12:34:56\r\n"
	          "  TRACK 03 AUDIO\r\n"
	          "    INDEX 00 20:00:00\r\n"
	          "    INDEX 01 20:02:00\r\n", 100000, toc);
	assert(n == 3 && toc[0] == 0 && toc[1] == (12 * 60 + 34) * 75 + 56 && toc[2] == (20 * 60 + 2) * 75);
	/* a disc with no audio: the toc is just the data track */
	{ unsigned t[99]; assert(parse("FILE \"G.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n", 100000, t) == 1 && t[0] == 0); }
	/* an audio track up to the end of the image: the last position must still be inside */
	{ unsigned t[99]; assert(parse("FILE \"G.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n TRACK 02 AUDIO\n  INDEX 01 1:00:00\n", (60 * 75) + 1, t) == 2 && t[1] == 4500); }
	/* what it will not do: a file per track, PREGAP, tracks out of order, an index outside the image */
	{ unsigned t[99]; assert(parse("FILE \"a.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n FILE \"b.bin\" BINARY\n TRACK 02 AUDIO\n  INDEX 01 01:00:00\n", 100000, t) == 1); }
	{ unsigned t[99]; assert(parse("FILE \"G.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n TRACK 02 AUDIO\n  PREGAP 00:02:00\n  INDEX 01 01:00:00\n", 100000, t) == 1); }
	{ unsigned t[99]; assert(parse("FILE \"G.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n TRACK 03 AUDIO\n  INDEX 01 01:00:00\n", 100000, t) == 1); }
	{ unsigned t[99]; assert(parse("FILE \"G.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n TRACK 02 AUDIO\n  INDEX 01 02:00:00\n TRACK 03 AUDIO\n  INDEX 01 01:00:00\n", 100000, t) == 1); }
	{ unsigned t[99]; assert(parse("FILE \"G.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n TRACK 02 AUDIO\n  INDEX 01 90:00:00\n", 100000, t) == 1); }
	/* a cue cut off in the middle of a line: it stops at the newline it finds, which is the end here */
	{ unsigned t[99]; assert(parse("FILE \"G.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n TRACK 02 AUDIO\n  INDEX 01 00:30:15", 100000, t) == 2 && t[1] == (30 * 75) + 15); }
	/* a file that is all letters: no track at all */
	{ unsigned t[99]; assert(parse("hello\n", 100000, t) == 1); }
	/* rd failing is not the same as a useless cue: the caller has to try again */
	{ text = "", len = 0; assert(cue_tracks(rd, 700, 100000, toc) == 0); }
	/* the cue is only read from its first 32 KB */
	{ static char big[40000]; unsigned t[99]; memset(big, ' ', sizeof(big));
	  const char *h = "FILE \"G.bin\" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n TRACK 02 AUDIO\n  INDEX 01 01:00:00\n";
	  memcpy(big, h, strlen(h)); text = big, len = sizeof(big);
	  assert(cue_tracks(rd, 40000, 100000, t) == 2 && t[1] == 4500); }
	return puts("cue: bien"), 0;
}
