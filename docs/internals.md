# How ps1.elf works

Notes for whoever reads the code next: what runs where, what is hooked, and where the sharp edges are.
Everything here is in `src/` unless said otherwise. Addresses are the console's, as found in a ROM 2.20.

## The three pieces

```
NULD (EE) ──▶ ps1.elf (EE, linked at 0x01800000)
                 ├── loads rom0:PS1DRV and hooks three of its jumps
                 ├── SifExecModuleBuffer ──▶ ps1t1.irx (IOP)
                 │                              └── copies ppc.bin to 0xA14000, calls it once
                 └── ExecPS2(PS1DRV) ──▶ PS1 mode (the PS1's CPU is the PowerPC on these consoles)
```

- `ps1.elf` is linked at **0x01800000** on purpose: its entry and `show()` must live below 0x02000000,
  where PS1DRV still has its unpacked part in RAM (`0x1000000` packed, `0x200000` unpacked).
- `ps1t1.irx` refuses to run on a console whose IOP is a real one (`0x1F801450` bit 31 not set — i.e. not a Deckard),
  copies `ppc.bin` byte by byte to `0xA14000` (PPC RAM; read back to check), stores `0xA14000` in `0xABFBD8`
  and calls it. It reports the stage it stopped at through its return value.
- The PowerPC side (`ppc.c`) is one call (`start`) that runs the search in stages; `juego.c` calls it again
  and again until it answers `0xFEEDFACE`. The stage is kept in `.data` (not cleared) so the screen can show
  where it got stuck.
- When the image is found, `start()` **patches the firmware** and stays: `0xA04CA4` (the `bl` to `CoreReset`'s
  caller) becomes `ba after_reset`. The add-on then rides the normal reset path.

## Firmware hooks (PowerPC)

All installed in `after_reset()`, when `V(0xBE00A4)` says the console has just entered mode 1 (PS1):

| what | where | why |
|---|---|---|
| `MemMapHardware(0x1F801800, 16, cdr, cdw)` | CD controller | `cd.c` speaks the whole PS1 CD protocol |
| `MemMapHardware(0x1F801D60, 48, spur, spuw)` | SPU voices/regs | hide our two voices and the bits we use |
| `MemMapHardware(0x1F801040, 16, sior, siow)` | SIO (pad 1) | read buttons for the menu; lie while it is open |
| `DmacRegisterHandler(3, dma_start, dma_exec)` | DMA ch.3 | hand sectors to PS1 RAM, byte by byte, as DMA 6 does |
| `0xA04CA4` | CoreReset hook | this is where `after_reset` comes from |

`after_reset()` also:
- clears `0x1F801604` — the USB controller is still running from PS2 mode and writes its frame number
  to memory every ms;
- resets the card (`card()`), the drive (`cd_reset(&H)`), and the sound state;
- sends `0xA80000`, 0x80000 back to the PS1 (`SEND` = `0xA03044`) because `MemMapHardware` changed tables
  that CoreReset had just sent.

Guard: before patching, six words of firmware are compared (`0xA04CA4`, `0xA04FF4`, `0xA06D04`, `0xA080E8`,
`0xA0B12C`, `0xA0B0B8`). A different ROM is refused with `0xBAD00001` instead of crashing.

## Time

- `AddEvent(12000, tick, 0)` — 12000 PS1 cycles ≈ 354 µs. A tick does: the card's wires, `time()`, sound,
  the menu, then as many card steps as the PS1 has fallen behind (up to 8).
- The real clock is SPR 268 (442.4 MHz); `time()` accumulates microseconds into `R.us`/`us`. The PS1's own
  clock is **not** used for the disc: a PS1 running from its ROM counts a tenth of its cycles, and the drive
  does not wait for it. `R.us`, `part[]` and `R.run[]` are there to see all this from the EE.
- `cd_tick(us)` advances the drive controller.

## The card (SD on MX4SIO / a USB stick)

Two very different readers behind one interface (`one()` for single sectors, the ring for the rest):

- **SD (SIO2, slot 2), PIO**: `begin()`/`end()` move bytes through the FIFO (`0x1F808260/264`) with
  `eieio; sync` on every step. 256 bytes per transfer take ~85 µs; `fly` lets the PS1 run in between and
  whoever needs the wires finishes it first (`finish()`). Init at 400 kHz (`clock(0x78)`), then `clock(2)`.
  The card's own clock/registers are restored by `give()` so the PS1's driver never sees a change.
- **USB (OHCI, `0x1F801600`)**: ED/TD built by hand in `usb.c`, Bulk-Only Transport (CBW/CSW), up to
  `USB_MAX` (16 sectors, 8 KB) per transfer, straight into the ring. `usb_init`/`usb_go`/`usb_done` are a
  state machine; `ustep()` advances it once per tick. Failures re-init the controller after 1500 ticks.
