# Feature and fix decisions (user)

Read with `widescreen.md`, `alt_tab.md`, `controls.md` in this directory: these answer their open questions.

## 2026-11-13

**The deliverable**: "x64 + with alt-tab fixed + widescreen fixed (and modern resolutions added!) + WASD controls".

**Build target**: x64 only; no 32-bit modern stepping stone ("Yeah fuck that, let's do x64"). The first run and
all testing are `pirates64.exe`.

**Packaging**: "a quick drop into game dir kinda deal": the release is unpacked into the player's existing
install and run from there; it uses that install's assets. **Flat, straight into the game's root folder**: no
subfolder, no launcher ("this shit is confusing and that's a kludge solution. Cut it. Let's just drop into the
folder, I don't care if it messes up the original"). DXVK's DLL is then renamed so the original keeps working
("we could just rename the d3d9 dll so we're nice to the og game"): it ships as `d3d9x64.dll`, which the modern
x64 build imports through its own import library (`third_party/d3d9x64/d3d9x64.def`). `Config.ini` is written in
the game folder (fallback: the original's My Games location, as `Config64.ini`); saves stay in My Games. The PDB
ships ("Yes we can ship the pdb"; `--no-pdb` leaves it out).

**The release artefact**: one self-contained `.7z` with every dependency in it ("has all the dlls / deps / miles
shit in it, extract into game folder, launch pirates64, play"), produced by `build.py` as in the user's other
projects. Implemented in as2's shape: `python build.py -b` builds and packs `release/Pirates64.7z`; plain
`python build.py` packs what is built; `--dev` only builds
(`checks/lanes/packaging.md`).

**Features are built now**, alongside the build and quality work, not after the first run ("Why don't we do the
three features now? Overlapping the other crap so we're done faster").

**Widescreen**
- Any aspect ratio, ultrawide included; no 16:9 bool ("it should work with all aspect ratios / ultrawide").
- Authored 4:3 scenes on wide displays: cap the aspect per scene. Yes.
- Pillarbox bars: black. Yes.
- HUD anchored to screen edges: later, not in the first deliverable. **Superseded the same day** after he played at
  2560x1440: "we really gotta fix the UI aspect ratio, especially the floating elements on the sailing view.
  1. city names aren't on the edges (they're 4:3). 2. the wheel / visual numpad aren't on the edge. shit like that".
  Edge-anchored groups go to the real edges; centred elements stay; one `Config.ini` key, `[Modern] HudAnchor`
  (1 default, 0 the centred 4:3 HUD).
- In black-barred scenes the HUD sits "at the edge of visible, so if it's black-barred then yes, inside the scene".
- Ultrawide: "Capping at 16:9 makes sense": the HUD panels anchor to a centred 16:9 box on screens wider than 16:9.
  The off-screen city names point at the world and use the true screen border.
- The world map page: "Wider IMO": a wider view of the sea on a wide screen, not a 4:3 parchment with bars.
  **Parked** later the same day: "IDK about the map, to be honest. I really just want to finish this up and test".
  The code stays behind `WIDESCREEN_WIDE_MAP` (render/Widescreen.h), off: the map page is the centred 4:3 chart.
- Authored scenes: first "I wouldn't widen those" (4:3 with bars), then, after seeing the uncapped shipwright dock,
  "what's wrong with keeping shit like this 16:9? I don't see any problems there", and finally "Just make all that
  3d crap 16:9 who cares": every authored 3D set (town scenes, duels, dance, cutscenes, the shipwright) is shown up
  to 16:9, a centred 16:9 picture with black bars on a wider screen. The per-scene cap table is dropped. 2D
  paintings and movies keep their 4:3 bars; the sailing / battle / sneak views stay full width at any aspect.
- The keypad's labels over its icons are the original's look (the render oracle: identical to 0.1 px): unchanged.

**Alt-tab / display**
- Ship DXVK's `d3d9.dll` beside the exe ("slapping DXVK on it and calling it a day"); no D3D9Ex, no DX11.
  Shipped as `d3d9x64.dll` (Packaging above).
- d3d9 is linked statically in the modern build ("do it properly for our modern build"). On x64 the import is
  `d3d9x64.dll` (DXVK), so there is no fallback to the system copy: without a Vulkan 1.4 driver the game does not
  start its renderer.
- Gamma slider where the gamma ramp cannot work (windowed / borderless): disable it. No gamma render pass.
- While the window is not focused: keep drawing normally ("Keep drawing at 60fps who cares"): no throttle, no
  stop. (The original pauses game time and audio on deactivate: that stays.)
- Cursor clipped to the window: on by default ("this is an immersive game"), with an ini setting to turn it off.
- An application manifest ("declare DPI crap, segmentheap and so on"): per-monitor v2 DPI awareness, the segment
  heap, Windows 10 / 11 as the supported OS, long paths, asInvoker (`pirates.manifest`). No UTF-8 code page: the
  game's strings stay ANSI.
- Which monitor ("Monitor choosing config should be added yes"): `[Modern] Monitor` (0 primary, N the N-th: primary
  first, then left to right, top to bottom); also an options-page row when there is more than one, after a restart.
- A resizable window ("window resize would be nice. Make it a thing"): in windowed mode the back buffer follows the
  window's size when a drag ends or it is maximised; the size is saved as the resolution; minimum 640 x 480. The game
  is frozen during the drag.

**Crash reports** ("dump the stacktrace too"): a minidump and a text report (exception, registers, the crashing
thread's symbolised call stack from the shipped PDB, modules, system, build id) beside the exe, or in %TEMP%, then a
message box naming them (`platform/CrashHandler.cpp`).

**Icon and version** ("time to fix"): the original's icon as a file in the repo, not extracted at build time ("fragile.
Grab the icon": `src/res/pirates.ico`); a version resource whose text carries the build id `<date>-<commit>` as the
release archive is named (`src/res/pirates.rc`, `tools/modern/stamp_version.ps1`).

**Settings in the options page** (the config-only ones: `ClipCursor`, the gameplay fixes): "If it's easy to build
it in the UI do it, if not, config will do for now". Built: a "Confine Mouse to Window" check box in Video
Settings, and a "Gameplay Fixes..." row opening a message-box list that toggles each fix (no new widget code).
Both apply at once and are written to `Config.ini` when the page closes.

**WASD on the map**: W A S D scroll and E / Q zoom the pause menu's map page ("if it's hard we can cut it but
that'd be nice"); built as a `[Map]` group the map page applies itself in the WASD scheme.

**Controls**
- A numpadless WASD scheme, toggleable, numpad remains the default. The proposed layout is accepted, including
  quick save on Shift+K and arrival load on Shift+R.
- Enter on leave-only screens (2026-11-13), after players reported the screen "freezing" when talking to the
  barmaids (the villain summary her rumours open closes only on Escape or the sword, never on Enter, as in the
  original): "Enter should close appropriate dialogs yes." Built under `PIRATES_MODERN` for the screens whose only
  action is to leave them (`checks/dismiss_keys.tsv`; `docs/features/controls.md`, "What dismisses what").

**Fixes to the original's bugs** (three classes; `STYLE.md` has the rule, `changelog.txt` lists every one)
- Invisible fixes (crashes, out-of-bounds, leaks): always on.
- Fixes that change only what is seen or heard: always on ("all of them should be fixed").
- Fixes that change how the game plays: **on by default, each with its own `Config.ini` key to turn it off**
  ("we do on by default, but having options to turn shit off would be nice"): `<Key> = 0` in the `[Fixes]` group
  gives the original's behaviour back at that one place. Each documented in `changelog.txt` through the
  `/changelog` skill, with its key.
- Sneak music timers: fix (always on). World generation's dead treasure-temple branch: fix (a gameplay
  fix: on, with a key). The distance function's wrong branch: fix (the same); **dropped** later the same day, below.
- `SurfDistance`: stays a toggle, like the other gameplay fixes ("Could make it a toggle, whatever"); confirmed after
  the bug-fix audit: "Leave it as a toggle, the sound might be unfamiliar for people".
- The duel riposte's two difficulty tests: do not fix. The escort copying the flagship's battle damage: leave
  ("seems intended").

**After the bug-fix audit** (checks/bugfix_audit.tsv; NOTES 2026-11-13, "user decisions on fixes")
- The distance function's read past the sine table (`GetAxisAlignedDistance`, core/Angles.cpp): "Mathematically
  right lol. Could be a toggle". A gameplay fix, `SineTableEnd`, on by default: the last table step (the last 0.35
  degrees before a cardinal heading) interpolates to the sine of a quarter turn, smooth, and exactly the length at
  the cardinal heading. `SineTableEnd = 0` gives the original's arithmetic back as it is before any sound has played
  (the int past the table read as 0: a sawtooth of +/-0.8%, exact at the cardinal by accident; the original drifts
  with a sound counter once sounds have played, which nothing reproduces). Replaces the lead's provisional "A,
  reproduce" in every build.
- The distance function's wrong branch, `AxisDistance`: "OK, I agree": **dropped** (enum, key, options line,
  changelog bullet). Measured to do nothing: every caller folds the heading into the first quarter turn, so the
  branch it fixed is never reached (worldgen, monthly, save and 5 sailing scripts identical with it on). A stale
  `AxisDistance` line in a `Config.ini` is ignored.
- Treasure temples, `TreasureTemples`: "Yes on by default". Kept on. The path it switches on was read end to end:
  the temple's flat ground is rebuilt after a save and reload (the audit's worry did not hold); a temple could land
  on a town's own cell, now prevented (NOTES). Its look in game is for the user's test.
