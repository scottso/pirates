# Sid Meier's Pirates! on macOS (Apple Silicon)

A native arm64 build of the same `src/` and engine as the Windows x64 build. Plan, decisions and test records:
`docs/features/macos_port.md`.

**Rendering is native Metal.** This build does not use DXVK or MoltenVK, and has no Vulkan loader. The Windows and
Linux builds run Direct3D 9 through DXVK on Vulkan (the first macOS port did too, with MoltenVK turning Vulkan into
Metal). Here `libd3d9metal` (`macos/d3d9metal/`, our own library, exports only `Direct3DCreate9`) implements the
Direct3D 9 calls the game uses directly on Metal. The game and the engine call Direct3D 9 as before; the Windows and
Linux renderers are unchanged.

What is in this folder:

- `d3d9metal/`: the Metal renderer (`libd3d9metal.dylib` and `d3d9metal.metallib`).
- `CMakeLists.txt`: the Mac build. It reuses `linux/` (the Windows-API shim, Miles replacement, Bink on FFmpeg, D3DX).
- `compat/`, `gamebryo-macos.patch`: Mac-only compiler prefix header and engine fixes.
- `deps/`: `wine-headers.sh` (Windows SDK headers, needed to build), `build-deps.sh` (only to remake the prebuilt libraries).
- `run.sh`: launcher for a build tree. `tests/`: unit checks and scripted scenes (`tests/headless/`).

`python3 build.py --mac --app` makes `Pirates64.app` (see "The .app bundle"); for development you run `build/macos/pirates64` through `macos/run.sh`.

## Requirements

- An Apple Silicon Mac. The build is arm64 only; the deployment target is macOS 12.
- Xcode, with its Metal toolchain. `xcrun -sdk macosx metal --version` must work; if it does not, install the
  component with `xcodebuild -downloadComponent MetalToolchain` (configuring stops and prints that command otherwise).
- CMake 3.25 or newer. Ninja is used when installed (otherwise Makefiles).
- Python 3.11 or newer, run as `python3` (`build.py`; the engine step uses `tomllib`). Apple's `/usr/bin/python3` is too old; install a newer one, for example Homebrew's `python@3.12`, and make sure it comes first in `PATH`.
- Homebrew `bison` 3 (`/opt/homebrew/opt/bison/bin/bison`; the system's 2.3 cannot build Wine's shader assembler). Another
  path can be given with `CMAKE_ARGS="-DBISON_EXECUTABLE=<path>"`.
- Wine's Windows headers, fetched by `macos/deps/wine-headers.sh` (needs network, `curl`, `ar`, a `tar` that reads zstd,
  `shasum`). Run it once before the first build.
- SDL3, FFmpeg (Bink only) and vkd3d-shader are checked in as arm64 libraries under `third_party/macos-arm64/`, and the
  Gamebryo 1.2.2 source is checked in under `third_party/gamebryo-1.2.2/`, so a clone needs nothing else. A library
  missing from `third_party/macos-arm64` can be taken from Homebrew with `-DPIRATES_MAC_HOMEBREW=/opt/homebrew`.
- Your own copy of the Windows game (see Game files). No game data is in this repository.

## Building

```sh
macos/deps/wine-headers.sh      # once
python3 build.py --mac
```

`build.py --mac` first makes the engine's working copy in `build/gamebryo/src` (the Windows port patch, the Linux patch,
the macOS patch). It records a hash of those inputs; when they change it prints `working copy is stale` and prepares it
again, which discards hand edits in that folder. It then configures `macos/` with CMake (once) and builds. The output
is `build/macos/pirates64`, with `build/macos/d3d9metal/libd3d9metal.dylib` and `d3d9metal.metallib` beside the build
(the executable finds them through its rpath).

| setting | effect |
|---|---|
| `BUILD_DIR=<dir>` | build folder, relative to the repository (default `build/macos`); `run.sh` reads the same variable |
| `CMAKE_ARGS="<options>"` | extra CMake options, used only when the folder is configured the first time; e.g. `-DCMAKE_BUILD_TYPE=Debug` (the default is `RelWithDebInfo`), `-DPIRATES_MAC_DEPS=<dir>` for another library prefix |
| `-v` | print the full compile commands |
| `-- <args>` | the rest go to Ninja (or make), e.g. `python3 build.py --mac -- -j4` |

`build.py --mac` has no separate debug or release switch: the build type is the CMake one above. A configured folder
keeps its type; delete it (or use another `BUILD_DIR`) to change it.

Unit checks (not built by default; build with the target name, then run the program from the build folder):

