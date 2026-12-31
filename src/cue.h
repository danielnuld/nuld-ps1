// the tracks of a disc whose image is one file, from the .cue next to it. toc: 99 places, the first sector of each track.
// rd: 512 bytes of the .cue; 0 = could not, or not yet. Returns how many tracks, 1 when the .cue is of no use, 0 = rd failed
int cue_tracks(int (*rd)(unsigned i, unsigned char *b), unsigned bytes, unsigned sectors, unsigned *toc);