- **Ring**: 128 sectors of 512 bytes (`NB`) in `.big`. `sector(lba)` re-assembles 2352 bytes and returns
  -1 when the ring does not have them yet; the CD controller then waits (and reports it in `R.late`).
- **Filesystem** (`exfat.c`): exFAT **and** FAT32, MBR/GPT/no table; honours the NoFatChain bit (contiguous
  files) and falls back to the FAT chain; 64 pieces at most; `.VCD` images have `base = 2048` sectors of
  header; the image must be 2352 bytes per sector and a whole number of them. Search is limited to `PS1/`
  (`.BIN`), with `.CUE` and `.MCD` looked up by the same name; names above ASCII become `?`.

## The CD controller (`cd.c`)

A complete PS1 CD-ROM command interpreter — Init, Setloc, Play, ReadN/ReadS, MotorOn, Stop, Pause, Getstat,
GetlocL, GetlocP, GetTN, GetTD, GetID, ReadTOC, Setfilter, Setmode, Mute/Demute — with the timing the BIOS
notices:

- answers queue in `q[8]`; each has its own interrupt number and delay;
- after an acknowledge, `quiet = now + 300`: an answer that came at once would be cleared together with
  the BIOS's own acknowledge;
- an interrupt not acknowledged is **raised again every 2 ms**: the PS1 can stand still during all of `quiet`;
- `GetID` answers `SCEA` regardless of the image (the licence sector is not read);
- the lid is virtual: `cd_lid(1)` refuses reads with 0x80, `cd_lid(0)` makes the next Getstat say `stat|0x10`
  once, which is what games look for when they ask for the other disc. The menu keeps it open for 2 s;
- sector timing: 13333 µs per sector (6667 with `mode & 0x80`), a rough seek curve of `20000 + d/3` µs;
- a sector that the card cannot produce is answered as `{stat, 4}` and the drive stops — not a hang.

## The memory card (`mc.c`)

Byte-level PS1 card conversation on slot 1: `81` select, `52` read, `57` write, 128-byte frames, XOR
checksum, 1023 frames, `fresh = 8` while the image is untouched (a new card for the game). The data lives in
`mc_data[131072]`; `mc_dirty[8]` is a bit per 512 bytes the game wrote.
- SD: every dirty 512-byte block is written back into the existing `.mcd` file (`put512`, CMD24/25), then
  CMD13 to check. USB: one transfer per dirty block (`usb_go(1, ...)`).
- A failed write sets the bit again and retries 500 ticks later (`R.unsaved`).
- If the `.mcd` is not exactly 128 KB, or it could not be read, `R.save` disables the card entirely: the
  game sees no card and no write happens. Writing is the only thing that ever touches the card.
- `mc_format()` builds the same empty card the PS1 BIOS leaves behind.
- Slot 2 is where the SD card is physically: `two` (bit 0x2000 of the control register) is swallowed so the
  game cannot talk to slot 2, and the SIO hooks leave the wires alone while slot 2 is selected (`held`,
  `busy`).

## Sound: XA and CD-DA re-encoded into the SPU (`snd.c`, `xa.c`)

The PS1's SPU clock, RAM and voices are all still real; the add-on only *uses* them.

- `xa_spu()` does not decode: XA-ADPCM blocks and SPU ADPCM blocks have the same 4-bit predictor format, so
  a block is repacked, header and all (shift/filter kept, top two header bits dropped).
- `pcm_spu()` re-encodes CD-DA: for each 28-sample block it picks the filter that leaves the least, chooses
  a shift, and quantizes with the round-off folded back into the prediction.
- `snd_tick()` writes 64-byte blocks into a ring in **SPU RAM** at `BASE 0x6AE00` (0x2400 bytes per side,
  ~0.4 s), played by voices **22 and 23** as looping 28-byte blocks, with pitch 0xDB7 (37.8 kHz), 0x6DB
  (22 kHz) or 0x1000 (CD-DA). It keeps ~0.27 s ahead (`AHEAD`) and refills when the chip has played a block.
- Every block written is **read back** through DMA channel 4 and compared (`same()`); damaged blocks are sent
  again, and after repeated failures `snd.blind` stops looking. The game's bytes at those places are saved
  (`keep/ours`) and restored when the music ends (`mend`), 3 pieces per tick.
- The game's own voices are left alone except when their samples land inside our ring: `hush()` disables
  them (`KON`/`KOFF`) so they cannot play forever; their release value is put back afterwards.
