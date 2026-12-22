# Open-Ape host services

This C++20 static library supplies portable services for the native port: disc reading, memory
card, pad and timing. It builds on its own. It also reads the game's disc archive (Adler-32, VFI
index, DEFLATE), which the tests use to compare a first set of functions with recordings of the
original.

## Build and test

Use a Visual Studio x64 C++ installation and a CMake version that supports its generator.
The test suite also uses 64-bit Python 3.9 or newer and the Python standard library.
Run these commands in this folder in PowerShell.

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

CMake looks for an installed zlib. If it cannot find one, it downloads and verifies
the pinned zlib 1.3.2 source archive and builds the static library with a C compiler.
For an offline build, point `ZLIB_ROOT` at an installed library or configure with
`-DFETCHCONTENT_SOURCE_DIR_ZLIB=<unpacked zlib 1.3.2 source>`.

For a library-only build, configure with `-DBUILD_TESTING=OFF`. This removes the Python
requirement and the offline test DLL. CMake consumers can use `add_subdirectory` and
`target_link_libraries(my_target PRIVATE openape::host)`.

The default tests use synthetic data. CTest skips `fncheck_private` when the recording
directory is unset or absent. For an optional check against the US beta reference,
pass a privately held US executable to the test program. It streams the file read-only and
expects `0x0882435b`.

```powershell
.\build\Release\test_adler32.exe "X:\private\SCUS_975.01"
```

## Replay existing recordings

Use the recorder output directory containing `pages.idx`, `pages.bin` and `captures/`.
Keep the directory **outside this repository**. Use a completed recording session so
that all page indices and JSON records have been flushed.

```powershell
$env:PS2X_FNCHECK_DIR = "X:\private\fncheck"
ctest --test-dir build -C Release -R fncheck_private -V
python -B tools/host_cases.py --validate
python -B tools/host_cases.py --replay build/Release/openape_cases.dll
python -B tools/host_cases.py --adler build/Release/openape_cases.dll
```

`--dir PATH` overrides the environment. Validation reconstructs entry RAM and checks the
records for all functions. `--replay` runs every supported recording through the host DLL
and reports results by entry address. `--adler` selects only `003D5AB8_*.json`. An existing
store with no selected cases, missing pages or a comparison failure fails the check.

For a fresh NTSC-U recording, set `PS2X_FNCHECK` to the absolute path of
[the boot ranges](tools/boot_ranges.txt) and `PS2X_FNCHECK_DIR` to a private directory.
Set `PS2X_MEMCARD_DIR` to a separate empty `mc0` folder with an empty `mc1` sibling.
Launch the recorder-enabled reape3 runner separately with a private working directory
and read-only US executable and ISO. `PS2X_FNCHECK_MAX=15` allows up to 15 completed
cases per function per session. Wait for exit before replaying or starting another
writer in that directory. Repeated sessions can contain identical inputs.

Keep disc images, extracted data, BIOS files, captures and saves out of Git.
See [design and case format](DESIGN.md) and [credits](CREDITS.md).
