# Lane: build (handoff)

The modern build (current MSVC, `/permissive-`, Gamebryo 1.2.2 from source, Miles 9.3, Bink): how far the tree is
from compiling, linking and reaching WinMain. Measured 2026-11-13 between 01:30 and 01:45 while about fifteen
workers were still writing; every number is a snapshot.

## x64: modes (2026-11-13, from 03:30)

- The harness runs in its own folder, **build/run64** (a working copy: exe, PDB, DLLs and miles9\ copied from
  build\msbuild\x64\Release each run, junctions to Assets and custom; its Config.ini there and in
  Documents\My Games\run64). The user's folder is never written; a run waits while a pirates64.exe it did not
  start is running. The files an earlier run had left in build\msbuild\x64\Release (Config.ini, cdb.*, the
  script) and Documents\My Games\Release (Config.ini, KeyMap.ini, an autosave) are removed.
- **Polled keys**: `/script=` runs now point the exe's own import of GetAsyncKeyState at the script's held keys
  (`hold <key> <ms>`) before falling through to Windows (platform/HeadlessScript.cpp, an import-table patch of the
  exe only, headless runs only). Nothing reaches the system's keyboard state.
- Seen in a scripted career: the start-of-career arrival puts the player in the home town's menu (screen
  0x0fffeffa, then 0x8fffeffa); the governor (SpeakToLeader) shows the city route on the map
  (ShowCityRouteOnMap -> ShowMap), and that map did not take the script's Enter / Escape for 100 s. The
  KeyMap.ini the game had written in My Games\run64 had no [Map] group and no Enter binding (written by an
  earlier build); deleted for the next run. Open until rerun.
- **Developer screens for test runs**: `/mode=duel|sneak|shipbattle|dance|landbattle|quickstart|pedia` with
  /headlesstest makes the main menu take that action once instead of the first choice (menu/MainMenu.cpp,
  platform/HeadlessScript). `-CommandsFile` on run64.ps1 takes cdb commands from a file
  (build/run64/trace_callers.txt prints the frame's callers every 200 frames: how the runs below know where they
  were).
- **Runs that repeat** (macOS only, `/headlesstest /seed=N`; Linux has no simulated clock): the winshim's clock is simulated, one 1/60 s step a
  frame, and the script's times are on it; the game's RNG follows from the clock (docs/features/macos_port.md,
  "Reproducible scripted runs"; scripts and a runner in macos/tests/headless/).
- **Entered without a crash** (100 to 280 s each, scripted / random keys): sign-up and intro tavern, the home
  town's menu, the governor and the city-route map (Enter closes it once the KeyMap is fresh), the tavern box,
  sailing (steering held keys), the pause menu and its options page, the load page, credits, the ship battle
  (DoShipBattleCore), the duel (Duel), the land battle (SetUpLandBattle / PlaceLandTroops / RunLandBattle), the
  dance (Dance), the sneak demo (SneakAroundTown). Not reached yet: merchant, shipwright, treasure dig, saving from
  the pause menu.
- **More modes, no crash** (build/devbuild, 2026-11-13 04:00-04:55): the merchant (TradeScreen::Run) and the
  shipwright (Shipwright::Run), reached by forcing the town card's return in cdb (build/run64/force_town.txt:
  a one-shot breakpoint on ShowTownCard's return address sets RAX); the status screen and the ship-route map;
  the landing party (MoveLandingParty); quit to the main menu with its autosave (quit.pirates_savegame) and that
  save loaded back through the load page; a second career after a developer screen in the same process; a clean
  exit from the main menu's Quit ("Releasing Binary Shaders!", no crash on shutdown); and a 12-minute soak
  (build/run64/soak.txt: steering, Enter, Down, Space, no Escape) through towns and sailing. Not reached:
  the treasure dig, and the sailing quick save (S did not write a file in the one try; not looked into).
- **The players' freezes** (2026-11-13 afternoon, build/run64_freeze, run64_freeze2; NOTES "the players' freezes"):
  the dance never advanced a beat (Dance read a second name of g_audioSystem.m_startPosition that nothing wrote):
  fixed, now played through to "Another dance?" headless. "Ran without a crash" is not "works": the earlier dance runs
  only looked for crashes. Barmaid: 58 conversations (quiet line, ship-route map, villain summary), no stall; the
  villain summary closes only on Escape or the sword (as in the original). Hang watchdog: pirates64_hang_*.txt / .dmp
  after 10 s without a frame.