- Terrain streaming cells: "How about we make it done properly? i.e. no races and no memory leaks". The cell pool's
  entries are reused without a data race between the streaming thread and the main thread (`PIRATES_BUGFIX`,
  terrain/LandscapeStreaming.cpp; NOTES has the threads and locks). Invisible: no changelog bullet.
- The spyglass picture's lighting in message boxes (one light, not one more every frame): "Keep our fix yes. Could
  be a setting idk". Kept, always on; no setting for now. A setting giving the original's brighter look back is a
  possible later option.
- The main menu's version line with the build id ("Version 1.0.2.0 (date-commit)"): "Yes it's fine". Kept.
- `SurfDistance`: "Leave it as a toggle, the sound might be unfamiliar for people". Kept as a gameplay-fix toggle,
  on by default.
- A second new career in one session keeping the first world's flat spots (levelled ground under every village,
  mission, haven and settlement, and temple): "That's not something we should replicate". Fixed, always on
  (`PIRATES_BUGFIX`, sailing/WorldLocations.cpp InitializeWorld): a new world's flat spots start empty, as in a fresh
  process. The levelled ground also reaches play near a stale spot (land battle and landing-party ground heights);
  the first career of a session is untouched (NOTES 2026-11-13, "flat spots on a second new career").
- The terrains still loaded when the next career starts (they stay loaded through the main menu) keeping the old
  world's levelled ground and missing the new world's: "Flat spots: yes reload". Fixed, always on (`PIRATES_BUGFIX`,
  terrain/LandscapeConfig.cpp UnloadTerrains, called by InitializeWorld and by PrepareTerrains when a load replaces
  the list): they are dropped and read from their files again when streamed in, so the ground is the same as in a
  fresh process. The places' flat spots that a load rebuilds half a cell off (and the three extra ones for the fixed
  places) were not asked to change and stay as the original has them (NOTES 2026-11-13, "flat spots: loaded terrains
  read again").

**Screen captures and scene fades** (after playing 0.1.1 at 2560x1440)
- The 1024x1024 screen-copy target: "Yes that could be fixed". Frame captures (the scene cross-fade, the SNAP
  pictures, the villain-quest snapshot) are taken at the back buffer's size under `PIRATES_MODERN` (an engine
  allowance for non-power-of-two render targets, docs/engine_changes.md 17); the 512x512 glow and reflection targets
  stay as they are.
