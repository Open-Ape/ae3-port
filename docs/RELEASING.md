# Making a release

One command makes everything that people download: the archive for players and the two JSON files that the
[launcher](https://github.com/Open-Ape/open-ape) reads.

```powershell
# "Developer PowerShell for VS", with LLVM in the path; numpy for the comparison with the disc
python tools/release.py --image <the compiled games> --decomp <tree of ae3-decomp at the commit in decomp.lock> `
    --disc <image of the American disc> --disc <image of the European disc> --disc <image of the Japanese disc> `
    --out <folder> --keep <private folder>
```

The folder with the compiled games is the one that `build.py` makes, `build/ae3-port/image`: it has a folder for each disc.

Before that: raise the number in [version.txt](../version.txt), commit, and set the tag `v<number>` on that commit.

| File | What it is |
|---|---|
| `ae3-port-<version>-windows-x64.zip` | The program, the same program for Proton on Linux (`tools/for_wine.py`), the compiled game for each of the three discs, the settings with their explanations, texts and licenses, `recomplauncher.json`, `manifest.json` |
| `ae3-port-<version>-windows-x64.json` | The same list as `manifest.json`, with size and check sum of the archive |
| `compared-with-the-discs.txt` | What the files have in common with each disc, and why. For us |

It makes nothing if

- the source has changes that are in no commit;
- the compiled game for one of the three discs is missing, is the one for another disc, or comes from another commit than `decomp.lock` names. The launcher shows a disc as playable if
  `manifest.json` has the check sum of its program under `discs`, so nothing may stand there that the package cannot play;
- the program needs anything but parts of Windows 10, version 1909. Microsoft's C++ library is linked into it;
- a file names a folder, the user or the computer where it was made;
- `recomplauncher.json` names a program or a setting that this version does not have, or another usual value of a setting;
- **a file has 32 bytes in a row that are on one of the discs as well**, and [`tools/known_runs.py`](../tools/known_runs.py) does not explain
  them. Every file is compared with all three discs, also a compiled game with the discs of the other two. A disc is looked through as it is, and once more with every packed file of the
  game's archive unpacked. What is explained so far: check sum tables, texts of the C and C++ libraries, the copyright notice of Lua, tables, messages and notices of zlib (the
  game contains it, and the program around it uses a newer one), the echo settings of the sound chip, four names that the source of ae3-decomp has too, and the name of a file that the port opens.

The same files give the same archive, byte by byte. A computer without the discs can make it with `--not-compared`. Then somebody with
the three discs has to check it before anybody else gets it:

```powershell
python tools/release.py --check <archive> --disc <American image> --disc <European image> --disc <Japanese image>
```

## With a tag

The tag does nearly all of this by itself. [`release.yml`](../.github/workflows/release.yml) lets GitHub build the program and the game for all three discs from the tagged source,
makes the archive with `--not-compared`, and opens the release as a draft with the text in `docs/releases/v<number>.md`
([the first one](releases/v0.1.0.md)). Only the owners of the repository see a draft. One of them, who has the three discs,

1. downloads the archive and the `.json` file from the draft and checks them with `--check` (above),
2. downloads `symbols` from the run and puts them into the private folder,
3. publishes the draft.

What GitHub has built carries its signature: `gh attestation verify <archive> --repo Open-Ape/ae3-port`. Never replace a file of a release by hand after that.

## For another launcher

[`recomplauncher.json`](../recomplauncher.json) lies at the top of the archive. [RecompLauncher](https://recomplauncher.com/developers) reads there what it has to ask
the player for, how it starts the port, where the saves lie, and which settings it can show. When an option of the command line, a setting or the place of the
saves changes, change that file too, and before each release compare its `system.notes` with [TESTED.md](TESTED.md). One person has reported
a start with that launcher, 0.95.0 beta on Linux: it started the port 0.1.2, which did not run there. From 0.1.3 on it should; nobody has tried that with this launcher yet. We know of nobody who has tried it on Windows. Its guide says that
players get the newest full release, and a pre-release only as a beta, which its makers open when a project asks for it. Here every version that begins with 0 is a pre-release.

## The log of a player

Its first line names the version and the number of the build. For places in the game the log names the function by itself. Places in
the port are numbers, and the symbols that `--keep` has stored turn them into lines of the source:

```powershell
python tools/read_log.py <ae3-port.log> --keep <private folder>
```

The folder that players send has the pressed buttons and their saves as well. With the same version of the port they repeat the run to
the moment where it stopped ([runtime/README.md](../runtime/README.md)).
