# Credits

What comes from other projects, and what was learned from them. Parts that contain code of others keep the license of that code; it lies beside
them.

## The game's code

- The matching decompilation [ae3-decomp](https://github.com/Open-Ape/ae3-decomp) and everyone named in its README and
  [notices](https://github.com/Open-Ape/ae3-decomp/blob/main/THIRD_PARTY_NOTICES.md). Its sources are not here. The build takes them from there, and
  the compiled games (`game.elf` in each folder of `image` in a download) are made from them.
- So they also contain the libraries that the game itself uses, each under its own license, see those notices: zlib 1.2.1 by Jean-loup Gailly and
  Mark Adler, Lua by Tecgraf, PUC-Rio, expat by the Thai Open Source Software Center, Clark Cooper and the expat maintainers, newlib, and
  the runtime libraries of GCC by the Free Software Foundation.
- The way the port is organised follows what [OpenGOAL](https://github.com/open-goal/jak-project) and
  [OpenRAC](https://github.com/OpenRAC/OpenRAC) have shown to work. To ship one compiled game for each version of the disc, and to load the one that fits the player's disc, is OpenRAC's idea. No code is
  taken from them.
- [LLVM](https://llvm.org/) (Apache-2.0 with LLVM exceptions): clang and lld build the game image and the program. They are not included.

## Regional content

- [rekkuson](https://github.com/rekkuson) added the Japanese films, cutscenes, title logo and song, expanded the
  voice and dialogue options and added the matching controls in Open-Ape.

## New Game Plus

Meos, BmaN and MGMoaks found eight unused areas on the Japanese disc and showed them in *Ape Escape 3 - Unused Maps*.
Open-Ape added routes and encounters for four of them. See [mods/new-game-plus/CREDITS](mods/new-game-plus/CREDITS) for the full credits.

## Code of others in this repository

- `game/ee/ps2float/`: bit-exact arithmetic of the PS2's float units, by the [PCSX2](https://github.com/PCSX2/pcsx2) Dev
  Team, in the C version of [parallel-ps2](https://github.com/libretro/parallel-ps2) (commit 65cacdf). Unmodified,
  LGPL-3.0-or-later. Only the tests use it.
- `game/ee/ps2_exact_simd.h`: the same arithmetic four numbers at a time. Its rules, the digit loops of division and root and the
  multiplier's last bit come from ps2float; LGPL-3.0-or-later as well.
- `runtime/tests/ps2autotests/`: what a real console printed for sixteen tests of threads, interrupts and transfers, from
  [ps2autotests](https://github.com/unknownbrackets/ps2autotests) (ISC, license in the folder). `runtime/tests/console_game.c` has these
  tests in short form.
- Two short published methods, both in the public domain and written anew here: the numbers of `ae3_random` (`runtime/mods/services.cpp`) are those of
  [SplitMix64](https://prng.di.unimi.it/splitmix64.c) by Sebastiano Vigna, and the sums there and in `runtime/program/again.cpp` are
  [FNV-1a](http://www.isthe.com/chongo/tech/comp/fnv/) by Glenn Fowler, Landon Curt Noll and Kiem-Phong Vo.
- `renderer/window/AtkinsonHyperlegible-Bold.ttf`: the letters of the port's menu, [Atkinson Hyperlegible Bold](https://github.com/google/fonts/tree/main/ofl/atkinsonhyperlegible)
  by the Braille Institute of America. Unmodified, a part of `ae3-port.exe`. The SIL Open Font License 1.1 [lies beside it](renderer/window/AtkinsonHyperlegible-LICENSE.txt).

## Code of others that is not in this repository, but in a download

- [zlib 1.3.2](https://github.com/madler/zlib/tree/v1.3.2) by Jean-loup Gailly and Mark Adler ([zlib license](https://github.com/madler/zlib/blob/v1.3.2/LICENSE)), unmodified. `ae3-port.exe` unpacks and
  packs texts of the game with it when the American game takes monkeys from another disc (`runtime/program/regional_disc.cpp`), and files and pictures of mods. The build loads its source, for `runtime/`,
  `renderer/` and `host/`.

## What was learned from others

No code was taken for any of this.

- More than 60 pictures a second in this game was also tried by SigmaOverdrive in
  [Yuukii's recompilation](https://github.com/Yuukii-i/ApeEscape3_Recomp) (e5ce298, using FSR), and by datibrr.
  This port draws the extra pictures from positions in the game.
- `game/ee/` is tested against results that [ps2autotests](https://github.com/unknownbrackets/ps2autotests) recorded on
  real consoles. They are not included. What to look out for was learned from the instructions of
  [reape3](https://github.com/Open-Ape/reape3) and the mistakes that were found in them.
- `game/vu/` is tested against the vector unit interpreter of [reape3](https://github.com/Open-Ape/reape3), which is built on
  [PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j (GPL-3.0). The interpreter is not included.
- `renderer/`: what the PS2's graphics chip does where Sony's manuals say nothing (which pixels belong to an edge, how a
  filtered texture is rounded and the like) was learned from the software renderer of
  [PCSX2](https://github.com/PCSX2/pcsx2). [renderer/README.md](renderer/README.md) names each of these places.
- Pictures of mods in place of the game's textures: the idea to know a texture by a sum of its data, to write each one into
  a file with that name and to show a picture with this name in its place is known from [Dolphin](https://dolphin-emu.org/)
  and PCSX2, and for this game [Yuukii's recompilation](https://github.com/Yuukii-i/ApeEscape3_Recomp) had it first. Names,
  sums and all of the code are our own, so a pack for one of them does not fit here. The two numbers in texture sum 1 are
  those of [MurmurHash3](https://github.com/aappleby/smhasher) by Austin Appleby (public domain), and the prime number in
  palette sum 1 is that of FNV-1a.
- Mods in general (`runtime/mods/`, `tools/modkit/`): these were looked at before ours were designed.
  [N64Recomp](https://github.com/N64Recomp/N64Recomp) and [Zelda64Recomp](https://github.com/Zelda64Recomp/Zelda64Recomp): a package that says what it is, and that it is better to go
  around a function of the game than to replace it. [OpenRAC](https://github.com/OpenRAC/OpenRAC): names for functions that stay the same for ever, a start without mods, and a
  report that names the mod. [Ship of Harkinian](https://github.com/HarbourMasters/Shipwright): a plain folder `mods`. [OpenGOAL](https://github.com/open-goal/jak-project): a launcher that
  takes care of them.
- `tools/modkit/disc.py`, for the kit's `unpack`, `find` and `zip`: how the archive on the disc is laid out is described by [aluigi](https://aluigi.altervista.org/quickbms.htm) in his script
  `ape_escape_vfi.bms` for QuickBMS, and by those whom [host/CREDITS.md](host/CREDITS.md) names.
- `ipu/`: registers and commands as described in [ps2tek](https://psi-rockin.github.io/ps2tek/) by PSI. PCSX2's decoder,
  which is based on mpeg2dec by Aaron Holtzman and Michel Lespinasse, was read for what the chip does beyond the MPEG
  standard. [FFmpeg](https://ffmpeg.org/) decoded the same movies for the comparison. [ipu/README.md](ipu/README.md) lists what came from where.
- `sound/`: the weights of the chip's interpolation, its rules and the presets of its effects are those published in
  [psx-spx](https://problemkaputt.de/psx-spx.htm) by Martin Korth. Names of registers follow ps2tek and the
  [PS2SDK](https://github.com/ps2dev/ps2sdk). Some behaviour of the sound input was learned from PCSX2; the comments in
  `spu2.cpp` say where.
- `services/` and `sound/` are checked against the original modules, which ran for that in the second processor of
  [reape3](https://github.com/Open-Ape/reape3), built on [PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j
  (GPL-3.0). Neither the modules nor that processor are included.
- `runtime/`: what kernel calls return is described in the PS2SDK. The files for recorded buttons have the format of reape3.
- `tools/for_wine.py` and `runtime/memory.cpp`: that the port did not start with Proton on Linux was found and reported by lurkser ([issue 2](https://github.com/Open-Ape/ae3-port/issues/2)). Which addresses
  Wine uses for itself, and which it keeps free, was read in the source of [Wine](https://gitlab.winehq.org/wine/wine) and of [GE-Proton](https://github.com/GloriousEggroll/proton-ge-custom).
- `platform/switch2*`, written by [getchuman](https://github.com/getchuman): the USB protocol, stick calibration and HD rumble format and limits were learned from
  [SDL 3.4.22's Switch 2 driver](https://github.com/libsdl-org/SDL/blob/release-3.4.22/src/joystick/hidapi/SDL_hidapi_switch2.c)
  (Sam Lantinga and contributors, [zlib license](https://github.com/libsdl-org/SDL/blob/release-3.4.22/LICENSE.txt)).
  The port implements the protocol directly with Windows APIs.
- `platform/`: the reports of Sony's controllers are described in the Linux driver `hid-playstation.c` and in
  [SDL](https://www.libsdl.org/), which also shows how XInput tells the controllers that Steam makes up from all others. That the controller somebody uses is
  the right one, and not the first in the list, is an idea from reape3. That the sticks of a DualShock 2 reach the corners is known from the settings of
  PCSX2 and [DuckStation](https://github.com/stenzek/duckstation).
  Sound at other speeds keeps its pitch by a published method, WSOLA by Werner Verhelst and Marc Roelands (1993): short pieces that begin where they look alike.
- `host/` names its sources in [host/CREDITS.md](host/CREDITS.md).
- `tools/gamebuild/`: two of its checks for developers use [rabbitizer](https://github.com/Decompollaborate/rabbitizer) (MIT). It is not included.

Every part that comes from another project is listed here when it is added, with its author, its license and how it was
changed.