```sh
cmake --build build/macos --target keycheck ffkeycheck sm1check stencilcheck statecheck cp1252check msaacheck randcheck bmpdiff
build/macos/keycheck                   # the SDL key table (number pad = arrow block)
build/macos/ffkeycheck                 # fixed-function pipeline keys
build/macos/sm1check [game folder]     # the Shader Model 1 translator; with a folder, also the game's own shaders
build/macos/stencilcheck               # stencil and cull rules through the device (run from the build folder)
build/macos/statecheck                 # state blocks
build/macos/cp1252check                # Windows-1252 text narrowing
build/macos/msaacheck                  # multisampling and supersampling through the device (needs a GPU; run with PIRATES_D3D9METAL_MSAA unset)
build/macos/randcheck                  # the game's MSVC rand and srand (15 bits, a state per thread)
build/macos/bmpdiff a.bmp b.bmp [--threshold N] [--mask x,y,w,h] [--diff out.bmp]   # compare two screenshots
```

There is no CTest suite; each check prints its result and sets its exit status.

## Game files

You need an installed copy of the Windows version of Sid Meier's Pirates! (Steam, GOG or a disc install): the folder
that holds `Pirates!.exe` and `Assets/` (with `Assets/Pak0.FPK`). Copy it to the Mac; nothing is installed or changed
there. The game folder is chosen in this order:

1. `PIRATES_GAME_DIR`, when set.
2. The current directory, when it holds `Assets/Pak0.FPK`.
3. `GameFolder` in the `[Modern]` group of `Config.ini` (see Files).
4. A folder dialog, shown at start. Pick the install folder (or its `Assets` folder). The choice is saved to
   `GameFolder`; a folder without `Assets/Pak0.FPK` is refused and the dialog comes back. Cancelling quits.

`macos/run.sh` sets `PIRATES_GAME_DIR` to the repository root when you do not, so from a clone either put the game's
files in the repository root or set `PIRATES_GAME_DIR`.

## Running

```sh
PIRATES_GAME_DIR=~/Games/Pirates macos/run.sh [options]
```

`run.sh` enters the game folder and starts `$BUILD_DIR/pirates64` with your options (see below). Window mode,
resolution, vertical sync and the other settings are in the game's Options screens; the same values are in
`Config.ini`:

- `WindowMode` (`[Modern]`): 0 window, 1 full screen, 2 borderless full screen. `WindowWidth` and `WindowHeight`
  (`[User Settings]`) are the windowed size, in pixels. The resolution list shows the desktop's pixel size and the
  display's real-pixel modes.
- `RenderScale` (`[Modern]`, 0.25 to 1.0, default 1.0): in borderless full screen the game renders at this share of the
  display's full (Retina) pixel size and the result is scaled to the window.
- `VSync`, `FrameRateLimit`, `TextureFiltering` and `Monitor` (`[Modern]`) are also Options entries.
- `HighResAssets` (`[Modern]`, 0 or 1, default 0; `/HIGHRES` forces it for one run): world textures come from a
  `High Res Assets/` folder in the game folder, built by `tools/highres/build_highres.py`. Options, Video Settings has a High Res Textures check box (shown only when the folder holds textures; it applies at the next start). See
  `docs/features/high_res_assets.md`.
- `HeadphoneAudio` (`[Modern]`, 0 to 2, default 0): 3D sounds are rendered for headphones instead of the stereo pan. 1 is
  Apple's Spatial Audio mixer (HRTF for headphones, and head tracking with AirPods on macOS 12.3 or newer; our own HRTF
  if it cannot open); 2 is our own software HRTF (SADIE II subject D1, `linux/miles/src/hrtf.cpp`) on the ordinary stereo
  output, to compare by ear: no head tracking, no reverb or room, the ambience beds as plain stereo. Music, the interface and
  the movies stay in the head in all modes. Options, Audio Settings has a "3D Headphone Audio" row (Off, Apple Spatial,
  HRTF; it applies at the next start). Off is the default and is the stereo mix as it was. A muted run
  (`SDL_AUDIO_DRIVER=dummy`, the headless runner) stays on the stereo output whatever the setting; the log line
  `pirates64: audio back end: ...` at start names the output in use. See `docs/features/headphone_audio.md`.

### Files

| what | where |
|---|---|
| `Config.ini` (settings, `GameFolder`) | `~/Library/Application Support/pirates64/Config.ini` |
| saved games and other per-user files | `~/Library/Application Support/pirates64/Documents/My Games/<game folder name>/` |
| Metal renderer log | `~/Library/Logs/pirates64/d3d9metal.log` (rewritten each run) |
| translated shader cache | `~/Library/Caches/pirates64/d3d9metal/` (safe to delete; nothing from the game is kept in the repository) |