- Told that town card -> tavern / shipwright / merchant is a hard cut in the original too: "Add them anyway yes".
  `PIRATES_MODERN` scene fades with the original's own cross-fade, 1 s, both ways, only where the original has no
  fade (the governor keeps its 2 s); `[Modern] SceneFades` (1 default, 0 the original's cuts).
- Later the same day: "These fades are *way* too slow (the ones we've added). Make them really quick. Even the
  governor speech fade is way faster than these". Scene fades last 0.25 s; the original's own fades keep theirs.

**WASD keypad faces without digits** (2026-11-13)
- After the outlined labels over the painted digits: "ship an alternate set of 'clean' buttons ... which you obtain
  by doing a bit of photoshop on the originals ... then we draw the 'clean' digits onto them! (we won't need the
  harsh borders and shit, we can make it look aesthetic like the originals?)". Built: the eight faces without digits
  ship as `pirates64_assets\keypad_*_wasd.tga` (scripted, `tools/assets/clean_keypad.py`), drawn in the WASD scheme
  only; the bound key in the digit's place, gold with a soft shadow like the digits; the original faces are untouched
  (the numpad scheme and the original exe keep them).
- On the first set: "Almost, the icons w the text overlapping kinda got mangled ngl". The covered icon pixels are
  reconstructed from real art (exact undo of the digit, mirror-image donors), inpainting only for what nothing else
  covers. The look is the user's to sign off before commit.

**Sharp text** (2026-11-13, for 0.2.0; docs/features/fonts.md)
- "if we could somehow make the font sharper"; on the method: "Isn't this a good usecase for good old 'slap it into a
  GAN'? Or just trace it by hand idc."; "We should do the fonts for the release tho."
- Built: the five fonts the game loads ship again at 4x (2x for the 1024-wide ones) as
  `pirates64_assets\fonts\<fnt name>_hd.dds` with mipmaps, made from the original textures by
  `tools/assets/font_hires.py` (GAN upscale of the glyphs' shapes; the main font's shadow and shade re-made from the
  original's; the Capt Kidd gold kept from the original). The layout is the original's to the bit (the .fnt is
  unchanged); a missing file gives the original texture. The candidates (GAN models, potrace trace, GAN + trace) are in
  build/font_hires/; the look is the user's to sign off.
- The user supplied the Captain Kidd TTF (the shareware demo: A-Z, small-capital a-z): used as a reference only, not
  shipped; whether anything rendered from it ships is the user's call.

**Texture filtering** (2026-11-13, for 0.2.0)
- "can we enable 'proper' filtering (you know, use aniso and shit too)? Should be fairly easy to add to stuff aye?"
- On the setting: "Ye we could make it an options thing. Theres a trilinear checkbox in engine but you know thats
  ancient shit. It should be a proper filtering kind of switch yk, choose between all those options".
- Built: anisotropic minification for the world's mipmapped textures in the engine (docs/engine_changes.md 18), not
  DXVK's `d3d9.samplerAnisotropy` (which reaches every sampler: HUD, render targets, the screen flash). Options,
  Video Settings: "Texture Filtering" (Bilinear, Trilinear, Anisotropic 2x / 4x / 8x / 16x, applied at once) replaces
  the Trilinear Filtering check box in the modern build; `[Modern] TextureFiltering` (0, 1, 2, 4, 8, 16), default 16
  also when an older Config.ini says TrilinearFiltering = 0; TrilinearFiltering is still written (0 for Bilinear
  only). The original's switch turned out never to take effect (engine_changes.md 18), so Trilinear is the original's
  look; Bilinear is our choice (one mip level per pixel, POINT mip filter, where the original's dead code would have
  turned mipmaps off): the user's to confirm.

## 2026-11-14: ship hail time

A player (Lock) asked for the ship text at sea to be slowed down, centred below the ship and easier to read on dark ships. User: "Time to make a setting for the length? I think this is the only qol reasonable here imo". Built: `[Modern] ShipHailTime` (percent of the original's 40 frames per line, 100 to 400, default 100) and the options row "Ship Hails" (Normal / Slow / Slower / Slowest = 100 / 150 / 200 / 300). Only the time each line is shown grows; the hail shouts keep their frames and the blank between lines its 13 frames. Position, colour and outline are left as the original's.

## 2026-12-08: names with the controller

ratherDashing (PR #1) plays on a Steam Deck and asked for best-in-class controller support; the names (the captain's, a ship's) were the last thing that needed a keyboard. Built: a letter grid on the name screens while the controller is in use (gamepad.md D59 to D62), and on Linux SDL's text input only during a name entry, so Steam's on-screen keyboard is asked for at the name field and not at launch (D63). `[Modern] SteamKeyboard` (default 1; 0 never asks for the on-screen keyboard) is the switch if Steam's keyboard misbehaves. Not tested on a Deck: nothing depends on Steam's keyboard appearing.

## 2026-12-08: controller bindings and the pad's reading

From the controller research for the Steam Deck ("best in class"). Built (gamepad.md D67 to D79): every keyboard order of the land battle on the pad, with LT as Shift and RT as Ctrl; **retreat on B with a Yes / No question** (ratherDashing's choice; No first); the sea battle's zoom on the triggers and its sails on the d-pad; quick save / quick load on Back held with LB / RB; the dead bindings removed; presses shorter than a frame kept; a radial 0.2 dead zone for steering and walking while menus and the duel keep the old threshold; a rumble strength and short rumbles in the duel, dance, land battle, sneak and at sea; Nintendo pads optionally read by label; paddles and the touchpad's click given defaults; the player's own `gamecontrollerdb.txt` read. Prompts no longer flip to the keyboard's on a mouse move (trackpads and gyro send them): only a key, click or wheel does.

Left open: the helm has three positions a side in the original, so a smaller dead zone does not make steering proportional (a change to the sailing and sea battle code if wanted); no quick load on a paddle and nothing on Share (defaults chosen to be safe); whether Back opening the map on release (the price of the Back chords) feels right on the Deck. None of it has been on a real pad: scripted runs only.

## 2026-12-08: controller settings

The settings the controller work added (the dead zone's size and shape, the rumble's strength, Nintendo pads by label, the dance's and the duel's timing, Linux's Steam keyboard) were globals with no key read and no row. Built (gamepad.md D80 to D83): all read from and written to Config.ini's `[Modern]` group, and a "Controls and Timing" page off the options' main list (the main list's Vibration row moves there; the timing rows are there with the controller off too). An old Config.ini's `GamepadDeadZone = 0.375`, which every file held whether chosen or not, reads as the new 0.2; another value is kept. No descriptions under the rows: the options page has no place for them.

## 2026-12-08: native macOS

User: "We want to have this repo build both a native macos and the current targets it supports. We should build and code based on target OS." The tree gains a native macOS arm64 build (Apple clang, CMake) next to the matching and modern Windows builds; the Windows builds keep their stack (D3D9 + DXVK, Miles 9.3, Bink). OS-specific code is selected by target OS (`PIRATES_MACOS`). Taken in discussion the same day: audio through our own `mss.h` on miniaudio (not OpenMiles: GPL-3.0), Bink 1 movies through FFmpeg. Decided the same day: the macOS renderer is Metal directly, not SDL_GPU (Windows keeps D3D9 + DXVK, so nothing shares a renderer; SDL3 stays for window, input and timers) (a Gamebryo `NiMetalRenderer`, shaders translated at load time from the player's vs/ps 1.1 sources). Also decided the same day: Steam assets are taken as identical to GOG's; the binary is arm64 only for modern macOS (no Intel, no universal); the ocean's `.fx` effect (`TOceanWaterEMBM_11`, the default water) has its HLSL vertex shader and effect states translated at load time rather than switching to the simpler NSB ocean. Plan: `macos_port.md`.

Later the same day (macOS): the player supplies the assets from the Windows version and selects their folder (how: config file or first-run picker, open); the store they came from does not matter, so no Steamworks on macOS; the app is signed with the user's Developer ID through Xcode; the minimum macOS is the oldest that runs on Apple Silicon (macOS 11). Then decided: the asset folder is chosen by a first-run folder picker whose result is saved to the config (editable by hand); config and saves go in `~/Library/Application Support/`; no submodules, with miniaudio and stb_image checked in as source and SDL3 plus a Bink-only FFmpeg checked in as prebuilt arm64 libraries with their build script; no fast-math on macOS (`-ffp-contract=off -fno-math-errno`); Mac 3D audio follows the original's Fast 2D formulas, not Miles 9.3's.

Then decided, implementation (user, 2026-12-08): a shared (all-target) change is allowed if the Windows builds still build and behave identically and the gate still passes, otherwise it goes under `#ifdef PIRATES_MACOS` (cl 13.10 has no `char16_t`, so `WideString` needs a typedef all three toolchains accept); Mac engine code (`NiMetalRenderer`, the POSIX `NiSystem` layer, the NSB loader) lives in a separate tracked folder of new files added on top of Gamebryo, `third_party/gamebryo-1.2.2/macos/` (path chosen by the agent), so `port.patch` stays a diff of the engine and takes only small hooks; `PIRATES_MACOS` also defines `PIRATES_MODERN` and `PIRATES_BUGFIX`; display is borderless fullscreen at the desktop resolution only, rendered at full Retina resolution, with a render-scale option, so the Mac mode list is not D3D adapter modes; Mac keyboard conventions (Cmd+Q quits, Cmd acts as Ctrl for the game's Ctrl bindings); Metal from C++ through metal-cpp, with one thin Objective-C++ glue file for the `CAMetalLayer` from SDL; Bink through a small Bink-API shim over FFmpeg, call sites unchanged; the CMake source list generated from `pirates.vcxproj`'s `<ClCompile>` entries plus a small Mac-only list and a Windows-only exclusion list; `python build.py --mac` (CMake, Xcode generator); Mac-only game files in `STYLE.md`'s subsystem folders with a `Mac` suffix, Mac third-party libraries under `third_party/<lib>/macos-arm64/`; no claims rows for Mac-only files; the Phase 0 compile-spike stubs on a throwaway branch, only the error census going into the plan. Verification facts (user, 2026-12-08): no GOG exe, no Windows machine or VM; the only original is the Steam copy under CrossOver 26.3 on the Mac (bottle "Steam", win64), whose exe (sha256 5342209c…, NOTES "Three builds") is the GOG 2007 code under a packer, unpacked at runtime, and does not match the pinned gog hash; no oracle dumps or render captures are checked in. So Phase 0 gets a second spike, "original under CrossOver": (a) the Steam game runs (`cxstart`); (b) dump the unpacked image and check its `.text` against the GOG layout, as the precondition for (c): `dbg.py` breaks at hard-coded GOG addresses (not for decompiling; the port compiles `src/`; the hash check needs a "steam-unpacked" target or an override; decide then); (c) `tools/oracle/dbg.py` under a Windows Python in CrossOver's wine, attached to the unpacked process (breakpoints, WOW64 thread contexts, force-return); (d) whether apitrace's 32-bit `d3d9.dll` wrapper traces under CrossOver. If (c) works, logic verification compares dumps of the Steam game with the Mac build's natively by `tools/oracle/compare*.py`; if not, side-by-side play, cross-loaded saves and listened audio. The gate (`tucheck.py`, cl 13.10) needs Windows and the GOG exe and does not run on this Mac: shared-code changes made from the Mac stay minimal and are flagged for a gate run by whoever has Windows, or kept under `#ifdef PIRATES_MACOS` when in doubt. Details: `macos_port.md` Verification.

No decompiling for the macOS port (user, 2026-12-08): "Don't decompile anything unless absolutely necessary. Use best effort against the current source code." The port works from `src/`; Ghidra / `decomp.py` only as a last resort.

Then, after the Linux port (PR #1) merged (user, 2026-12-08): reuse as much existing code as possible, so the Mac-only source is as small as possible; the Linux port (`linux/`) is the base. This supersedes the earlier items it touches (`macos_port.md` is rewritten to match). **Renderer**: Phase 0 starts with a DXVK test: DXVK 3.1.1 (the version `linux/docker/Dockerfile` pins) built natively for macOS arm64 against MoltenVK, with a patch making `VK_EXT_transform_feedback` optional (D3D11 stream output only; MoltenVK lacks it), drawing through the unchanged `NiDX9Renderer` with the Linux D3DX (`linux/d3dx`: Wine d3dx9 + vkd3d-shader). Go: the Mac draws through D3D9 -> DXVK -> MoltenVK and the Metal phase is dropped. No-go: the Metal plan (`NiMetalRenderer`, shader translators, NSB loader, fixed-function emulation) is the fallback, kept condensed in the plan. Risks named: DXVK native is Linux-targeted (futex/eventfd, loader, SSE on arm64), feature reporting on Apple Silicon (int64, scalarBlockLayout, nullDescriptor, push constants, descriptor indexing via argument buffers), and MoltenVK's minimum macOS may exceed 11 (the macOS 11 decision is re-evaluated after the test). **Audio**: reuse `linux/miles` (own Miles 9.3 `mss.h`, software mixer on one SDL3 audio stream, dr_wav / dr_mp3); miniaudio is dropped. Linux's 3D panning is kept (Miles 9.3-style constant-power, cones, doppler), **reversing the earlier "Fast 2D formulas" decision**: the modern Windows build runs real Miles 9.3 and cannot use Fast 2D, so all modern builds sound alike; in practice the game sends no velocity and z = 0. The milessrc Fast 2D findings stay in the plan as a note for a possible future all-builds fix. **Defines**: `#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS)` at each site where Linux's code is OS-neutral SDL/POSIX code, no new umbrella define; `PIRATES_MACOS` implies `PIRATES_MODERN` and `PIRATES_BUGFIX`; Linux's `_M_X64` definition is not copied for arm64. **Layout**: `linux/` stays; the macOS CMake points into it (winshim, miles, bink, d3dx, compat, `gensources.py`), plus a small top-level `macos/` for Mac-only pieces (CMake, Mac branches and patches, the DXVK patch, packaging, the dependency build script); `Mac`-suffix files under `src/` only for the few truly Mac-only pieces. This replaces "Mac suffix files under `src/<subsystem>`", `third_party/<lib>/macos-arm64/` and `third_party/gamebryo-1.2.2/macos/` (kept only under the Metal fallback); engine clang fixes reuse `linux/gamebryo-linux.patch` through `enginepatch.py`. **Windows headers**: Wine's, as Linux; no `CompatMac.h`; `static_assert(sizeof(DWORD) == 4)` and kin. CLAUDE.md is not updated for Linux. Consequences, no separate decision: the source list is `linux/tools/gensources.py` generalised (the vcxproj-reader and `port.py cmake` items are dropped); `wchar_t` uses Linux's `-fshort-wchar` + winshim CRT wide functions (risk to check in the compile test: libc++ assumes 32-bit `wchar_t`), and the `WideString` -> `char16_t` rewrite is dropped; platform reuses `SdlHost` and `winshim` (the POSIX `NiSystem` layer, thread/atomic/file rewrites, `PiratesUnixPath` and `WindowMac.cpp` are dropped), the Mac deltas being the Vulkan window flag, Cmd as Ctrl, Cmd+Q, `_NSGetExecutablePath`, `argv`, `malloc_size`, `~/Library/Application Support` paths and lock file, and the folder picker (to write); Bink reuses `linux/bink` over an arm64 FFmpeg with the Dockerfile's configure line (`BinkMac.cpp` dropped); still Mac work: bit-exact `X87Single` / `X87Ftol` and a `FastFloatToInt` branch for arm64, cpu_gate / CrashHandler skipped as on Linux, strict FP flags kept (a deliberate difference from Linux's `-ffast-math`); dependencies are built by a native script in `macos/` (Linux uses Docker) and the "no submodules, prebuilt checked in" decision stands; the display decision stands (`SdlHost` already does high-pixel-density desktop fullscreen; the render scale is new work). Phase 0 is now (1) the DXVK test, 1-2 weeks, (2) the compile test with Apple clang on the Linux CMake project, including the `-fshort-wchar` / libc++ and Wine-header checks, (3) the CrossOver original test, unchanged. A macOS release-workflow job comes later (Phase 6). Estimate: about 1.5-2.5 person-months if DXVK works (Mac-only code about 10-14 files, 1,000-1,600 lines), 3-5 with the Metal fallback; confidence about 40%.

Then, after the DXVK test (user, 2026-12-08): (1) the minimum macOS is raised from 11 to 12 (Homebrew MoltenVK 1.4.2's `libMoltenVK.dylib` has `LC_BUILD_VERSION` minos 12.0; every Apple Silicon Mac runs 12): `CMAKE_OSX_DEPLOYMENT_TARGET=12.0`, `-mmacosx-version-min=12.0`; this supersedes the macOS 11 above. (2) DXVK on MoltenVK is the chosen renderer route (the test passed: DXVK 3.1.1 d3d9 builds natively on macOS arm64 with Apple clang 21, meson and SDL3 WSI against MoltenVK 1.4.2 + vulkan-loader 1.4.363 on an Apple M4 Max, and drew fixed function, ps_1_1 and vs_1_1 / vs_2_0 with pixel read-back at ~120 fps; the game's own renderer on it is untested); Phase 5 becomes the small DXVK-integration phase, Metal stays as a condensed fallback only. (3) The DXVK patch is kept in the repo, `macos/dxvk-macos.patch` (10 files, ~78 lines added, 14 removed: `__APPLE__` paths, darwin loader names, portability enumeration, five required features made optional, a zeroed dummy buffer for the null-buffer binds MoltenVK crashes on). MoltenVK lacks transform feedback, depth clip enable, custom border color, robustBufferAccess2, nullDescriptor, geometryShader, shaderCullDistance, depthBounds, logicOp and wideLines. Still untested: null image views, clip planes, MSAA, odd formats, performance. MoltenVK and the Vulkan loader join SDL3, FFmpeg, vkd3d-shader and DXVK in the planned `macos/` dependency script; the `.app` bundles `libMoltenVK` with its ICD json (or links MoltenVK directly) and `libvulkan`. Estimate: the DXVK case, about 1.5-2.5 person-months; confidence about 50%. Open: the signing flow (Phase 6).

Then (user, 2026-12-08): Metal is not a fallback. "Don't implement metal as the fallback for now. If [we] decide to implement metal it will be the primary." DXVK on MoltenVK is the macOS renderer with no fallback planned and no Metal work; if DXVK blockers appear, patch DXVK/MoltenVK and raise a decision with the user rather than switching to Metal. This supersedes the "Metal as the fallback" wording above (the no-go branch, "Metal stays as a condensed fallback only", "kept only under the Metal fallback", the 3-5 month estimate); `macos_port.md` keeps the Metal design notes under "Metal renderer (not planned)".

Then, Phase 0 compile test (user, 2026-12-08): the Wine headers come from the Ubuntu 24.04 (noble) `libwine-dev` 9.0~repack-4build3 `.deb`, extracted at build time by `macos/deps/wine-headers.sh` into `build/macos-deps/wine/include/wine/windows`; not built with widl, not checked in, no Docker. Result of the compile test: Apple clang 21 over the Linux CMake sources compiles 686 of 687 TUs with `PIRATES_LINUX` defined (the one failure, `winshim/crt.cpp`'s `malloc_usable_size`), with the Mac-only prefix-header, intrinsic (`NiD3DUtils.h`, `MathUtil.h`) and `-fshort-wchar` findings recorded in `macos_port.md` Phase 0; nothing was linked.

Then, Phase 1 (build system, 2026-12-08): the macOS dependencies are checked in under `third_party/macos-arm64/` (one directory per library with `include/` and `lib/`, relocatable `.pc` files; 30 MB; built by `macos/deps/build-deps.sh`), not `third_party/<lib>/macos-arm64/`. MoltenVK comes from the official `v1.4.2` release tarball (sha256-checked, thinned to arm64, ad-hoc re-signed), not built from source (that needs full Xcode). `widl` is built from Wine 9.0 source (`tools/widl` only) with the one-line `macos/deps/wine-widl.patch`, since Wine's configure refuses ARM64 without a PE cross-compiler. FFmpeg is built shared (the Dockerfile's Bink-only line plus `--disable-avdevice --disable-avfilter`). The shared CMake parts live in `linux/common.cmake`, used by both `linux/` and `macos/`.

Then, Phase 2 (portability, 2026-12-08): macOS saves go in `~/Library/Application Support/pirates64/Documents` (mirroring Linux's `$XDG_DATA_HOME/pirates64/Documents`) and the single-instance lock file in `$TMPDIR/pirates64-<name>.lock` (fallback `/tmp`). On arm64, `FastFloatToInt` uses `vcvtns_s32_f32` (round-to-nearest-even, like `cvtss2si`, `0x80000000` for NaN and out-of-range), `X87Single` is `(double)(float)v` and `X87Ftol` returns 0 for NaN and outside [-2^63, 2^63), else the low 32 bits of the truncated `long long`. No new save-struct size asserts: the existing `_check_size_*` cover every raw-saved struct.

Then, macOS Phase 3 (platform, 2026-12-08): the macOS config is always `~/Library/Application Support/pirates64/Config.ini` (no `Config.ini` next to the game). The game folder is looked up in this order: `PIRATES_GAME_DIR`, the current directory if it has `Assets/Pak0.FPK`, `[Modern] GameFolder` in the config, then a folder picker whose result is saved to the config. Interim: the Mac window is created without `SDL_WINDOW_HIGH_PIXEL_DENSITY`, so the game renders at point size and the compositor upscales; this departs from the Display decision's full Retina resolution until the render scale (pixel to point in `SdlPlaceWindow`, mouse and swapchain scaling) is done.

## 2026-12-08 (macOS): DXVK is built at build time, not checked in

User: DXVK, the only library we patch, is no longer checked in prebuilt. `python build.py --mac` builds it from the pinned v3.1.1 commit + `macos/dxvk-macos.patch` into `build/macos-deps/dxvk`, cached by a hash of commit, patch, recipe and SDL3. Why: the patch is then the single source of truth (no binary that can drift from it), and Linux already builds DXVK from source (in Docker). SDL3, FFmpeg, vkd3d-shader, MoltenVK and the Vulkan loader stay prebuilt in `third_party/macos-arm64/`. Reverses "prebuilt checked in" for DXVK only.

## 2026-12-08 (macOS): render scale and the DXVK cache key

The Mac renders at the full Retina backing resolution by default, with `[Modern] RenderScale` (default 1.0, clamped 0.25-1.0) to render smaller and let DXVK upscale on Present; this replaces the interim point-size rendering. The DXVK shader-cache version includes the first 12 hex of `macos/dxvk-macos.patch`'s sha256 (`PIRATES_DXVK_KEY`), so a patch change discards caches written by an older patch (stale SPIR-V had kept the grey sea and terrain after the depth-compare fix).

## 2026-12-09 (macOS): a relative `/script=` is the launch folder's

A relative `/script=` is made absolute against the launch directory in `main()` (`linux/winshim/main.cpp`, before any chdir, so Linux's `PIRATES_GAME_DIR` too), rather than recording the original cwd for `HeadlessScript.cpp`: no change to `src/`, Windows untouched. A script that cannot be opened is a script error (exit 3). `shot` paths and `/FXSLOAD` stay game-folder relative.

## 2026-12-09 (macOS): DXVK loads the Vulkan library SDL uses

`macos/dxvk-macos.patch`'s `vulkan_loader.cpp` tries `SDL_VULKAN_LIBRARY` before its own list, so DXVK and SDL's window use one Vulkan library. Before, the list ended at Homebrew's `libvulkan.1.dylib`, and the dev build ran DXVK on that loader instead of the one `run.sh` sets (the "two MoltenVKs" objc warning). The patch hash is part of `PIRATES_DXVK_KEY`, so the DXVK shader cache is discarded once.

## 2026-12-09 (macOS): DXVK log and shader cache in ~/Library

`SetMacEnvironment` (`linux/winshim/main.cpp`) sets `DXVK_LOG_PATH` to `~/Library/Logs/pirates64` and `DXVK_SHADER_CACHE_PATH` to `~/Library/Caches/pirates64/dxvk`, unless the user has set them, instead of the current directory (the player's game folder, or `/` from Finder) and `~/.cache/dxvk`. `run.sh` sets `DXVK_LOG_PATH` itself, so the dev build's log stays in `build/macos`.

## 2026-12-09 (macOS): Direct3D 9 on Metal, our own, replacing DXVK + MoltenVK

User, 2026-12-09: a native Metal renderer. Decided:

- **Our own D3D9 subset on Metal** (`macos/d3d9metal`, `libd3d9metal.dylib`, only `Direct3DCreate9` exported), not `NiMetalRenderer`: the engine, the NSB and `.fx` libraries, Wine D3DX and every game call site stay unchanged; Windows and Linux are untouched. This supersedes the 2026-12-08 `NiMetalRenderer` note.
- **DXVK stays a build option** (`PIRATES_MAC_RENDERER=dxvk|metal`, default `dxvk`) until Metal has parity; then the default flips and DXVK, MoltenVK and the Vulkan loader are removed from the Mac build (M6).
- **Nothing shader-related is checked in.** The backend's own shaders are `.metal` source compiled to a `.metallib` at build time (builders need the Metal toolchain; configure fails with the download command); the game's shaders are translated from the player's install at load time, compiled at run time and cached as generated MSL under `~/Library/Caches/pirates64/d3d9metal/`.
- **Objective-C++ with ARC** for the Metal side (no metal-cpp dependency; ARC for the retain/release the lifetime model depends on); the Direct3D side is plain C++ with Wine's headers, in separate files, because Objective-C's `BOOL` collides with Wine's.
- **Fixed function is a precompiled uber-shader** in the metallib, specialised with Metal function constants, ported from DXVK's fixed-function shaders with attribution (zlib).
- Caps: shader versions exactly 1.1; no MSAA, cube or volume textures; YUY2 refused.

Plan and milestones: `macos_port.md`, "Metal backend (D3D9 on Metal)". CLAUDE.md lines about `NiMetalRenderer` are stale and were not edited.
