# Library source and replacement

Goof Troop Boop uses Qt Core 6.6.1 under LGPL version 3, the SNES SPC renderer
under LGPL version 2.1 or later, unarr under LGPL version 3, and other components identified in
`THIRD-PARTY-NOTICES.txt`. Those library licenses remain applicable independently
of the application's license. The complete applicable license texts and
copyright notices are included in that file.

You may modify these libraries for your own use and reverse engineer the
application as needed to debug your modifications. No application term limits
those rights.

## Corresponding source

Binary distributions require these companion source archives, available at the
same download location as the binaries:

- `gooftroopboop-source.zip`: application source, build scripts, and the library
  sources supplied in its source tree, including `lib/snes_spc`, `lib/unarr`,
  `lib/zlib`, `lib/spdlog`, `lib/mio`, and `lib/nlohmann`. Preserve the dependency
  source contents when creating this archive; Git links alone are insufficient.
- `qtbase-source.tar.gz`: QtBase 6.6.1 source at upstream commit
  `e2cbce919ccefcae2b18f90257d67bc6e24c3c94`, including its third-party sources,
  license texts, generators, configuration templates, and build scripts.

QtBase source is also available from
[the upstream source revision](https://github.com/qt/qtbase/tree/e2cbce919ccefcae2b18f90257d67bc6e24c3c94).
The companion source archives, rather than a link alone, accompany a binary
distribution. Build instructions are in the application's `BUILDING.md` and
QtBase's `README.md` and `configure` documentation.

## Replace Qt Core

Qt Core is a shared library. Close the application, build a compatible Windows
x64 Qt 6.6.1 Core library, and replace `bin/Qt6Core.dll`. Keep a copy of your
working library so you can restore it if your changes break compatibility.
The application does not check or require the original Qt DLL's signature or
checksum during normal use.

A Core-only QtBase build can start with:

```cmd
cmake -S qtbase -B qtbase-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON -DQT_BUILD_TESTS=OFF -DQT_BUILD_EXAMPLES=OFF -DFEATURE_gui=OFF -DFEATURE_network=OFF -DFEATURE_sql=OFF -DFEATURE_widgets=OFF
cmake --build qtbase-build --target Core
```

This is a library replacement recipe, not a claim that a different compiler or
configuration reproduces every byte of a prebuilt DLL. Use an x64 MSVC toolchain
and preserve the Qt ABI and runtime compatibility.

## Modify and relink the SPC renderer

The renderer is linked into `bin/gtb-engine.exe`. Modify its supplied source
under `lib/snes_spc`, configure the application as described in `BUILDING.md`,
then run `build-engine.bat`. Replace `bin/gtb-engine.exe` with the resulting
engine and keep the matching runtime dependencies. The application's JSON
sidecar protocol is implemented in `src/engine/EngineMain.cpp`.

This permits rebuilding and relinking the application with a modified renderer;
it does not require a separately purchased proprietary source component. Game
ROMs, SPC soundbanks, and tester recordings are not application source and are
not included.

The supplied unarr sources are a RAR-only variant of unarr 1.1.0. Its original
authors and embedded public-domain LZMA/PPMd notices are included. Modify
`lib/unarr` and rebuild the engine and CLI with the same application build
scripts to relink those executables with your changes.

## Microsoft runtime and optional software

The Microsoft Visual C++ Runtime DLLs are unmodified Microsoft components under
their separate terms. Their distribution is governed by the applicable
[Visual Studio redistribution terms](https://learn.microsoft.com/en-us/visualstudio/releases/2026/redistribution).
They are not relicensed under the application's or Qt's license.

WebView2 is a Windows prerequisite. An external FFmpeg installation is optional
for MP3 export; FFmpeg is not included in this distribution.
