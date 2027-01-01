# NULD: PS1 games in the console's own PS1 mode, without POPS

> **Support the project.** NULD and this add-on are free and made in spare time. If you enjoy them, please consider a
> donation through [GitHub Sponsors](https://github.com/sponsors/danielnuld) or [Ko-fi](https://ko-fi.com/danielnuld): it
> helps keep the project going. Thank you to everyone who donates, tests or reports a problem.

An addon for [NULD](https://github.com/danielnuld/nuld). `ps1.elf` starts the PS1 mode of the PS2, the one it uses for an original disc, and feeds it
a game from a USB drive or an SD card (MX4SIO) instead of the disc drive. POPS is not used:
only the disc drive, its music and voices, and the memory card are provided by software. No game and no BIOS is included.

On these consoles Sony replaced the PS1's processor with a PowerPC that runs its code, and that is where the add-on lives.

- Consoles: SCPH-75000 and 77000 with ROM 2.20 (checked on an SCPH-75001).
- Games: `PS1/*.bin` (2352 bytes per sector) or `POPS/*.VCD`. Saves go to `<game>.mcd`, next to the game.
- Several discs: `Game (Disc 1).bin`, `Game (Disc 2).bin`; the in-game menu changes them, when the game asks for it. Not tried yet with a game that asks.
- In-game menu: L1+L2+R1+R2+START+SELECT, or the buttons set in NULD. It changes discs. Restart and power off are not in it: the way back to PS2 mode does not work on the console yet (`-DRESTART`).
- Audio CD tracks: the disc as one `Game.bin` with its `Game.cue` next to it. One file per track, `.VCD` and a `.cue` with `PREGAP` play without them. Not heard on a console yet.
- Tried on the console: Tony Hawk's Pro Skater, Tekken 3, Marvel vs. Capcom, and the start of Resident Evil 2.
- Not yet: other consoles (fat models included: they have a different processor).

`./build.sh NULD_DIR [OUT]` builds `ps1.elf`; NULD_DIR is a checkout of NULD (its loading curtain is used). It needs ps2dev (EE and IOP compilers, `srxfixup`), clang with the `powerpc` target, lld, and `llvm-objcopy` under whichever name the distribution gives it (`-18`, `-19`, none).

`./test.sh` runs the checks that need no console: the USB driver against a simulated controller, the memory card's protocol, the CD controller against a synthetic image, the XA/CD-DA re-encoder and the `.cue` reader. All five run under `-fsanitize=address,undefined`.

`CHECK=1 ./build.sh` also refuses to build PowerPC code other than the one tried on a console (`ppc.sha256`).
The hash in `ppc.sha256` is the output of one clang version: with another one the same source gives different bytes and `CHECK=1` fails. clang 16, 18 and 19 do not reproduce it here; if yours does not either, build without `CHECK=1` and see the hash it reports.

How it works inside (the three pieces, the firmware hooks, timing, the card, the sound ring, the menu, the telemetry and what is not done yet) is in [`docs/internals.md`](docs/internals.md).

`ppc.sha256` pins the PowerPC code that was tried on a console. Any change to the PowerPC sources (`ppc.c`, `cd.c`, `cue.c`, `exfat.c`, `snd.c`, `xa.c`, `mc.c`, `usb.c`) makes it differ, and so does another compiler; a `CHECK=1` build after such a change is not the binary that was tested and should be tried on a console before the pin is written again.

The places where the console's PowerPC code is hooked are those documented by [PPC-Monitor](https://github.com/israpps/PPC-Monitor) (MIT), and the public technical notes of
[DKWDRV](https://github.com/DKWDRV/DKWDRV), which also loads PS1 games from USB, were a help. No code of DKWDRV is used. Thank you both.