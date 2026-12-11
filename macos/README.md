# macos/

Mac-only pieces of the native macOS (arm64) build; plan: `docs/features/macos_port.md`.

- `d3d9metal/`: our own Direct3D 9 on Metal (`libd3d9metal.dylib`, exports only `Direct3DCreate9`; plan in `docs/features/macos_port.md`, "Metal backend"). The default renderer (`-DPIRATES_MAC_RENDERER=metal`).
- `dxvk-macos.patch`: the other renderer, selectable with `-DPIRATES_MAC_RENDERER=dxvk` and kept for development comparisons: DXVK v3.2.1, d3d9 only, built natively on macOS arm64 against MoltenVK (Apple clang, SDL3 window system, `DXVK_WSI_DRIVER=SDL3`). Apply with `git apply macos/dxvk-macos.patch` in a DXVK v3.2.1 checkout with submodules (`git clone -b v3.2.1 --recurse-submodules https://github.com/doitsujin/dxvk`).
- Meson options used (as the Linux Dockerfile's DXVK block, plus a Homebrew prefix): `meson setup b --buildtype=release --prefix=<prefix> --libdir=lib -Dnative_sdl3=enabled -Dnative_sdl2=disabled -Dnative_glfw=disabled -Denable_d3d8=false -Denable_d3d9=true -Denable_d3d10=false -Denable_d3d11=false -Denable_dxgi=false`, then `ninja -C b install`. The spike used the Homebrew prefix `/opt/homebrew`, with SDL3, MoltenVK 1.4.2 and vulkan-loader 1.4.363 from Homebrew.
- `deps/build-deps.sh` builds the prebuilt libraries (SDL3, FFmpeg, vkd3d-shader, MoltenVK, Vulkan loader) into `third_party/macos-arm64/`. DXVK is not among them: `build.py --mac` runs `deps/build-deps.sh dxvk` only for the DXVK renderer, which builds it from the pinned commit + this patch into `build/macos-deps/dxvk`, rebuilding only when the patch, the pin, the recipe or SDL3 changes (first build needs network, git, meson, ninja, glslang).

## Build and run

Needs an Apple Silicon Mac, Xcode with its Metal toolchain (`xcodebuild -downloadComponent MetalToolchain`), Homebrew `bison`, and the game's assets from your own install (a folder with `Assets/Pak0.FPK`).

```sh
python3 build.py --mac                                   # Metal renderer (the default) -> build/macos/pirates64
BUILD_DIR=build/macos-dxvk CMAKE_ARGS=-DPIRATES_MAC_RENDERER=dxvk python3 build.py --mac   # DXVK renderer, for comparisons -> build/macos-dxvk/pirates64
macos/run.sh                                             # run build/macos; BUILD_DIR=build/macos-dxvk macos/run.sh for the DXVK build
```

`macos/run.sh [options]` is the development launcher (not an app bundle): it sets the renderer's environment, enters the game folder and runs `pirates64` with your options. Game folder: `PIRATES_GAME_DIR`, else the current directory if it has `Assets/Pak0.FPK` (`run.sh` defaults it to the repository root), else `GameFolder` in the config, else a folder picker. Settings and saves are in `~/Library/Application Support/pirates64/` (`Config.ini`, `KeyMap.ini`, saves). `SDL_AUDIO_DRIVER=dummy` mutes a run. `PIRATES64_DEBUG=1` prints the launcher's debug output.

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

Environment (also see "Renderer option"): `PIRATES_GAME_DIR`, `PIRATES64_DOCUMENTS` (moves the saves folder; the config goes in its parent), `SDL_AUDIO_DRIVER`, `PIRATES64_DEBUG`, `DXVK_LOG_PATH` and `DXVK_SHADER_CACHE_PATH` (DXVK build only), the `PIRATES_D3D9METAL_*` variables (Metal build, below). Window size, full screen mode, render scale and the rest are in `Config.ini` and the Options screen. Scripted scene runs: `macos/tests/headless/run.sh <scene> <tag> [build dir] [seed]`.

## Building

`python build.py --mac` prepares the engine working copy `build/gamebryo/src` (port.py prepare, the Linux patch, the macOS patch) and records a hash of its inputs (those patches and the two scripts) in `build/gamebryo/src.stamp`; when the hash differs, or there is no stamp, it prints a `working copy is stale` line and re-prepares (any hand edits in `src` are lost; save them first with `enginepatch.py save-mac`). Extra arguments go to the build tool; `CMAKE_ARGS` adds cmake options, `-DPIRATES_MAC_DEPS=<dir>` moves the third-party prefix). `macos/CMakeLists.txt` is the Linux build's (`linux/CMakeLists.txt`) with Apple clang, arm64, deployment target 12.0 and `PIRATES_MACOS`; both include `linux/common.cmake` and build `linux/winshim`, `d3dx`, `miles` and `bink` as they are (their CMake files branch on `APPLE` where ld64 differs). `compat/pirates_macos.h` is the force-included prefix header (it includes `linux/compat/pirates_linux.h`). Prerequisites: Homebrew `bison`, `macos/deps/wine-headers.sh`, the libraries under `third_party/macos-arm64/<SDL3|ffmpeg|vkd3d-shader|moltenvk|vulkan-loader>/{include,lib}`, and, for the DXVK renderer only, meson, ninja and glslang for DXVK (built into `build/macos-deps/dxvk`; `-DDXVK_PREFIX=<dir>` through `CMAKE_ARGS` overrides) (a missing one is taken from Homebrew's prefix for headers and dylibs).

