# Making a release

One command makes everything that people download: the archive for players and the two JSON files that the
[launcher](https://github.com/Open-Ape/open-ape) reads.

```powershell
# "Developer PowerShell for VS", with LLVM in the path; numpy for the comparison with the disc
python tools/release.py --image <the compiled game> --decomp <tree of ae3-decomp at the commit in decomp.lock> `
    --disc <image of the American disc> --out <folder> --keep <private folder>
```

Before that: raise the number in [version.txt](../version.txt), commit, and set the tag `v<number>` on that commit.

| File | What it is |
|---|---|
| `ae3-port-<version>-windows-x64.zip` | The program, the compiled game, the settings with their explanations, texts and licenses, `manifest.json` |
| `ae3-port-<version>-windows-x64.json` | The same list as `manifest.json`, with size and check sum of the archive |
| `compared-with-the-disc.txt` | What the files have in common with the disc, and why. For us |

It makes nothing if

- the source has changes that are in no commit;
- the program needs anything but parts of Windows 10, version 1909. Microsoft's C++ library is linked into it;
- a file names a folder, the user or the computer where it was made;
- **a file has 32 bytes in a row that are on the disc as well**, and [`tools/known_runs.py`](../tools/known_runs.py) does not explain
  them. The disc is looked through as it is, and once more with every packed file of the game's archive unpacked. What is explained
  so far: check sum tables, texts of the C and C++ libraries, the copyright notices of Lua and zlib, the echo settings of the sound chip,
  and four names that the source of ae3-decomp has too.

The same files give the same archive, byte by byte. A computer without the disc can make it with `--not-compared`. Then somebody with
the disc has to check it before anybody else gets it:

```powershell
python tools/release.py --check <archive> --disc <image of the American disc>
```

## With a tag

The tag does nearly all of this by itself. [`release.yml`](../.github/workflows/release.yml) lets GitHub build the program and the game from the tagged source,
makes the archive with `--not-compared`, and opens the release as a draft with the text in `docs/releases/v<number>.md`
([the first one](releases/v0.1.0.md)). Only the owners of the repository see a draft. One of them, who has the disc,

1. downloads the archive and the `.json` file from the draft and checks them with `--check` (above),
2. downloads `symbols` from the run and puts them into the private folder,
3. publishes the draft.

What GitHub has built carries its signature: `gh attestation verify <archive> --repo Open-Ape/ae3-port`. Never replace a file of a release by hand after that.

## The log of a player

Its first line names the version and the number of the build. For places in the game the log names the function by itself. Places in
the port are numbers, and the symbols that `--keep` has stored turn them into lines of the source:

```powershell
python tools/read_log.py <ae3-port.log> --keep <private folder>
```

The folder that players send has the pressed buttons and their saves as well. With the same version of the port they repeat the run to
the moment where it stopped ([runtime/README.md](../runtime/README.md)).
