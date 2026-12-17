# Single-file Windows distribution

`build_polaris.ps1 -Package` reads the version from `project(Polaris VERSION ...)`
in CMakeLists.txt and selects `../outputs/Polaris-<version>-Windows-x64` relative
to the outer Polaris directory. `-PackageDirectory PATH` overrides this automatic
destination and also enables packaging. Both modes output only `PATH.exe`; the
installed file set is staged in `.native-build/package/<name>` and replaced on each
run. Add `-CreateZip` only when the folder distribution and its ZIP are also required;
the folder is then installed at `PATH` and kept beside the EXE.
The desktop/CLI engines keep their existing Qt
dynamic linking. Normal Visual Studio builds and F5 are unchanged. The bundle
builder and launcher are explicit targets, excluded from ordinary builds.

The launcher uses a static MSVC runtime and imports only Windows system DLLs.
It embeds the complete installed file set, including Qt6Network.dll, platform/image/
network/TLS plugins, MSVC DLLs, data, documentation and licenses. It does not need
Qt or the Visual C++ redistributable installed beside it or on PATH.

MSVC runtime DLLs are installed app-locally from CMake's
`InstallRequiredSystemLibraries` list, minus `concrt140.dll`,
`msvcp140_atomic_wait.dll` and `msvcp140_codecvt_ids.dll`, which no deployed
module imports (checked with `dumpbin /dependents`). Qt deployment uses
`NO_COMPILER_RUNTIME` to avoid also embedding the VC++ redistributable installer.
The Widgets/QPainter application does not use a shader compiler; deployment passes
`--no-system-dxc-compiler --no-system-d3d-compiler` to omit `dxcompiler.dll`,
`dxil.dll` and `d3dcompiler_47.dll`. Qt network/TLS/ICO/platform plugins, the
remaining runtime DLLs, data and licenses remain. The packaging script rejects
the omitted files if they reappear, rather than silently growing the single-file bundle.

`build.cpp` sorts relative paths, bounds the package at 4096 files / 512 MiB, records
file sizes and SHA-256 values, allocates the complete payload once, reads members
directly into their final offsets, and compresses the concatenated bytes with Windows
XPRESS_HUFF in buffer mode. It verifies decompression before writing payload and
manifest resources. The launcher validates the manifest, path components, size
bounds and decompressed digest before writing any repaired files. Traversal paths,
case-insensitive duplicates, reserved device names and reparse-point descendants
are rejected. The trusted manifest is embedded in the EXE, not read from the cache.

Default cache: `%LOCALAPPDATA%/Polaris/runtime/<version>-<manifest SHA-256>`.
`POLARIS_RUNTIME_CACHE` can select another absolute cache root. It does not move
GUI settings, history, user inputs, terrain caches or simulation outputs.
A named mutex serializes preparation of the same runtime, including concurrent
launches and abandoned preparation. Versions/content hashes use separate folders.

First launch verifies embedded bytes and writes runtime files directly. The final
`runtime.ready` marker stores the manifest hash and file modification times. Warm
launch validates each distinct parent directory once, then checks file attributes without decompressing or rewriting unchanged files.
Missing files are restored; changed attributes trigger SHA-256 verification and
only mismatching files are restored. A missing/invalid marker triggers a full hash
check. Ordinary corrupt/partial preparation is repaired on next launch. The cache
check is for accidental corruption; unchanged size/time is not a cryptographic
check on every warm launch. No per-launch temporary directory is created.

The desktop engine starts by absolute Unicode path with the original arguments
and current directory. The launcher waits for it and forwards its exit code.
Elevation is not requested. The child resolves resources beside its own executable.
Cache paths use normalized extended-length Windows names, so nested plugin paths
are not limited by the system's legacy MAX_PATH policy. Windows does not accept `/`
in such a path, so resource paths are joined with the preferred separator.
The extracted `bin/polaris_desktop.exe`, Qt DLLs, licenses and documentation remain
accessible in the cache; replacing Qt libraries and starting that inner executable
directly is possible. The outer launcher restores its original bundled files when
it detects changes.

After starting Polaris, the launcher removes runtimes of other versions/builds from
the same cache root (folders named `<version>-<64 hex>`; other names are never
touched). A folder is removed only while its preparation mutex is free and none of
its `bin/*.exe` can be running: each must open for writing, which Windows refuses
for a running image. (A rename is not a usable test, since Windows renames folders
holding running executables.) The folder is renamed to `.delete-<name>` and deleted
without following links; anything left is retried on a later launch. Cleanup never
delays startup, and its failures are ignored. One narrow race remains: an older
launcher that has finished preparing but not yet started its child can lose its runtime.

Simulation output still uses the existing memory/direct-write path. Runtime cache
preparation is separate from simulation output and does not add staging files to
results or alter physical calculations, seeds, schemas or cache limits.

Release keeps `/O2` and `/fp:strict`. No numerical fast-math or precision changes
are introduced for packaging. Default build parallelism stays at one reliable
MSBuild job; `-Jobs N` can be used explicitly on a machine verified for parallel
builds. Use a fresh `-PackageDirectory`; existing packages are never overwritten.

API references: [Windows Compression API](https://learn.microsoft.com/en-us/windows/win32/cmpapi/using-the-compression-api),
[Decompress](https://learn.microsoft.com/en-us/windows/win32/api/compressapi/nf-compressapi-decompress),
[CreateProcessW](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessw).

The Qt 6.8.3 SDK must include its generated `translations/catalogs.json` metadata,
even when deployment uses `--no-translations`. A minimal SDK missing this file
produces a windeployqt translation-catalog warning. Restore the metadata from
the matching official qttranslations source package; do not substitute an empty
catalog or add unrelated translation binaries. On 2026-10-26 the official 6.8.3
archive SHA-256 was verified and its CMake catalog generator restored the missing
SDK metadata. Release installation then completed without warnings.

The 3.2.2 qualification used an external launcher built from this production
source and the Release installed payload. It covered all member hashes after
cold extraction and corrupt/missing-file repair, unchanged warm preparation,
eight simultaneous preparations, Unicode cache/argument paths, deployed plugins,
and the actual GUI calculation, cancellation, rerun and shutdown. The host was
Windows 11 25H2 with a system-only PATH and an isolated profile. This is not a
clean-VM or other-PC certification. No final distribution was published by this
qualification.
