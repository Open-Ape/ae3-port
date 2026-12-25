# Credits

What comes from other projects, and what was learned from them. Parts that contain code of others keep the license of that code; it lies beside
them.

## The game's code

- The matching decompilation [ae3-decomp](https://github.com/Open-Ape/ae3-decomp) and everyone named in its README and
  [notices](https://github.com/Open-Ape/ae3-decomp/blob/main/THIRD_PARTY_NOTICES.md). Its sources are not here. The build takes them from there, and
  the compiled game (`image/game.elf` in a download) is made from them.
- So the compiled game also contains the libraries that the game itself uses, each under its own license, see those notices: zlib by Jean-loup Gailly and
  Mark Adler, Lua by Tecgraf, PUC-Rio, expat by the Thai Open Source Software Center, Clark Cooper and the expat maintainers, newlib, and
  the runtime libraries of GCC by the Free Software Foundation.
- The way the port is organised follows what [OpenGOAL](https://github.com/open-goal/jak-project) and
  [OpenRAC](https://github.com/OpenRAC/OpenRAC) have shown to work. No code is taken from them.
- [LLVM](https://llvm.org/) (Apache-2.0 with LLVM exceptions): clang and lld build the game image and the program. They are not included.

## Code of others in this repository

- `game/ee/ps2float/`: bit-exact arithmetic of the PS2's float units, by the [PCSX2](https://github.com/PCSX2/pcsx2) Dev
  Team, in the C version of [parallel-ps2](https://github.com/libretro/parallel-ps2) (commit 65cacdf). Unmodified,
  LGPL-3.0-or-later. Only the tests use it.
- `game/ee/ps2_exact_simd.h`: the same arithmetic four numbers at a time. Its rules, the digit loops of division and root and the
  multiplier's last bit come from ps2float; LGPL-3.0-or-later as well.
- `runtime/tests/ps2autotests/`: what a real console printed for sixteen tests of threads, interrupts and transfers, from
  [ps2autotests](https://github.com/unknownbrackets/ps2autotests) (ISC, license in the folder). `runtime/tests/console_game.c` has these
  tests in short form.

## What was learned from others

No code was taken for any of this.

- `game/ee/` is tested against results that [ps2autotests](https://github.com/unknownbrackets/ps2autotests) recorded on
  real consoles. They are not included. What to look out for was learned from the instructions of
  [reape3](https://github.com/Open-Ape/reape3) and the mistakes that were found in them.
- `game/vu/` is tested against the vector unit interpreter of [reape3](https://github.com/Open-Ape/reape3), which is built on
  [PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j (GPL-3.0). The interpreter is not included.
- `renderer/`: what the PS2's graphics chip does where Sony's manuals say nothing (which pixels belong to an edge, how a
  filtered texture is rounded and the like) was learned from the software renderer of
  [PCSX2](https://github.com/PCSX2/pcsx2). [renderer/README.md](renderer/README.md) names each of these places.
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
- `platform/switch2*`, written by [getchuman](https://github.com/getchuman): the USB protocol, stick calibration and HD rumble format and limits were learned from
  [SDL 3.4.22's Switch 2 driver](https://github.com/libsdl-org/SDL/blob/release-3.4.22/src/joystick/hidapi/SDL_hidapi_switch2.c)
  (Sam Lantinga and contributors, [zlib license](https://github.com/libsdl-org/SDL/blob/release-3.4.22/LICENSE.txt)).
  The port implements the protocol directly with Windows APIs.
- `platform/`: the reports of Sony's controllers are described in the Linux driver `hid-playstation.c` and in
  [SDL](https://www.libsdl.org/). That the controller somebody uses is the right one, and not the first in the list, is an idea from reape3. That the sticks of a
  DualShock 2 reach the corners is known from the settings of PCSX2 and [DuckStation](https://github.com/stenzek/duckstation).
- `host/` names its sources in [host/CREDITS.md](host/CREDITS.md). [zlib](https://github.com/madler/zlib), which it uses, is not included; the build gets it.
- `tools/gamebuild/`: two of its checks for developers use [rabbitizer](https://github.com/Decompollaborate/rabbitizer) (MIT). It is not included.

Every part that comes from another project is listed here when it is added, with its author, its license and how it was
changed.
