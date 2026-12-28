# Making a release

One command makes everything that people download: the archive for players, the two JSON files that the
[launcher](https://github.com/Open-Ape/open-ape) reads, and the kit for people who [make mods](mods/README.md).

```powershell
# "Developer PowerShell for VS", with LLVM in the path; numpy for the comparison with the disc
python tools/release.py --image <the compiled games> --decomp <tree of ae3-decomp at the commit in decomp.lock> `
    --disc <image of the American disc> --disc <image of the European disc> --disc <image of the Japanese disc> `
    --out <folder> --keep <private folder>
```

The folder with the compiled games is the one that `build.py` makes, `build/ae3-port/image`: it has a folder for each disc. The `facts.json.xz` in each of them
goes into the kit and not into the archive.

Before that: raise the number in [version.txt](../version.txt), commit, and set the tag `v<number>` on that commit.
Read `git diff v<last number> HEAD -- README.md docs recomplauncher.json` first to check that nothing already published has been lost.

| File | What it is |
|---|---|
| `ae3-port-<version>-windows-x64.zip` | The program, the same program for Proton on Linux (`tools/for_wine.py`), the compiled game for each of the three discs with what mods need of it (`moments.o`), the port's own [mods](../mods/README.md), the settings with their explanations, texts and licenses, `recomplauncher.json`, `manifest.json` |
| `ae3-port-<version>-windows-x64.json` | The same list as `manifest.json`, with size and check sum of the archive and of the kit |
| `ae3-modkit-<version>.zip` | The kit for makers of mods. It has to be of the same version as the port |
| `compared-with-the-discs.txt` | What the files of both archives have in common with each disc, and why. For us |

It makes nothing if

- the source has changes that are in no commit;
- the compiled game for one of the three discs is missing, is the one for another disc, or comes from another commit than `decomp.lock` names. The launcher shows a disc as playable if
  `manifest.json` has the check sum of its program under `discs`, so nothing may stand there that the package cannot play;
- `facts.json.xz` is about another compiled game than the one beside it, or the program code of one of the port's own mods cannot be built with the kit;
- one of these mods does not run with one of the three discs. The program of the archive says that itself (`--check-mods`);
- a file lies below `mods`, `tools/modkit`, `tools/gamebuild` or `game/shim` that git ignores: it is in no commit, and it would be packed;
- the program needs anything but parts of Windows 10, version 1909. Microsoft's C++ library is linked into it;
- a file names a folder, the user or the computer where it was made;
- `recomplauncher.json` names a program or a setting that this version does not have, or another usual value of a setting;
- **a file has 32 bytes in a row that are on one of the discs as well**, and [`tools/known_runs.py`](../tools/known_runs.py) does not explain
  them. Every file is compared with all three discs, also a compiled game with the discs of the other two, and so is the kit. The check unpacks `.xz` files, but compares PNG files as stored, without decoding their pixels. A disc is looked through as
  it is, and once more with every packed file of the game's archive unpacked. What is explained so far: check sum tables, texts of the C and C++ libraries, the copyright notice of Lua,
  tables, messages and notices of zlib (the game contains it, and the program around it uses a newer one), the echo settings of the sound chip, and names of functions, classes, pictures
  and files of the game, as ae3-decomp, the port and the kit have them.
  A few numbers with zeros between them say nothing either. In a mod a few words of a longer sentence and some attributes of a longer XML row may be the same.
  A line or a row of a disc that stands there as a string of its own is refused.

The same files give the same two archives, byte by byte, as long as the same Python packs them (that for Windows does it in another way from 3.14 on).
A computer without the discs can make them with `--not-compared`. Then somebody with the three discs has to check them before anybody else gets them.
The `.json` file and the kit have to lie beside the archive:

```powershell
python tools/release.py --check <archive> --disc <American image> --disc <European image> --disc <Japanese image>
```

## With a tag

The tag does nearly all of this by itself. [`release.yml`](../.github/workflows/release.yml) lets GitHub build the program and the game for all three discs from the tagged source,
makes the archive and the kit with `--not-compared`, and opens the release as a draft with the text in `docs/releases/v<number>.md`
([the first one](releases/v0.1.0.md)). Only the owners of the repository see a draft. One of them, who has the three discs,

1. downloads the archive, the kit and the `.json` file from the draft, asks for the signature of both archives (below), and only if it is good checks them with `--check` (above): that
   starts the program in the archive, after everything that can be looked at without a start,
2. downloads `symbols` from the run and puts them into the private folder,
3. publishes the draft.

What GitHub has built carries its signature: `gh attestation verify <archive> --repo Open-Ape/ae3-port`, once for each of the two archives. Never replace a file of a release by hand after that.

## For another launcher

[`recomplauncher.json`](../recomplauncher.json) lies at the top of the archive. [RecompLauncher](https://recomplauncher.com/developers) reads there what it has to ask
the player for, how it starts the port, where the saves lie, and which settings it can show. When an option of the command line, a setting or the place of the
saves changes, change that file too, and before each release compare its `system.notes` with [TESTED.md](TESTED.md).
[A player on Linux](https://github.com/Open-Ape/ae3-port/issues/2) reported that the game opened after the 0.1.3 update.
The Windows tests for 0.1.4 follow the manifest and check both save folders. They do not run RecompLauncher itself. Its guide says that
players get the newest full release, and a pre-release only as a beta, which its makers open when a project asks for it. Here every version that begins with 0 is a pre-release.

## The log of a player

Its first line names the version and the number of the build. For places in the game the log names the function by itself. Places in
the port are numbers, and the symbols that `--keep` has stored turn them into lines of the source:

```powershell
python tools/read_log.py <ae3-port.log> --keep <private folder>
```

The folder that players send has the pressed buttons and their saves as well. With the same version of the port they repeat the run to
the moment where it stopped ([runtime/README.md](../runtime/README.md)).
