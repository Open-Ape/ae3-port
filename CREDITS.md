# Credits

- The matching decompilation [ae3-decomp](https://github.com/Open-Ape/ae3-decomp) and everyone named in its README and
  notices.
- `host/` names its sources in [host/CREDITS.md](host/CREDITS.md).
- The way the port is organised follows what [OpenGOAL](https://github.com/open-goal/jak-project) and
  [OpenRAC](https://github.com/OpenRAC/OpenRAC) have shown to work. No code is taken from them.
- [LLVM](https://llvm.org/) (Apache-2.0 with LLVM exceptions): clang and lld build the game image. They are not included.
- `game/ee/ps2float/`: bit-exact arithmetic of the PS2's float units, by the [PCSX2](https://github.com/PCSX2/pcsx2) Dev
  Team, in the C version of [parallel-ps2](https://github.com/libretro/parallel-ps2) (commit 65cacdf). Unmodified,
  LGPL-3.0-or-later.
- `game/ee/` is tested against results that [ps2autotests](https://github.com/unknownbrackets/ps2autotests) (ISC) recorded on
  real consoles. They are not included. What to look out for was learned from the instructions of
  [reape3](https://github.com/Open-Ape/reape3) and the mistakes that were found in them.
- `game/vu/` is tested against the vector unit interpreter of [reape3](https://github.com/Open-Ape/reape3), which is built on
  [PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j (GPL-3.0). The interpreter is not included.

Every part that comes from another project is listed here when it is added, with its author, its license and how it was
changed.
