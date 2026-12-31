# NULD: PS1 games on the console's own PS1 hardware

An addon for [NULD](https://github.com/danielnuld/nuld). `ps1.elf` turns the PS2 into the PS1 it has inside and feeds it
a game from a USB drive or an SD card (MX4SIO) instead of the disc drive. The game's code runs on the real hardware;
only the disc drive, its music and voices, and the memory card are provided by software.

- Consoles: SCPH-75000 and 77000 with ROM 2.20 (checked on an SCPH-75001).
- Games: `PS1/*.bin` (2352 bytes per sector) or `POPS/*.VCD`. Saves go to `<game>.mcd`, next to the game.
- Several discs: `Game (Disc 1).bin`, `Game (Disc 2).bin`; the in-game menu changes them. Not tried with a real game yet.
- In-game menu: L1+L2+R1+R2+START+SELECT, or the buttons set in NULD. It changes discs. Restart and power off are not in it: the way back to PS2 mode does not work on the console yet (`-DRESTART`).
- Audio CD tracks: the disc as one `Game.bin` with its `Game.cue` next to it. One file per track, `.VCD` and a `.cue` with `PREGAP` play without them. Not heard on a console yet.
- Not yet: other consoles (fat models included: they have a different processor).

`./build.sh NULD_DIR [OUT]` builds `ps1.elf`; NULD_DIR is a checkout of NULD (its loading curtain is used). It needs ps2dev, clang and lld.
`./test.sh` runs the checks that need no console.
`CHECK=1 ./build.sh` also refuses to build PowerPC code other than the one tried on a console (`ppc.sha256`).
