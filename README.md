# NULD: PS1 games on the console's own PS1 hardware

An addon for [NULD](https://github.com/danielnuld/nuld). `ps1.elf` turns the PS2 into the PS1 it has inside and feeds it
a game from a USB drive or an SD card (MX4SIO) instead of the disc drive. The game's code runs on the real hardware;
only the disc drive, its music and voices, and the memory card are provided by software.

- Consoles: SCPH-75000 and 77000 with ROM 2.20 (checked on an SCPH-75001).
- Games: `PS1/*.bin` (2352 bytes per sector) or `POPS/*.VCD`. Saves go to `<game>.mcd`, next to the game.
- Not yet: audio CD tracks, games with more than one disc, older consoles.

`./build.sh NULD_DIR [OUT]` builds `ps1.elf`; NULD_DIR is a checkout of NULD (its loading curtain is used). It needs ps2dev, clang and lld.
`./test.sh` runs the checks that need no console.