- **Crash 11, fixed**: loading the arrival autosave. Sound2D's constructor did not clear m_hasParams; the
  original's (inlined in the pool's Grow, 12ba00) stores 0 at +0x78. A pooled Sound2D from reused heap memory
  (the audio system's second Init after the load path's Shutdown) refused SetParams, kept default parameters
  (soundId -1), and Open copied the file name of a NULL define. Not a race: the audio thread was not running
  against torn-down tables (m_soundDefineCount 485, scripts reloaded). Transcription error. With the fix the save
  loads into the town card and sailing. Builds for these runs go to build/devbuild (MSBuild with OutDir /
  IntDir there), not build\msbuild\x64\Release.
- No save made by the original exists on this machine (no `*.pirates_savegame` under Documents\My Games outside
  the test folders), so loading an original save is not tested.
- **The DecRefCount pattern** (FNIFLoader, row 9): every other `DecRefCount()` in src/ (FAnimation's sequence
  cache, SceneModel's effect cache) runs only with the count above 2, so it never deletes: the same as the
  original's decrement. The other `IncRefCount()` sites (LoadNif, BackgroundLoadOnExit, BakeWorldTransform's
  copy, the PIRATES_BUGFIX terrain alpha textures) are deliberate. No further instance.

## x64: `python build.py --dev -p x64` links and a new career reaches sailing (2026-11-13, about 03:25)

- **The real build links**, without /FORCE: `python build.py --dev -p x64` (unity, LTCG, DXVK's d3d9x64 import, no
  ASLR: `dumpbin /headers` shows DLL characteristics 8100, no Dynamic base). Two project bugs were in the way:
  46 sources (render, terrain, input, sneak, Widescreen, HeadlessScript, Profiler) had been appended to the
  **matching-only** ItemGroup, so the modern build never compiled them (moved to the main group); and two unity
  collisions (land/ s_landForestPenalty and three more, now in land/LandBattle.h; the second `struct TgaHeader`
  in render/ScreenShot.cpp, now TgaFileHeader).
- **The output folder is runnable as built**: the PiratesCopyRuntime target now also makes junctions
  `Assets` and `custom` beside the exe (to `$(PiratesAssetsDir)`, the repo by default), next to the DLLs, miles9\
  and d3d9x64.dll. The user starts it with `build\msbuild\x64\Release\pirates64.exe`.
- **Scripted input for headless runs** (platform/HeadlessScript, PIRATES_MODERN): `/headlesstest /script=<file>`;
  a thread posts timed WM_KEYDOWN / WM_KEYUP / WM_CHAR / mouse clicks / WM_CLOSE to the hidden window; format in
  platform/HeadlessScript.h; each action is echoed to the debugger. `HeadlessKeyHeld` is there for code that polls
  GetAsyncKeyState (not wired yet: steering is polled). build/run64/newgame.txt takes the first choice everywhere
  (Down / Right to highlight, Enter): main menu Play -> sign-up -> captain -> PlayCareer.
- `tools/modern/run64.ps1` now runs the MSBuild output (`-RunDir` to change), `/R2` in -GameArgs turns the
  game's remarks on (they come out in cdb.log).
- Milestones: links; WinMain; window and device (DXVK) on the hidden window; InitEngine; title; main menu;
  **new game -> intro tavern -> sailing** (PlayCareer running, the world's ships moving: 500 MoveShip calls).

More crashes, cause and fix (continuing the table below):

| # | Where | Cause | Fix | Kind |
|---|---|---|---|---|
| 7 | SceneModelName(NULL) in LoadAnimations (intro tavern candle) | an empty slot (row 8): 1.2.2 names only slots with an interpolator | the empty slots are skipped (row 8); every other slot has an interpolator and a name (all shipped .kf, engine.md) | engine port |
| 8 | controller->GetCycleType() on NULL, same place | **corrected 2026-11-13**: 1.2.2 does convert the 10.1 emitter controllers (both interpolators, keys exact: engine.md). It gives a controller one slot per interpolator; NiPSysEmitterCtlr has two, so its sequence outgrows the arrays sized to the pairs and grows by 12: empty slots at the end | modern: empty slots skipped, and a controller in two slots kept once (else the clones emit twice: double birth rate), the rest packed (engineport.md). The emitter animations play | engine port |
| 9 | Terrain::OnContextLoaded -> FindObjectOfType (sailing, first frame) | FNIFLoader::Load released the loaded scene with DecRefCount, which deletes it at zero; the original decrements the count in place (51a3c7 `dec [eax+4]`) | DropReferenceKeepObject | transcription error |
| 10 | (latent) TlsSlot g_threadSlot used TLS index 0 | the original's initialiser 2bb840 stores TlsAlloc(); TlsSlot had no constructor | `TlsSlot() : m_index(TlsAlloc())` | missing initialiser |

**The static initialisers, all 466** (`tools/modern/initializers.py`; summary in build/modern/init_summary.txt):
140 only register a destructor with atexit; about 250 are the engine's own (NiRTTI objects, NiPixelFormat
constants, header statics of NiAnimation key types) and come with 1.2.2; the game's 60 or so:
class objects (GameObjects.cpp or their units: present), g_mainThreadId, g_cursorX / g_cursorY,
g_known3DSoundProviders (four names and ""), g_dialogFrameTexture ("TBB.dds"), g_assetNameCrc, the TlsSlot
(all now present), the String tables (s_pirateWords, s_plainWords, s_selectionCursorPath: present), the
remark-group registrations (20 in the original: 16 groups now registered by `static const char*
s_<group>Id = RegisterRemarkGroup(<group>)` beside each definition or in GameObjects.cpp; the other four are
second pointers to the same pooled names "FileIO" / "Landscape" at 3264d0, 326568, 3265a8, 32660c whose
registration is a no-op). **Missing after this pass: none found.** The registration order differs from the
image's (link order), which changes only which remark group gets which level from a /R option.