Nothing is written to the game folder. If `PIRATES64_DOCUMENTS` is set, the saves go there and `Config.ini` goes in its
parent folder.

### Not working, not tested

- The `.app` is ad hoc signed, not notarized (see "The .app bundle").
- Not tried by hand: the folder dialog, real borderless full screen, render scales
  other than 1.0 with a real mouse, multiple monitors and non-Retina displays.
  (Exclusive full screen on macOS is a windowed device; the gamma slider has no effect.)
- Metal parity with the Direct3D 9 reference is checked by scripted scenes (`tests/headless/`); a full playthrough has not
  been done. Known difference from DXVK: far sea at the top of the duel view, which Metal clips as Direct3D 9 does
  (`docs/features/macos_port.md`).
- Direct3D calls the game does not use are not implemented; the log lists any that are hit (`not implemented: ...`).
- Steam features are not present on macOS.

## Command-line options

Options use the game's own Windows syntax: a slash, no dash. They are matched anywhere in the command line, are
case-sensitive and take no space around `=`. `macos/run.sh` passes all its arguments through unchanged. Unknown
options are ignored.

| option | for | what it does |
|---|---|---|
| `/SAFEMODE` | players | Resets the window size to the default (800x600) and writes it to `Config.ini`, for a window that starts off screen or too large. |
| `/R<level>` and `/R<level>:<group>` | debugging | Turns on the game's log ("remarks"). `<level>` is 0 to 3; alone it sets every group, with `:<group>` only the named group. Text goes to standard error when `PIRATES64_DEBUG` is set, otherwise it is dropped. The `Remarks` key of `Config.ini` takes the same syntax. |
| `/headlesstest` | testing | A test run: the window is windowed, the mouse is not clipped, there is no single-instance check, input comes from a script, and the window is hidden. Needs `/script=` to do anything useful. |
| `/script=<file>` | testing | With `/headlesstest`: the text file of timed actions (keys, clicks, pad input, screenshots, `quit`) the run follows; use an absolute path, and no spaces in it (the path is cut at the first space). `run.sh` changes to the game folder first, so a relative path is taken from there (from the launch folder only when you start `pirates64` directly). A file that cannot be opened ends the run with exit code 3. Syntax: `src/platform/HeadlessScript.h`. |
| `/mode=<name>` | testing | With `/headlesstest`: at the main menu, go straight to `duel`, `sneak`, `shipbattle`, `dance`, `landbattle`, `quickstart` or `pedia`. |
| `/seed=<n>` | testing | With `/headlesstest`: a simulated 1/60 s clock and the game's random numbers seeded with `n`, so a scripted run repeats. macOS only: the Linux build has no simulated clock and ignores `/seed=`. |
| `/FXSLOAD="<save name>"` | players | Loads the saved game of that name (as the Load screen names it) instead of showing the main menu. The game reads the name between literal double quotes, so the shell must not remove them: put the whole argument in single quotes, e.g. `macos/run.sh '/FXSLOAD="My Save"'`. Without the quotes the option is silently ignored. |
| `/UPDATE` | debugging | Updates the whole scene (animation, effects, properties) every frame after a scene is built. A leftover of the original's debug build; not used in normal play. |
| `/So<name>`, `/Si<name>` | debugging | Records (`/So`) or plays back (`/Si`) an input log named `<name>`, created in the per-user folder (`Documents/My Games/<game folder name>/`, see Files). The original's recorder is unfinished; do not rely on it. |
| `/BREAK=<n>` | none | Read and ignored (the original's debugger break). |

This is every option the source looks for; `/headlesstest` is also read by the Windows crash handler, which is not part
of this build.

## Environment variables

For players:

| variable | effect |
|---|---|
| `PIRATES_GAME_DIR` | the game folder (see Game files); `run.sh` defaults it to the repository root |
| `BUILD_DIR` | read by `run.sh` and `build.py --mac`: the build folder (default `build/macos`) |
| `PIRATES64_DOCUMENTS` | where saved games go; `Config.ini` then goes in that folder's parent |
| `SDL_AUDIO_DRIVER` | SDL's own: `dummy` turns the sound off |

For debugging:

| variable | effect |
|---|---|
| `PIRATES64_DEBUG` | set to anything: the game's debug output (including `/R` remarks) goes to standard error |
| `PIRATES_D3D9METAL_LIB` | full path of a `d3d9metal.metallib`, tried before the app bundle's `Contents/Resources` and the folder of `libd3d9metal.dylib` |
| `PIRATES_D3D9METAL_LOG` | log file path (default `~/Library/Logs/pirates64/d3d9metal.log`) |
| `PIRATES_D3D9METAL_CACHE` | `0` turns the translated-shader cache off |
| `PIRATES_D3D9METAL_FEATURES` | set: the log lists the fixed-function features the draws used |
| `PIRATES_D3D9METAL_TRACE` | set: the log lists events once each with counts at exit (translated pixel shaders with their hash, render targets, depth formats, `StretchRect` paths, fog); `draws` adds a line per draw |
| `PIRATES_D3D9METAL_SKIP_PS` | hash (hex, from the trace) of a translated pixel shader whose draws are dropped |
| `PIRATES_D3D9METAL_SERIAL` | `1`: wait for the GPU after every frame |
| `PIRATES_D3D9METAL_NOPREWARM` | `1`: no background build of the pipelines in `prewarm.inc` at device creation |
| `PIRATES_D3D9METAL_KEYS` | file: the row of each new fixed-function pipeline is appended (input of `macos/prewarm_cover.py`) |
| `PIRATES_D3D9METAL_MSAA` | `1`, `2`, `4` or `8`: multisample the back buffer and its depth buffer with this count whatever the game asks for (lowered to what the GPU supports; memory and frame time grow with the count). `1` turns multisampling off; `8` is accepted but lowered to the GPU's maximum (4 on Apple GPUs). Unset, the game's Antialiasing setting (Video Settings, 4x by default) decides. At 4x about 0.7 GB of extra colour and depth at 5K, 0.18 GB at 1440p |
| `PIRATES_D3D9METAL_SSAA` | `1`: supersampling in a multisampled pass: every sample is shaded (not only the edges), with the texture detail biased by -0.5 / -1 at 2x / 4x so it follows the pixel; alpha-to-coverage is off then. Off unless set. The game sets it from Config.ini's `[Modern] Supersampling=1` (Video Settings, Antialiasing: "Supersampling 2x" / "4x", from the next start) unless it is already set, in which case the variable wins. Costs per-sample fragment shading, roughly 2-3x the GPU fragment time (about 1.9 ms a frame at 1440p, 4x, on an M4 Max, against 1.1 ms for MSAA 4x) |
| `PIRATES_D3D9METAL_A2C` | `0`: no alpha-to-coverage on alpha-tested draws when MSAA is on (on by default for GREATER / GREATEREQUAL tests without blending; see `docs/features/macos_port.md`, "MSAA") |
| `PIRATES_D3D9METAL_FRAMETIME` | set: frame and GPU times are logged; a value other than `1` is also the path of a CSV file for them |
| `PIRATES_D3D9METAL_STRIPSCAN` | set: scans triangle strips for 0xFFFF indices (a check for the strip-restart case) |
| `PIRATES_D3D9METAL_DUMP_STRETCH` | folder: each `StretchRect` source that has a CPU copy (the movie frame) is written there as `s<n>.raw` |
| `PIRATES_D3DX_RESYNC` | `0`, in a `/headlesstest` run: leave the engine's render-state cache as D3DX's state blocks leave it, as the original does |
| `MTL_DEBUG_LAYER=1`, `MTL_SHADER_VALIDATION=1` | Apple's Metal API and shader validation (set them in the environment of the run) |

## Keyboard

Cmd counts as Ctrl. Cmd+Q quits. Cmd+W is the game's Ctrl+W (the WASD scheme's [Fight] forward-with-Ctrl binding), not
Close: SDL's Cocoa menu has its Close item's key removed (`macos/CocoaMenu.mm`), and its Close All item (Option+Cmd+W,
which closes the window the same way) is removed, so Option+Cmd+W reaches the game as Ctrl+Alt+W. Cmd+H and Cmd+M are
macOS's (hide, minimize).

