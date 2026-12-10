# Lane: packaging (handoff)

The release: one self-contained `.7z`, unpacked by the player straight into their Pirates! folder (GOG, Steam,
retail), then `pirates64.exe` is run from there. User decisions: `docs/features/DECISIONS.md` (Packaging, release
artefact). 2026-11-13.

## How to make it

```
python tools/package/fetch_dxvk.py      # once per machine: DXVK's x64 d3d9.dll + LICENSE -> artifacts/dxvk/<version>/,
                                        # and the DLL as artifacts/dxvk/d3d9x64.dll (the vcxproj copies it next to the exe)
python build.py [-b] [-d] [--no-pdb]     # since 2026-11-13: as2's shape; -b builds first; archive is release/Pirates64.7z
```

- `build.py --package` builds Release|x64 (unless `--no-build`) and runs `tools/package/package.py`, which stages
  `release/Pirates64/` and packs `release/Pirates64-<date>-<commit>.7z` with `C:/Program Files/7-Zip/7z.exe` (as2's
  shape; `-d` stages only). `<commit>` gets `-dirty` when `src/` differs from HEAD (read with
  `git --no-optional-locks`, which never touches the index).
- `tools/package/manifest.toml`: every file, its source, why it is there. The PDB ships (user); `--no-pdb` leaves it out.
  `dist/README.txt` and `dist/THIRD_PARTY.txt` are templates (DXVK version, date, commit, the uninstall list
  generated from the manifest).