- `spur`/`spuw` hide the two voices: reads of their registers return 0, writes are dropped while `snd_on()`.
- Reading the chip's `ENDX` on the first pass calibrates the sample rate (`sample`, 10031 to start).
- What it will not do: 8-bit XA or rates outside the ones the tables know (`c & 0x32` is refused), and the
  loudness bytes of a CD-DA frame stay at 0.

## The in-game menu (`menu.c` on the EE, `keys()`/`pad()` on the PowerPC)

- The PPC watches the game's **own** polls of controller 1 (`siow` counts bytes, `pad()` sees the buttons)
  and compares them with the combo (default L1+L2+R1+R2+START+SELECT, or what NULD passes in `ask.pad`).
  While the menu is open, the replies say nothing is pressed and the sticks are centred.
- The chosen row, the disc and what the EE has to do are in `rep_t.menu[]` (see below).
- The EE draws into the GS's **second** read circuit over the dimmed game (PMODE `DIM`), in `0x1E8`
  (8 KB pages), and uploads straight to the GIF FIFO only when PS1DRV's VIF1 is idle.
  `ps1.elf` hooks the PS1DRV function that shows each frame (`0x200AE8`) and the wait for the PS1
  (`0x2078CC`), so the menu is drawn between frames and the game's picture is never touched.
- `-crt` decides 240p vs 480i (the mode byte the PS1DRV frame callback receives, byte 85).
- Changing discs: row 2 calls `cd_lid(1)` in the PPC, which stays open 2 s, swaps `cur`, resets the ring,
  and closes it. Restart/power-off (`-DRESTART`) exist but are compiled out: see below.

## Telemetry (`rep.h`)

`rep_t` lives at `0xA7F000` in PPC RAM and the EE reads it at `0xBC000000 + REP_AT` (big-endian swapped).
It has: magic, resets, mode, card init step, search result, size, sector0, ticks, commands (with a ring of
the last 40 command bytes in `log[]`), interrupts, sectors, DMAs, late reads, opens, bad CRCs, card failures,
slowest tick, the image name, the PPC clock, search progress (`reads`, `lba`, `mark`), time spent per part
(`part[7]`: card, sound, drive/sectors, DMA, CRC...), 24 windows of 10 s with PS1 cycles and bad sectors,
save counters and the odd card conversations (`mcodd[]`), the SIO port log (`ports[]`), the Tekken 3 rescue
(`nudged`, `stuckat`, `stuckp`, `stucks`), `menu[4]`, and `usb[20]` for the probe.

`-DWHERE` adds where the PS1 was at the last interrupts (EPC, voice registers, the code around it);
`-DUSBPROBE` runs the controller probe in `usb_probe()` before the PS1 starts.

## What is deliberately not done (`-DRESTART`)

Leaving PS1 mode: `ps2()` clears bit 3 of `0x1F801450`, writes DCR 51 (`0x40000000` → `0xC0000000`), and calls
`CoreReset(0)` at `0xA04BF8`, which Sony's code never does from here. The EE side (`bye()` in `menu.c`)
waits for the IOP's hello through SIF (`0xB000F230 & 0x40000`) for 15 s. **The IOP does not start**, so the
menu hides restart and power-off (`ROWS` drops to 2). Whoever fixes this: the tables `MemMapHardware`
installed and the reset state of the PS1 side are not restored before `CoreReset`, and the SIF channel the
IOP needs is probably stale — those are the two places to look.

## Building and testing

`./build.sh NULD_DIR [OUT]` needs ps2dev (EE and IOP compilers, `srxfixup`), clang with the `powerpc`
target, and lld. `llvm-objcopy` is found under whatever name the distribution gives it (`-18`, `-19`, none).
The arrays it embeds (`ppc.bin`, `t1.irx`) are `aligned(16)`: LOADCORE accepts no more than 16 bytes per
section, and newer gcc carries a 64-byte symbol alignment to the section, which makes `srxfixup` refuse the
module. The arrays are copied by hand to `0xA14000` anyway, so their place inside the module does not matter.

`./test.sh` runs, without a console: the USB driver against a simulated OHCI controller and stick
(`test_usb.c`), the memory card's byte protocol (`test_mc.c`), the CD controller with a synthetic image
(`test_cd.c`), the XA/CD-DA re-encoder read back with a decoder built from the format's rules (`test_xa.c`)
and the `.cue` reader (`test_cue.c`). Those five pass under `-fsanitize=address,undefined`.

`CHECK=1` compares `ppc.sha256` with the built `ppc.bin`. The hash is one clang version's output; with a
different one the same source gives different bytes, so a mismatch means "this is not the binary that was
tested on a console", not "the source is wrong". clang 16, 18 and 19 all give different hashes here; the
build prints what it got so it can be compared.