Tried by hand on 2026-12-12 and working: the number pad (default scheme at sea, in a duel, in a land battle and in the
name field), the WASD scheme at sea, Cmd+W in a duel, Option+Cmd+W doing nothing (the window stays open), and Cmd+Q to
quit. Linux was not tried by hand.

`run.sh` links `KeyMap_WASD.ini` and `pirates64_assets` from `dist/` into the game folder when they are absent. With an
external `PIRATES_GAME_DIR` that puts links into that folder, pointing into this repository (a failed link does not stop
the launch).

## Headless tests

`macos/tests/headless/run.sh <scene> <tag> [build dir] [seed]` plays a scripted scene (`sneak`, `landbattle`, `dance`,
`duel`, `shipbattle`, `mansion`, `seamap`, `intro`, `menus`, `newgame` and others; see the header of that file) with
`/headlesstest /seed=N`, the sound off (`SDL_AUDIO_DRIVER=dummy`) and its own `HOME`, so your settings and saves are not
touched. Headless scenes load `pirates64_assets` (the HD fonts) since 2026-12-12, so shots from before that are not comparable with new ones. Screenshots go to `build/det/<tag>_<shot>.bmp`; compare two runs with `bmpdiff`.

Requirements: `timeout` (not in stock macOS; `brew install coreutils`), and the game's files in the repository root, because the script passes a relative `/script=build/det/...` path and writes shots under `build/det/` in the game folder. `PIRATES_GAME_DIR` must therefore be unset for these runs.

