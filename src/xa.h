// XA audio of a PS1 disc -> SPU ADPCM, without decoding: both keep 28 four-bit samples per block, with the same filters and shifts.
#define XA_BLOCKS 144 // SPU blocks (16 bytes each) in one sector: all on one side when mono, 72 and 72 when stereo
// s: a whole 2352-byte sector. Returns the coding byte (bit 0 stereo, bit 2 18900 Hz) or -1 for 8-bit audio, which no known game needs here.
int xa_spu(const unsigned char *s, unsigned char *left, unsigned char *right);