## x64: the main menu draws (2026-11-13, about 03:10)

> **Globals audit (another worker, 2026-11-13) changed tools/modern/gen_globals.py:** `ROW_COUNTS['g_duelAnims']`
> 97 (rows 97..99 were g_duelMoveAnims); `FIELD_FLAGS` (DuelAnimInfo.flags as DAF_*); char-array fields written as
> strings when the rest is padding; `VALUE_CLASSES` (NiPoint2/3, NiColor(A) globals get their image values as
> constructor arguments: g_lightDirection, g_sandColor, g_sandWetColor); a header comment's rva needs a digit ("//
> added" was read as 0xadded). Removed externs, so regenerated: g_topPiratePortraits, g_dolphinSplashModel,
> g_bPassingTime, g_duelTimeStep (each a member or element of another global in the image; NOTES "globals audit").
> The audit itself: `python tools/modern/audit_globals.py` (checks/globals_audit.tsv).
>
> **Alias audit (2026-11-13, evening):** `python tools/modern/audit_aliases.py [--no-compile] [--orphans] [--gate]`
> finds one original variable under two of our names: every data symbol of the tree, compiled with cl 13.10, with
> its gog rva and its size in the ORIGINAL's layout (audit_globals.py measures with the modern compiler, whose
> std::vector / std::string are smaller: our AudioSystem is 0x764 there and 0x79c in the original, which is how
> g_musicPositionMs at +0x798 slipped through), and every symbol at or inside another's extent, with the member at
> that offset. Exit 1 on an overlap not in checks/alias_audit.tsv. Rerun after adding a global or changing a class
> of a global object. Output in build/tmp_alias/ (aliases.tsv, symbols.tsv, extents.tsv; orphans.tsv and
> gate_pairs.tsv with the options).

`pirates64.exe` links and runs headless from WinMain to the main menu: 60 frames of ShowMessageBox's loop with
DrawMainMenuTitle, no crash, nothing on the user's desktop (foreground window unchanged, no stray process).

- Compile: **173 of 173** files of pirates.vcxproj for x64, with C4311 / C4312 / C4302 as errors: no pointer
  truncation anywhere in the game code.
- Link (tools/modern/linkprobe.py, `--force` for the run): **1 unresolved**, `JoinTriStrips` (render/Renderer.h,
  not written: the gap sweep). `render/Widescreen.cpp` exists but is not in pirates.vcxproj yet (widescreen
  feature worker): the run links its object by hand. Without it, nine HUD / aspect functions are unresolved.
- Run: `powershell tools/modern/run64.ps1 [-Seconds N] [-Commands <cdb commands>]` builds nothing; it runs
  build/run64/pirates64.exe (made by `python tools/modern/linkprobe.py -p x64 --force build\run64\pirates64.exe`
  after `python tools/modern/scan.py -p x64 --extra "/Z7"`) under cdb with `/headlesstest`, and writes
  build/run64/cdb.log with the stack of the first crash. build/run64 has junctions to the repo's Assets and custom,
  the Miles 9.3 / Bink / D3DX x64 DLLs, and a windowed 640 x 480 Config.ini.
