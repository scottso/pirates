# macos/

Mac-only pieces of the native macOS (arm64) build; plan: `docs/features/macos_port.md`.

- `d3d9metal/`: our own Direct3D 9 on Metal (`libd3d9metal.dylib`, exports only `Direct3DCreate9`; plan in `docs/features/macos_port.md`, "Metal backend"). The Direct3D 9 of the macOS build (DXVK on MoltenVK was the other renderer until M8 and is gone from the build; see `docs/features/macos_port.md`).
- `deps/build-deps.sh` builds the prebuilt libraries (SDL3, FFmpeg, vkd3d-shader) into `third_party/macos-arm64/`.

## Build and run

Needs an Apple Silicon Mac, Xcode with its Metal toolchain (`xcodebuild -downloadComponent MetalToolchain`), Homebrew `bison`, and the game's assets from your own install (a folder with `Assets/Pak0.FPK`).

```sh
python3 build.py --mac                                   # -> build/macos/pirates64 (BUILD_DIR picks another folder)
macos/run.sh                                             # run build/macos; BUILD_DIR=<folder> macos/run.sh for another
```

`macos/run.sh [options]` is the development launcher (not an app bundle): it enters the game folder and runs `pirates64` with your options. Game folder: `PIRATES_GAME_DIR`, else the current directory if it has `Assets/Pak0.FPK` (`run.sh` defaults it to the repository root), else `GameFolder` in the config, else a folder picker. Settings and saves are in `~/Library/Application Support/pirates64/` (`Config.ini`, `KeyMap.ini`, saves). `SDL_AUDIO_DRIVER=dummy` mutes a run. `PIRATES64_DEBUG=1` prints the launcher's debug output.

### Command-line options

Options are `/name` or `/name=value` (a slash, not a dash), as in the original.

| Option | Effect |
|---|---|
| `/SAFEMODE` | Resets the window size to the default (800x600) and rewrites `Config.ini` with it |
| `/R<n>` | Remark (log) output at level `n` (0-3) for every group, to the log; `/R<n>:<group>` for one group |
| `/FXSLOAD="<file>"` | Loads that save game at start |
| `/Si<name>` / `/So<name>` | Plays back / records an input log (three-character option, then the file name, in the user folder) |
| `/BREAK=<n>` | Read and ignored |
| `/headlesstest` | Test runs: windowed, hidden window, no single-instance check, no cursor clipping. Used by `macos/tests/headless/run.sh` |
| `/script=<file>` | With `/headlesstest`: a script of timed actions (`<ms> key|hold|click|move|wheel|char|pad|stick|trigger|shot <file>|cmd <text>|quit`; see the headers of `macos/tests/headless/*.txt`). A relative path is the launch folder's |
| `/mode=<name>` | With `/headlesstest`: takes a main menu entry at once: `duel`, `sneak`, `shipbattle`, `dance`, `landbattle`, `quickstart`, `pedia` |
| `/seed=<n>` | With `/headlesstest`: a simulated clock and the game's RNG seeded from `n`, so runs repeat |

Environment (also see "Direct3D 9: d3d9metal"): `PIRATES_GAME_DIR`, `PIRATES64_DOCUMENTS` (moves the saves folder; the config goes in its parent), `SDL_AUDIO_DRIVER`, `PIRATES64_DEBUG`, the `PIRATES_D3D9METAL_*` variables (below). Window size, full screen mode, render scale and the rest are in `Config.ini` and the Options screen. Scripted scene runs: `macos/tests/headless/run.sh <scene> <tag> [build dir] [seed]`.

## Building

`python build.py --mac` prepares the engine working copy `build/gamebryo/src` (port.py prepare, the Linux patch, the macOS patch) and records a hash of its inputs (those patches and the two scripts) in `build/gamebryo/src.stamp`; when the hash differs, or there is no stamp, it prints a `working copy is stale` line and re-prepares (any hand edits in `src` are lost; save them first with `enginepatch.py save-mac`). Extra arguments go to the build tool; `CMAKE_ARGS` adds cmake options, `-DPIRATES_MAC_DEPS=<dir>` moves the third-party prefix). `macos/CMakeLists.txt` is the Linux build's (`linux/CMakeLists.txt`) with Apple clang, arm64, deployment target 12.0 and `PIRATES_MACOS`; both include `linux/common.cmake` and build `linux/winshim`, `d3dx`, `miles` and `bink` as they are (their CMake files branch on `APPLE` where ld64 differs). `compat/pirates_macos.h` is the force-included prefix header (it includes `linux/compat/pirates_linux.h`). Prerequisites: Homebrew `bison`, `macos/deps/wine-headers.sh`, the libraries under `third_party/macos-arm64/<SDL3|ffmpeg|vkd3d-shader>/{include,lib}` (a missing one is taken from Homebrew's prefix for headers and dylibs).

## Direct3D 9: d3d9metal

Direct3D 9 is always `d3d9metal` (the cmake option `PIRATES_MAC_RENDERER` and the DXVK build it selected were removed in M8; a build folder configured with it drops the stale cache entry on its next configure). It needs Xcode's Metal toolchain (`xcodebuild -downloadComponent MetalToolchain`); configuring stops with that command when `xcrun -sdk macosx metal --version` fails. `macos/tests/headless/run.sh <scene> <tag> <build dir>` takes the build folder as its third argument (default `build/macos`). It builds `d3d9metal/libd3d9metal.dylib` and `d3d9metal.metallib` (from `d3d9metal/shaders/*.metal`) beside it; at run time the library is found through `$PIRATES_D3D9METAL_LIB`, the app bundle's `Contents/Resources`, then the dylib's folder. The Metal renderer logs to `~/Library/Logs/pirates64/d3d9metal.log` (`PIRATES_D3D9METAL_LOG` overrides) including the list of Direct3D methods it does not implement yet, with counts; `PIRATES_D3D9METAL_SERIAL=1` waits for the GPU every frame. `PIRATES_D3D9METAL_FEATURES=1` lists the fixed-function features the draws use, `PIRATES_D3D9METAL_TRACE=1` logs events once each with counts at exit (pixel shaders with hash, render targets, depth formats, `StretchRect` paths, fog combinations on translated shaders; `=draws` adds a line per draw), `PIRATES_D3D9METAL_SKIP_PS=<hash>` drops the draws of one translated pixel shader. State: M5 closed, M6 done, M8 done (DXVK removed from the Mac build); fixed-function 2D and 3D plus the game's vs_1_1/ps_1_1 shaders, translated to MSL at load time and compiled with `newLibraryWithSource`. Generated MSL and what the translator reported about it are cached in `~/Library/Caches/pirates64/d3d9metal/` (`PIRATES_D3D9METAL_CACHE=0` turns the cache off; delete the folder any time; nothing from the game is stored in the repository). Tests: `cmake --build <dir> --target ffkeycheck bmpdiff` then run `ffkeycheck` and compare shots with `bmpdiff a.bmp b.bmp [--mask x,y,w,h]`.