DXVK's log and shader cache: unless `DXVK_LOG_PATH` / `DXVK_SHADER_CACHE_PATH` are set (`run.sh` sets the log path to the build folder for a DXVK build), the game puts them in `~/Library/Logs/pirates64/` and `~/Library/Caches/pirates64/dxvk/`.

## Renderer option

`PIRATES_MAC_RENDERER` is `metal` (the default) or `dxvk` (development comparisons only):

```sh
python build.py --mac                                                                       # Metal, build/macos
BUILD_DIR=build/macos-dxvk CMAKE_ARGS=-DPIRATES_MAC_RENDERER=dxvk python build.py --mac     # DXVK, build/macos-dxvk
BUILD_DIR=build/macos-dxvk macos/run.sh      # BUILD_DIR defaults to build/macos in both
```

It is a cmake cache variable: a build folder keeps the renderer it was first configured with, so flipping the default does not change a folder made earlier (an old `build/macos` configured when DXVK was the default stays DXVK). `build.py --mac` reads the folder's `CMakeCache.txt`: with no `-DPIRATES_MAC_RENDERER` it builds what the folder has and prints a note when that is not Metal; with a `-D` that differs it stops. To switch, use a new folder or delete the folder's `CMakeCache.txt`. `macos/run.sh` sets the MoltenVK, Vulkan loader and DXVK environment only when the folder is a DXVK one, and `macos/tests/headless/run.sh <scene> <tag> <build dir>` takes the folder as its third argument (default `build/macos`). Use a build directory of its own for each. `metal` needs no DXVK, MoltenVK or Vulkan loader, but needs Xcode's Metal toolchain (`xcodebuild -downloadComponent MetalToolchain`); configuring stops with that command when `xcrun -sdk macosx metal --version` fails. It builds `d3d9metal/libd3d9metal.dylib` and `d3d9metal.metallib` (from `d3d9metal/shaders/*.metal`) beside it; at run time the library is found through `$PIRATES_D3D9METAL_LIB`, the app bundle's `Contents/Resources`, then the dylib's folder. The Metal renderer logs to `~/Library/Logs/pirates64/d3d9metal.log` (`PIRATES_D3D9METAL_LOG` overrides) including the list of Direct3D methods it does not implement yet, with counts; `PIRATES_D3D9METAL_SERIAL=1` waits for the GPU every frame. `PIRATES_D3D9METAL_FEATURES=1` lists the fixed-function features the draws use, `PIRATES_D3D9METAL_TRACE=1` logs events once each with counts at exit (pixel shaders with hash, render targets, depth formats, `StretchRect` paths, fog combinations on translated shaders; `=draws` adds a line per draw), `PIRATES_D3D9METAL_SKIP_PS=<hash>` drops the draws of one translated pixel shader. State: M5 closed, M6 done (Metal is the default); fixed-function 2D and 3D plus the game's vs_1_1/ps_1_1 shaders, translated to MSL at load time and compiled with `newLibraryWithSource`. Generated MSL and what the translator reported about it are cached in `~/Library/Caches/pirates64/d3d9metal/` (`PIRATES_D3D9METAL_CACHE=0` turns the cache off; delete the folder any time; nothing from the game is stored in the repository). Tests: `cmake --build <dir> --target ffkeycheck bmpdiff` then run `ffkeycheck` and compare shots with `bmpdiff a.bmp b.bmp [--mask x,y,w,h]`.