## The .app bundle

`python3 build.py --mac --app` (after the dependencies and tools above) builds the game and then makes
`build/macos/app/Pirates64.app` and `build/macos/Pirates64-macOS-arm64.dmg` (`macos/package/make-dmg.sh`,
which also mounts and checks it). The disk image holds `Pirates64.app`, an Applications shortcut and `README.txt`, the same file as the bundle's: `macos/package/README.txt`,
with the build's date and commit filled in and the keyboard controls taken from `dist/README.txt` (the section between
"Keyboard controls" and "If the game crashes"; configuring fails if either heading is gone, or if a `{PLACEHOLDER}` or
`@NAME@` is left in the result). The same from an existing build: `cmake --build build/macos --target app` (the bundle) or
`--target app-dmg` (bundle and disk image). The image's window (background, icon positions) is `macos/package/dmg`,
made by hand with `make_layout.py` there. It is an arm64 bundle for macOS 12 or later (`LSMinimumSystemVersion`).

Contents (`Info.plist.in`, `bundle.cmake`, `package/`):

- `Contents/MacOS/pirates64`; its only rpath is `@executable_path/../Frameworks`.
- `Contents/Frameworks/`: `libSDL3.0`, `libavformat.61`, `libavcodec.61`, `libavutil.59`, `libswscale.8`,
  `libswresample.5` and `libd3d9metal` (`.dylib`, each file under its `@rpath` install name). Everything else (the
  engine, the winshim, Wine's D3DX, vkd3d-shader, the Miles and Bink replacements) is linked into the executable.
- `Contents/Resources/`: `d3d9metal.metallib` (found through the main bundle's resource path), `KeyMap_WASD.ini`,
  `pirates64_assets/` (the key-pad pictures and `_hd` fonts; `UnixPath` in `linux/winshim/crt.cpp` falls back to
  this folder for those two names), `README.txt`, `THIRD_PARTY_MACOS.txt` and `licenses/`.
- No game data: the game folder is found as for the dev build (`PIRATES_GAME_DIR`, the current directory,
  `[Modern] GameFolder` in `~/Library/Application Support/pirates64/Config.ini`, then a folder picker on the first
  start).

`bundle.cmake` runs at the end of the install: it removes the absolute dev rpaths from the libraries, signs inside out
(libraries, executable, bundle) and fails the build if the executable or a bundled library names a dylib that is
neither a system library nor in `Frameworks`, or keeps an absolute rpath. `-DPIRATES_SIGN_IDENTITY=<identity>` (through
`CMAKE_ARGS`, before the first configure) signs with another identity; the default is `-`, ad hoc. There is no hardened
runtime, Developer ID signature or notarization. The bundle id is `org.pirates64.Pirates64` (`-DPIRATES_BUNDLE_ID=`) and the
name `Pirates64.app`; both are decided (scottso, 2026-12-12).

**Opening a downloaded copy.** Because the app is ad hoc signed and not notarized, Gatekeeper refuses a copy that
came through a browser. On macOS 15 and later: try to open it once, then System Settings > Privacy & Security >
"Open Anyway" (right-click > Open no longer bypasses it). Or remove the quarantine flag:
`xattr -dr com.apple.quarantine Pirates64.app`. A copy you built yourself is not quarantined.

Headless check from anywhere (shots are written relative to the game folder, see "Headless tests"):
`cd / && PIRATES_GAME_DIR=<install> SDL_AUDIO_DRIVER=dummy Pirates64.app/Contents/MacOS/pirates64 /headlesstest /script=<file>`.

The dev build (`build/macos/pirates64`) keeps absolute rpaths into `third_party/macos-arm64` and the build tree.