- `tools/package/fetch_dxvk.py --latest` re-pins: `tools/package/dxvk.lock.toml` (tag, tarball and DLL sha256; the
  tarball is checked against GitHub's asset digest). Without `--latest` it fetches the pinned version and checks
  both hashes. Pinned: **DXVK 3.2.1**, d3d9.dll sha256 `4dfa7553…9bedb3db`.

## The archive (flat, into the game's root)

```
pirates64.exe                 the game
d3d9x64.dll                   DXVK 3.2.1 x64 d3d9.dll, renamed (the exe's static Direct3D 9 import)
D3DX9_43.dll                  D3DX June 2010 x64
D3DCompiler_43.dll            loaded by name by D3DX (HLSL for the .fx effects)
mss64.dll, mss64midi.dll      Miles 9.3 x64
miles9\                       Miles 9.3 plugins: binkawin64.asi, mss64mp3.asi, mss64ogg.asi, mss64{dolby,ds3d,dsp,eax,srs}.flt
binkw64.dll                   Bink x64
KeyMap_WASD.ini               dist/KeyMap_WASD.ini (controls lane)
pirates64_readme.txt, pirates64_changelog.txt, pirates64_third_party.txt, pirates64_license_dxvk.txt
[dxvk.conf]                   optional: dist/dxvk.conf when the alt-tab lane writes one
pirates64.pdb                 left out with --no-pdb
```

Not in it: anything of the original game, the Gamebryo SDK, a config file, any file named `d3d9.dll` (package.py
fails on one). 21 files, 37 MB, 6.3 MB packed (with the placeholder exe and its PDB of 2026-11-12).

## Decisions and why

1. **DLLs**: flat (user). Our exe and its DLLs share the root with the original. DXVK ships as `d3d9x64.dll` (user:
   "rename the d3d9 dll so we're nice to the og game"), so the 32-bit original's bare `LoadLibrary("D3D9.DLL")` still
   gets the system copy. No other name collides (check below). See "Direct3D 9 as d3d9x64.dll" below. The CRT is static (`/MT`;
   pirates64.exe imports no vcruntime / msvcp). DXVK imports only System32 DLLs and the UCRT API sets (in Windows 10+).
   Every DLL in the package is checked to be x64.
2. **Miles plugins**: `miles9\`, set in `audio/AudioDriver.cpp` (PIRATES_MODERN) and the vcxproj copy step. 9.3 scans
   the DLL's folder and the redist folder for `*.mix/*.asi/*.flt`, not recursively (NOTES 2026-11-13 packaging), so
   `miles` would also have been safe in practice, but `miles` IS the original's `Miles\` folder (case-insensitive):
   our files would be mixed into it, and uninstalling would mean picking them out.
3. **Config** (user): `Config.ini` beside the exe (the original keeps its own in My Games, so the names do not
   collide). Resolved once at start (`ResolveConfigPath`, platform/WinMain.cpp): an existing writable file is used;
   none: a create probe (`CREATE_NEW`, delete-on-close) tests the folder, then the original's
   `My Games\<folder>\Config.ini` is copied in when it exists (resolution, volumes, detail carry over, so no
   benchmark); the game folder not writable: `My Games\<folder>\Config64.ini`, seeded the same way. Silent; a
   remark line (`Config: <path> (...)`) records which. A new config is written in full once the engine is up
   (`WriteConfigFile`, the same place the benchmark writes), so every key of ours appears with its default; with no
   original config the first run is the original's (no file, benchmark, write). Saves, champ.ion, KeyMap.ini, the
   custom folder stay in My Games (`GetUserGameDirectory`, untouched): shared with the original, and the save format
   is unchanged (build.md, on-disk audit). The package ships no config.
   - **Comments in Config.ini are not possible** without changing IniFile: `Parse` drops `;` lines and `Save` writes
     none, so a comment line telling our keys from the original's would vanish on the first save. Our keys are
     `[Fixes]` (own group) and, in `[User Settings]`, WindowMode, ClipCursor (display lane), ControlScheme (controls),
     RegisterSaveFiles, CreateShortcuts (here). A separate group for the feature keys would do it; not done (their
     owners' call).
4. **Start-up writes**: `RegisterSaveFileAssociation` would run on every start of ours (the test is the exe's version
   major < 1, and ours has no version resource) and point `.pirates_savegame` at pirates64.exe; `CreateShortcut`
   puts `Saves.lnk` / `Config.lnk` / `KeyMap.lnk` in the game folder (not the Start menu) when absent. Both off under
   PIRATES_MODERN unless `RegisterSaveFiles = 1` / `CreateShortcuts = 1` (written with 0 on first run; the Config
   shortcut then points at our config). **Mutex**: kept, same name as the original's: the two share saves and the
   flat layout stops the original anyway. **Benchmark**: unchanged; it runs only when the config has no
   WindowWidth, i.e. never when seeded from the original's, and it only ever writes our file.
5. **DXVK**: 3.2.1, the current release (bumped from 3.1.1 on 2026-12-09: 3.2 fixes broken D3D9 video colour-space
   conversion that gave Bink videos wrong colours, dxvk#6007; 3.2.1 disables descriptor heaps on Blackwell / RTX 50
   to avoid a driver GPU hang, dxvk#6067). **3.x needs a Vulkan 1.4 driver** (2.x: 1.3). DXVK loads vulkan-1.dll at
   run time, so without Vulkan the game's own "Unable to initialize DirectX" box comes up; under PIRATES_MODERN its
   text now says to update the driver (no fallback: the import is DXVK). `dxvk.conf`: an optional manifest entry
   (`dist/dxvk.conf`), packaged when it exists.
6. **Game folder check**: under PIRATES_MODERN, WinMain stops with a message box when `Assets\Pak0.FPK` is not in
   the exe's folder (the current directory the original already sets there). No search upward (user: the exe's
   folder is the game root).

## Direct3D 9 as d3d9x64.dll

- `third_party/d3d9x64/d3d9x64.def` (`LIBRARY d3d9x64`; Direct3DCreate9, Direct3DCreate9Ex, D3DPERF_*) ->
  `$(IntDir)d3d9x64.lib` by the vcxproj target `PiratesD3d9x64Lib` (`lib /def /machine:x64`, before Link), linked
  in place of the SDK's `d3d9.lib` through `$(PiratesD3d9Lib)` (x64 only; modern Win32 keeps `d3d9.lib`). Still a
  static import, no LoadLibrary.
- What imports Direct3D 9: the game's two `Direct3DCreate9` calls (render/Renderer.cpp, PIRATES_MODERN) and the
  engine's (`NiDX9Renderer.lib`: one UNDEF external `Direct3DCreate9`, dumpbin /symbols). No D3DPERF_ anywhere in
  `src/` or the engine libraries. Nothing pulls `d3d9.lib` back: `dumpbin /directives` on all ten engine libraries
  and on the redist `d3dx9.lib` shows no `/DEFAULTLIB:d3d9`; no `#pragma comment(lib` in `src/`.
- The real exe does not link yet, so the import was checked on a link probe (`build/tmp/d3d9x64probe`: a direct
  `Direct3DCreate9` call, the generated lib plus d3dx9 / dxguid / dinput8 / winmm / version): dumpbin /imports lists
  `d3d9x64.dll` / `Direct3DCreate9` and no `d3d9.dll`. package.py fails if pirates64.exe imports `d3d9.dll` and
  warns if it does not import `d3d9x64.dll` (it warns now: the placeholder exe imports neither).
- DXVK and its file name (checked against v3.1.1 source; unchanged design in 3.2.1): nothing is keyed on the DLL's name. App profiles match the exe name,
  `dxvk.conf` is read from the current directory (`$DXVK_CONFIG_FILE` overrides), the log is
  `<exe>_d3d9.log` (`pirates64_d3d9.log` in the game folder unless `DXVK_LOG_PATH=none`; in the readme's uninstall
  list). Its export table names itself `D3D9.DLL`; the loader binds by our import's file name and the export names.
  Overlays or tools that hook a module named `d3d9.dll` will not see ours.
- **D3DX's own DLLs and `d3d9.dll`** (neither imports it; dumpbin of the code around the strings):
  - `D3DX9_43.dll`: `GetModuleHandleA("d3d9.dll")`, and only if that is loaded, `LoadLibraryA` + `GetProcAddress(
    "DebugSetMute")` (then the same for `d3d9d.dll`). With DXVK renamed nothing named d3d9.dll is loaded, so it skips.
  - `D3DCompiler_43.dll` (two sites): `GetModuleHandleA("d3d9.dll")`, else **`LoadLibraryA("d3d9.dll")`**, then
    `GetProcAddress("Direct3DShaderValidatorCreate9")`, unless the compile's skip-validation flag is set. So
    compiling the .fx effects can load the **system** d3d9.dll into our process to validate the shaders (DXVK
    exports that function too, so before the rename DXVK's would have been used). No device is created on it; this
    is what happens on any machine without DXVK. Not a loader problem, but a second d3d9 in the process.
- No fallback: without `d3d9x64.dll` the exe does not start (loader error), and without a Vulkan 1.4 driver
  `Direct3DCreate9` fails and the game shows its message.

## Verified

- `python build.py --package --no-build`: archive built, extracted by 7-Zip into an empty `build/tmp/package_check/`;
  every import of pirates64.exe, each DLL and each Miles plugin resolves from that folder or System32 (package.py
  does this on every run). x64 machine type on all 15 PE files.
- Against the GOG install (`D:\games\Sid Meier's Pirates`, `--install`): no archive entry has the name of a file or
  folder there.
- `src/platform/WinMain.cpp` and `src/audio/AudioDriver.cpp` compile in the modern x64 build (`tools/modern/scan.py`).
- DXVK tarball sha256 = GitHub's digest; d3d9.dll does not import vulkan-1.dll.

## Not verified until the game runs

- The packaged pirates64.exe is the placeholder (2026-11-12); the real one adds the static `d3d9x64.dll` import
  (resolved from the package by the same check, and checked not to be `d3d9.dll`).
- That Miles finds its MP3 decoder in `miles9\` (audioport.md's ear checks), that D3DX actually loads
  D3DCompiler_43 from the game folder, the config seeding and fallback paths, the Pak0 message, the DXVK message
  on a machine without Vulkan.
- The original beside our files (expected: unaffected, it finds no `d3d9.dll` in its folder), not run.
- Whether the system d3d9.dll that D3DCompiler_43 may load next to DXVK causes anything (expected: nothing).

## Open (the user's)

1. DXVK 3.x (Vulkan 1.4) or pin the 2.x line (Vulkan 1.3, more older GPUs): `fetch_dxvk.py` can pin any tag.
2. KeyMap_WASD.ini sits in the game folder; the controls lane reads it relative to the current directory (= the game
   folder) or copies it to My Games: theirs to settle, the readme only says the defaults ship in it.