- **`/headlesstest`** (platform/Application.h, `PIRATES_MODERN`): the window is created without WS_VISIBLE, with
  WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, and taken as active; windowed device; no single-instance check (a running
  Pirates! would otherwise make it quit, and the check brings that game's window forward); no cursor clipping; no
  Num Lock toggling. A separate desktop was tried first: CreateDevice fails there.

Crashes on the way, cause and fix:

| # | Where | Cause | Fix | Kind |
|---|---|---|---|---|
| 1 | NiD3DXEffectFile::LinkHandles (InitEngine, shader library) | IID_ID3DXEffect / IID_ID3DXEffectStateManager unresolved (forced link): the d3dx9_43 import lib and the Win10 dxguid.lib do not define them; the 2004 d3dx9.lib did | src/platform/D3DXGuids.cpp (modern only, initguid.h + d3dx9.h) | library |
| 2 | BenchmarkSystem -> AttachSneakShader(NULL) | every NIF load failed: the engine opened files with plain fopen; the original's NiFile create callback is the game's AssetFile::Create (docs/engine_changes.md 9) | AssetFile derives from 1.2.2's NiFile under PIRATES_MODERN, registered with SetFileCreateFunc / SetFileAccessFunc by a static initialiser; port.patch makes NiFile::GetFileSize virtual | engine port (Firaxis engine change missed) |
| 3 | NiD3DShaderProgramCreatorAsm::LoadShaderCodeFromFile | uninitialised LPD3DXBUFFER released when D3DXAssembleShaderFromFile fails (stock 1.2.2 bug) | port.patch: the D3DX buffers start NULL (3 files) | engine |
| 4 | NiAVObject::LinkObject (Water.nif) | NiTPointerList / NiTPointerMap pool nodes were `NiTPointerAllocator<unsigned int>`: Allocate zeroes a 4-byte element, a NiPointer is 8, so its upper half was garbage and the assignment released it | port.patch: the pools are `<size_t>` (lists, maps, the statics and the explicit instantiation) | 64-bit (engine) |
| 5 | MeasureTextScaled -> address 0 | widescreen functions unresolved (Widescreen.cpp not in the project yet) | object linked by hand for the run | in flight |
| 6 | SceneModel::ResetParticles(NULL) in LoadGameModels | g_mainThreadId never set: the original's static initialiser 2baf40 stores GetCurrentThreadId(); without it a model still loading in the background was walked | gen_globals.py DYNAMIC_INIT: `DWORD g_mainThreadId = GetCurrentThreadId();` | missing initialiser |

The original's static initialisers: `python tools/modern/initializers.py` lists the 466 of the image's
__xc table and what each stores (build/modern/initializers.tsv). Besides constructors (GameObjects.cpp) and
g_mainThreadId, three set data: g_cursorX / g_cursorY = g_interfaceWidth / 2, g_interfaceHeight / 2 (2ba770,
2ba780: input/Input.cpp defines them 0), and two remark-group ids from RegisterRemarkGroup (4dc308 for "Menu",
4e66f4 for "Sound").

The globals are generated into two files: game/GameGlobals.cpp (data: zero, the image's values, string tables) and
game/GameObjects.cpp (the 90 class objects with constructors, so a program that links only the data does not pull
in the classes). **Rerun `python tools/modern/gen_globals.py` after adding or moving a global**: it skips names a
unit defines, and a stale GameGlobals.cpp gives LNK2005 (g_controlScheme did).

## Current state (2026-11-13, about 02:20; the first measurement is kept below)

Best clean point, before the rename pass and the audio port began changing files under the scan: **Win32 (Miles
types masked) 165 of 166 files compiled; the link had 28 unresolved symbols**, all of them things other lanes
provide:

- In files that did not compile while other work was in progress: TradeScreen (ctor / dtor; `TM_Unk*` renamed under
  it), MaroonAndPrison (`MaroonOnDesertIsland`, `SpendTimeInPrison`, `PlayTreasureDigScene`,
  `PlayFoundPersonAnimationAndUpdateState`), CsvTable (fixed: the scan's Miles mask hid PCMWAVEFORMAT).
- Not written (gap sweep): `FxText::SetBackground / SetTextScale / AppendChar / GetTextWidth`, `GetShipHudModelPose`,
  `JoinTriStrips`, `CueList::LoadCueFile / LoadWaveCues` (audio).
- Terrain (its lane): `GetUnk1RenderMode`, `FUN_005254f0`.
- Library imports the probe had not linked: version.lib, oleaut32.lib (the project has both; linkprobe.py now too).

Data: zero unresolved apart from the alias pair, since resolved. Engine: zero (the patch provides them).
The next full scan (02:20) went from 165 to 63 compiling files because shared headers were edited mid-scan:
`ST_None` defined in both game/GameTypes.h and audio/AudioDefines.h (the rename), `m_unk*` members of
render/FEntity.h and render/TimedEffects.h in the middle of being renamed. Rescan when those settle.

x64 (masked) at the same time: 93 of 167 compile; besides the same in-flight headers, nothing x64-specific is left
(the size checks, the GCLP cursor and the pointer-as-int return are fixed).

Done in this pass (lead's decisions): the scene aliases merged into the g_sp forms (51 files; terrain's
`g_pUnkLitNode` is a reference alias in GameGlobals.h until that lane finishes); g_cityFlagModel; g_prevTownMusicVariant
for 4c81fc; `g_remarkWriter` defined; the CRT externs deleted; `stringp` / `DuelOptions` size checks x86-only;
TownMenu's goto; MainMenu's `SetClassLongPtrA(GCLP_HCURSOR)`; same-directory duplicate constants moved to headers;
`DrawSceneModelScaled` / `DrawHudModelSized` / `DrawHudModelAt` return `SceneModel*` (claims updated); FTrail's
smart-pointer conversions; `NiImplementRTTI(FxText)`; `g_clickRegionCount` declared once (GameGlobals.h). The
generator covers every header, sizes come from a probe compile, struct tables get field initialisers, unbounded
arrays are sized to the next labelled address (listed in its report) or by `ROW_COUNTS`.

## Tools (tools/modern/)

- `scan.py [-p x64|Win32] [--extra FLAGS --tag .T] [files]`: compiles every `.cpp` of `pirates.vcxproj` one at a
  time with the flags, compiler and include paths MSBuild uses for Release|<platform> (a `/v:diag` probe of one
  file, so they follow the project), without unity, `/GL`, `/Zi`. Writes `build/modern/errors.<p>.txt`,
  `summary.<p>.tsv`, `warnings.<p>.txt`, objects under `build/modern/obj/<p>/`.
- `tally.py -p <p>`: unique diagnostics, and which header or source each failing file fails on.
- `linkprobe.py -p <p> [--tag]`: links the objects scan.py left with the modern libraries; `unresolved.<p>.tsv`.
- `unresolved.py -p <p> [--tag]`: classifies the unresolved symbols (engine / data / function), and whether a file
  that did not compile defines them. `inventory.<p>.tsv`.
- `globals_survey.py`: GameGlobals.h's externs against the gog image (bss / zero / numbers / pointers).
- `gen_globals.py [--check]`: generates `src/game/GameGlobals.cpp` (below).

`build/modern/mask_h3d.h` (measurement only, `--extra /FI...`) typedefs the three Miles 6.6 3D types 9.3 lacks, so
the scan shows what the files fail on besides them.

## Phase 1: compile, one file at a time (163 sources; cpu_gate.cpp not counted)

| | compile | fail | of which only on shared headers |
|---|---|---|---|
| Win32 | 86 | 77 | 68 on `audio/AudioDriver.h` alone |
| x64 | 6 | 157 | 61 on `game/GameTypes.h` (stringp size check) alone; the rest add AudioDriver.h / Duel.h |
| Win32, Miles types masked | 154 | 9 | |

Error classes (unique diagnostics, after the fixes below):

1. **Miles 6.6 3D API against the 9.3 header** (decision): `H3DSAMPLE`, `H3DPOBJECT`, `AIL3DSAMPLECB`,
   `M3D_NOERR`, `HPROENUM`, `AIL_open_3D_provider`, `AIL_*_3D_sample*`, `AIL_open_3D_listener`,
   `AIL_get_DirectSound_info`, `AIL_stream_volume_pan`; 9.x has no 3D providers (3D is per HSAMPLE on the digital
   driver). `audio/AudioDriver.h` (one member line, included by 71 files) and `audio/AudioDriver.cpp` (100+, the
   audio lane writing it now). Needs a `PIRATES_MODERN` port of the driver's 3D half, med2's `sound2_impl.inl` as the
   reference (CLAUDE.md). This one class is what keeps 68 Win32 files from compiling.
2. **Engine API, 1.1.2 vs 1.2.2** (decision / engine patch): `NiKFMTool` members (FAnimation, SceneModelSetup),
   `NiControllerManager::Blend / StopBlend / SetCumulativeAnimations`, `NiControllerSequence::GetCount`,
   `GetObjectNameAt(i)` arity, `NiTimeController::GetManagerUpdate / GetPriority / FindHighestPriority / Blend`,
   `NiObjectNET::SetCopyType`, `NiShaderFactory::SetShaderProgramFileDirectory`,
   `NiD3DShaderProgramFactory::SetProgramDirectory`, `NiStream::GetLastErrorMessage` (static in 1.1.2),
   `NiOldParticle.h` (gone), `GameTexturePalette` abstract (NiPalette's pure virtuals differ). Files: render/FAnimation,
   SceneModel, SceneModelSetup, SceneModelParts, Renderer, platform/WinMain, ui/FxWidgetBase. About 40 sites.
3. **x64 layout checks** (mechanical): `_check_size_X[sizeof(X) == N ? 1 : -1]` on structs with pointers or Strings
   fail on x64. Fixed as `sizeof(void*) != 4 || sizeof(X) == N` in PathFinder.h, BattleShipMotion.h,
   LandBattleGrid.h; still open: `game/GameTypes.h` stringp (fails 155 x64 files), `duel/Duel.h` DuelOptions (both
   touched within 20 minutes). None of these structs is serialised by size (no other `sizeof` use).
4. **Conformance** (mechanical): string literal to `char*` (SaveGame, fixed); `goto retire` skips the
   initialisation of `gold` (town/TownMenu.cpp ~351, town lane in progress); `strcat` arity (a cascade).
5. **x64 API** (mechanical): `SetClassLongA(GCL_HCURSOR, (LONG)cursor)` in menu/MainMenu.cpp.
6. **Unity build only** (mechanical, scene lane in progress): `SCREEN_ID_LOW_MASK`, `MODEL_WHITE`, `QUARTER_TURN`
   defined in two scene/*.cpp files of one unity file. `town/` and `sailing/` also have duplicate file statics
   (`s_tavernMinRecruits`; `s_hudHoverVillain` / `s_hudHoverQuest`) that the current grouping happens not to put
   together.
7. **In flight** (not classed): render/ShipShaders `SetCameraNearFar` not declared, core/CsvTable `PCMWAVEFORMAT`,
   render/FShadowManager QuadMeshBuilder; each appeared or vanished between two scans minutes apart.

Not errors, worth knowing:
- No `__asm`, no `__declspec(naked)`, no exceptions in game code reached the modern compiler as errors.
- x64 pointer truncation: two sites only. `render/SceneModel.h` (~455) returns `(int)kHudModel(...)` (a
  SceneModel* as int: needs its owner), and MainMenu above. 18 `size_t` to `int` (C4267), harmless.
- C4840 (a `String` passed through `...`), 438 sites: MSVC copies the one-pointer object bitwise, so `%s` works on
  both platforms; Clang would reject it. Leave.
- C4701 (maybe-uninitialised local), 24 sites, listed in `build/modern/warnings.Win32.txt`: worth a look by each
  lane, some will be transcription slips (FLandscape 715-717, FxDragAndDrop 91-99, FxWidgets 271-285, PediaText 323).

## Phase 2: link inventory (Win32, Miles types masked, 154 objects linked)

536 unresolved symbols:

- **Undefined data: 324** (from 752 before `GameGlobals.cpp`). 12 of them are GameGlobals.h externs the generator
  leaves (below); 36 are defined in files that did not compile; the rest, about 275, are `extern`s in unit headers
  (land/LandBattle.h 39, duel/Duel.h 38, audio/AudioControl.h 36, sailing/GameModels.h 29, battle/ShipBattleCore.h
  27, audio/SceneSounds.h 22, battle/BattleShipMotion.h 18, land/LandBattleScene.h 13, ui/MessageBox.h 9, ...): the
  "For GameGlobals.h" blocks WAVE.md asks workers to move. Once moved, the generator covers them; or the generator
  can be pointed at every header (decision: where unit globals are defined). Three `m_RTTI` / `ms_pInstance` static
  members (Firaxis classes using NiDeclareRTTI need NiImplementRTTI).
- **Undefined game functions: 40 called from compiled code** (about 25 game functions plus 10 FUN_ placeholders, and
  5 system imports: version.lib now in the project; oleaut32 comes from MSBuild's defaults), plus 161 defined in the
  9 files that did not compile (AudioDriver 61, SceneModel 29, FxWidgetBase 17, SceneModelParts 14, Renderer 13,
  ShipShaders 13). The list: `build/modern/inventory.Win32.masked.tsv`. Groups: SneakShadows (4, render/sneak),
  FxText (6, ui), FTrail / UnkNodeList (FUN_004c2f00 / 2f70 / 3000, FUN_00513fe0, UnkNodeList ctor), WaterSparkle's
  functors and TraverseScene, SceneModelShadow, LandBattle's FUN_004c1ac0 (projected texture), terrain
  (GetUnk1/3RenderMode, FUN_005254f0, DistanceToSegment2D), Wake's IntersectSegments2D, JoinTriStrips,
  Sound3D() / Sound3DLess / SoundScapeInstance::Unk1339F0, AttachSneakShader.
- **Engine functions the game calls that 1.2.2 lacks: 11 symbols** at link: `NiNode::UpdateDownwardPassVisible` and
  `NiAVObject::UpdateDownwardPassVisible` (the Firaxis virtual, 11 callers), seven `NiKFMTool` members whose 1.2.2
  signatures differ, `NiCollisionData::SetPrecacheAttributes`, `NiShaderFactory::SetShaderProgramFileDirectory`;
  plus the class-2 compile errors above, which will add to this once those files compile. The engine patch
  (port.patch, another worker) owns these.

## Phase 3: what was fixed

- `pirates.vcxproj`: the engine / D3DX / Miles / Bink include directories moved from IncludePath to
  ExternalIncludePath with `ExternalWarningLevel` TurnOffAllWarnings (the comment above them already said they were
  external; they were not: about 5,000 W4 warnings per platform were the engine's). `version.lib` added to the modern
  link (VirtualStream's GetFileVersionInfoA).
- `src/game/GameGlobals.cpp`, generated by `tools/modern/gen_globals.py`, added to the project: 442 definitions
  (333 zero / bss, 83 initialised from the gog image's bytes including g_shipTypes and g_defaultCityStats, 10 string
  tables, 16 class objects by constructor; `g_assetNameCrc` with the polynomial 0xedb88320 of its dynamic
  initialiser at 2bb8c0). Not generated, by design: 45 already defined in a unit, the CRT's `_acmdln` /
  `_adjust_fdiv` (delete them from the header), 3 of unknown size (`g_keypadKeyNames`, `g_unkLandingSurfaceTypes`,
  `g_unkSailSurfaceTypes`: write by hand), and 8 that are **two names for one address** (`g_pCamera` /
  `g_spCamera`, `g_pUnkWorldRoot`, `g_pUnkLitNode`, `g_pUnkSceneNode2`, `g_pUnkSceneNode3`, `g_pInterfaceRoot`
  against their `g_sp` forms, `g_pFlagModel` / `g_cityFlagModel`): in the modern build two definitions would be two
  objects. Rerun the generator after changing GameGlobals.h. It compiles with both compilers.
- `game/SaveGame`: `confirmOverwriteGraphic` is `const char*` (claim row updated).
- Size checks: PathFinder.h, BattleShipMotion.h, LandBattleGrid.h (class 3).

## For the lead

Mechanical (anyone, any time): class 3 (GameTypes.h stringp, Duel.h), class 4 (TownMenu goto), class 5 (MainMenu),
class 6 (scene unity names), the CRT externs, rerunning gen_globals.py.

Need decisions:
- The Miles 3D path for 9.3 (class 1): who ports AudioDriver's 3D half, and to what.
- The engine API differences (class 2) against port.patch: add the 1.1.2 members to the engine, or port the call
  sites under PIRATES_MODERN. NiKFMTool and NiControllerManager blending are the big ones.
- The eight aliased globals: one name each (the NiPointer form changes refcounting on assignment).
- Where unit-header globals are defined: moved into GameGlobals.h (WAVE.md) and generated, or defined by their unit.
- Duplicate file statics across directories that may be one original variable: `s_topPirateCount`
  (MonthlyUpdate / MapShips), `s_landingPartySize` (MonthlyUpdate / LandingParty), `s_montalbanGold` (Missions /
  LandingParty), `s_mapQuestCount` (MapFeatures / LandingParty), `s_hiPerMed` (MonthlyUpdate / MapScreen),
  `s_hudHoverVillain` / `s_hudHoverQuest` (OverworldHud / SailingLoop). If they cache the same original global,
  two copies change behaviour.
- `render/SceneModel.h` ~455: a model pointer returned as `int`.

## On-disk layouts on x64 (audit, 2026-11-13)

Every site in `src/` that reads or writes a file by `sizeof` or fixed offsets. No `time_t`, `size_t`, pointer or
`String` crosses the disk boundary anywhere: strings go out as an `int` length plus bytes, lengths from `strlen` /
`wcslen` are narrowed to `unsigned int` before being written. "Checked" means an unconditional `_check_size_*` that
the x64 scan compiles (SaveGame.cpp, MapScreen.cpp, HallOfFame.cpp, CsvTable.cpp, FFont.cpp: 5 of 5 compile on x64).

| Site | Type(s) on disk | Verdict |
|---|---|---|
| game/SaveGame.cpp: SaveGame / LoadSavedGame header | int length + chars, 3 × int | x64-safe |
| game/SaveGame.cpp: LoadOrSaveGameCore | int / unsigned int / enum globals; PlayerData 216, Ship 1116, CityStats 32, City 148, LogEntry 28, Mission 32, DeliveryMission 12, MapQuest 328, LandmarkRecord 12, TopPirate 28, VillainQuest 36, CityLocation 16, LandingParty 288 (all checked); char / short / signed char map arrays; `double` input-log time; OldPlayerData (byte arrays sized by offsetof of PlayerData) | x64-safe |
| game/SaveGame.cpp: LoadOrSaveStrings | NameRecord written field by field (int length, chars, int gender, int plural); the `String` never goes whole | x64-safe |
| game/SaveGame.cpp: Load/SaveChampions (champ.ion) | 2 × int, ChampionRecord 44 (checked, ui/HallOfFame.h), names as above | x64-safe |
| core/IniFile.cpp: ini / .pse, Config.ini, KeyMap.ini | text (the .pse scramble is per character) | x64-safe |
| input/Input.cpp: LoadKeyMaps; core/AssetIndex.cpp: CopyAssetFile | `ReadAllBytes` / `ReadAssetFile` blob (in-memory `unsigned long` length word, 4 bytes on Windows; only the bytes are written) | x64-safe |
| core/AssetIndex.cpp: FpkArchive::ReadDirectory / ReadEntryHeader | read field by field: 4-byte version, count, name length, FILETIME 8, size 4, offset 4 into `unsigned int`s | x64-safe (AssetEntry itself has pointers; never read whole) |
| core/StringTable.cpp: ReadHeader / ReadIndex / ReadEntry | 4-byte reads into `int` / `unsigned int` members; UTF-16 entries | x64-safe |
| core/TextFile.cpp, core/CsvTable.cpp (text), game/NameTables.cpp, terrain/Terrain.cpp | text; NameTables reads `g_cityLocations` whole (CityLocation 16, checked) | x64-safe |
| core/CsvTable.cpp: LoadCueFile / LoadWaveCues | CuePoint (6 DWORD), PCMWAVEFORMAT | x64-safe; added `_check_size_CuePoint` (24) |
| ui/FFont.cpp: Load / SaveFnt (.fnt) | 4-byte count, UTF-16 chars, 2 × unsigned int, float, FontGlyph[] (6 float) | x64-safe; added `_check_size_FontGlyph` (24) |
| ui/MapScreen.cpp: LoadMapLabels (maplabel.dta) | MapLabelSet[2], all int (0x854, checked) | x64-safe |
| ui/MapScreen.cpp: LoadMapBitmapHeader, core/BackgroundLoader.cpp: FBMPLoader | BITMAPFILEHEADER / BITMAPINFOHEADER / RGBQUAD (SDK, fixed) | x64-safe |
| render/InterfaceTexture.cpp: LoadPcx / DecodePcx | PcxHeader (bytes and unsigned shorts, 128) | x64-safe; no size check (file edited by another worker during the audit) |
| render/ScreenShot.cpp: TGA header | written field by field with explicit widths | x64-safe |
| sailing/WorldLocations.cpp: piratemap.dta / 8.dta / z.dta / .txt | signed char / short map arrays, `_write` of `sizeof` | x64-safe |
| terrain/FLandscapeCells.cpp: LandscapeSurfaceTypeMap::Load (.BHI) | unsigned int count / code, LandscapeSurfaceTypes (char[5]) | x64-safe (read only, not edited) |
| terrain/FLandscape.cpp: height / terrain / normal / blend maps | through NiImageConverter | engine's, not ours |
| platform/MovieAndGamepad.cpp: input log (/Si, /So) | 8-byte records (double, or unsigned int channel + float through `g_elapsedSeconds`), int + float | x64-safe |
| audio/AudioSystem.cpp, audio/SharedSoundData.cpp | whole-file blobs handed to Miles | x64-safe |
| ui/Fx*.cpp: LoadBinary / SaveBinary (NiStream) | float version, int / bool / int[] / char[256], NiRect<float>, NiColorA, NiPoint3, `unsigned int` lengths and counts; link IDs are `unsigned int` in Gamebryo 1.2 (NiStream.inl SaveLinkID) | x64-safe; the `bool` members (m_passThrough, m_disabled, m_pressed) are 1 byte on both |

Nothing needs a decision. Not covered: Gamebryo's own NIF / KF streaming in the x64 engine build (port.patch's concern).
