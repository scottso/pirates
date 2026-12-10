# Lane: alt-tab and window modes (feature, 2026-11-13)

Design: `docs/features/alt_tab.md`; decisions: `docs/features/DECISIONS.md` (2026-11-13). Everything is under
`PIRATES_MODERN`, with the original's code in the `#else`.

## What is verified, and what is not

- **Verified**: every touched file compiles with the modern toolchain (`tools/modern/scan.py -p x64`: WinMain,
  Application, MovieAndGamepad, OptionsMenu, MainMenu, Renderer), and `tools/gate/tucheck.py` gives the same verdicts
  before and after for WinMain, Application, MovieAndGamepad, OptionsMenu and Renderer (MainMenu: no baseline taken,
  but its change is all inside `#ifdef PIRATES_MODERN` / `#else` with the original's lines in the `#else`).
- **Not verified: any behaviour.** `pirates64.exe` has not run with this code. Nothing below has been seen on screen.

## The 11 places of the design

| # | Place | State |
|---|---|---|
| 1 | `platform/WinMain.cpp` LoadConfigFile / WriteConfigFile (LoadModernOptions, WriteModernOptions); WinMain's InitEngine call: a full-screen device for `WMODE_Exclusive` only | done |
| 2 | `platform/Application.cpp` CreateGameWindow: borderless covers the monitor of the window's would-be corner (in practice the primary); WndProc WM_DISPLAYCHANGE re-fits it | done |
| 3 | `platform/WinMain.cpp` SetResolution: no AdjustWindowRect / MoveWindow in borderless, only `Recreate(w, h)` | done |
| 4 | `render/Renderer.cpp` GetSupportedShaderVersions, ChooseDeviceDesc: `Direct3DCreate9` directly | done before this lane |
| 5 | port patch, `NiDX9Renderer.cpp`: `Direct3DCreate9` directly, no `D3D9D.DLL` | done before this lane |
| 6 | `platform/WinMain.cpp` PiratesApp::OnActivate: the black quad in exclusive mode only | done |
| 7 | throttle while inactive | **dropped by decision** ("keep drawing at 60fps"): nothing in the frame loop tests focus |
| 8 | `platform/Application.cpp` WndProc / ClipCursorToWindow / SetGameActive: clip on activation (also re-applied on WM_SIZE), released on deactivation, minimise and WM_DESTROY; never in windowed mode or `/headlesstest` | done |
| 9 | `platform/MovieAndGamepad.cpp` BinkMovie::Open / Close / ShowFrame, new OnDeviceReset and CreateFrameSurface | done |
| 10 | gamma: `render/Renderer.cpp` SetGamma does nothing outside exclusive; `menu/OptionsMenu.cpp` IsOptionDisabled greys the slider | done (no gamma pass, by decision) |
| 11 | packaging (DXVK DLL, licence, `dxvk.conf`) | packaging worker's |

Also, beyond the list:

- **Focus** (`platform/Application.cpp` WndProc): WM_ACTIVATEAPP is the source of truth; the game is active while the
  application has the foreground and the window is not minimised (WM_ACTIVATE, WM_ACTIVATEAPP and WM_SIZE all
  re-evaluate). A game-owned message box no longer pauses the game; a restore from the taskbar activates it on
  WM_SIZE. Pausing game time and audio on deactivation is unchanged (OnDeactivate).
- **Mouse in borderless** (`platform/WinMain.cpp` ScaleMouseToBackBuffer, called first in PiratesApp::HandleMessage):
  mouse positions are scaled from the client area to the back buffer whenever the two differ (borderless at a
  resolution other than the desktop's, or a maximised window), so everything downstream (FilterInputMessage,
  FInterface::OnMouse, the widescreen worker's remap) sees back-buffer pixels, as in the original. The wheel's
  screen position is mapped screen -> client -> scaled -> screen.
- **Website menu choice** (`menu/MainMenu.cpp` RunMainMenu): in borderless the window is not minimised and the menu
  does not wait for reactivation.
- **Options row** (`menu/OptionsMenu.h` OPT_WindowMode, after OPT_Resolution; the rows after it are no longer given
  explicit numbers, since the lists are ranges): "Display Mode", value drawn as text; a click offers the three modes
  in a message box and, when changed, shows the game's own "You must restart the game" box. The choice is
  `g_windowModeSetting` (written to Config.ini); `g_windowMode` stays the running mode, which everything else tests.
  Switching live (Recreate with/without USE_FULLSCREEN plus a window style change) is possible and not done.

## Config.ini

- `[Modern] WindowMode` = 0 windowed, 1 exclusive full screen, 2 borderless (default 2). Missing: FullScreen = 0 gives
  0, anything else 2.
- `[Modern] ClipCursor` = 1 (default) / 0.
- `[Modern] Monitor` = 0 (default, the primary) / N, the N-th monitor (primary first, then by left edge, then top edge). Also the options page's Video Settings row "Confine Mouse to Window"
  (`OPT_ClipCursor`, a check box, greyed in windowed mode; toggling calls ClipCursorToWindow at once).
- `[User Settings] FullScreen` is written as `WindowMode != 0`, for the original exe.
- `RegisterSaveFiles` / `CreateShortcuts` (the packaging worker's) moved into `[Modern]` too, per the coordinator.
  A missing display key gets the group written back on load, as `[Fixes]` does.

## Lost device (read from `build/gamebryo/src`, 1.2.2)

- NiDX9Renderer::Recreate releases and re-creates every NiRenderedTexture / NiRenderedCubeMap it knows of
  (`m_kRenderedTextures`), the default-pool VBs / IBs and the shaders' lost-device state, and calls the reset
  notifications (`AddResetNotificationFunc`) before and after `Reset`.
- The game's render targets are all NiRenderedTexture, so the engine re-creates them: the advanced lighting's two
  (RenderTexture, redrawn every frame), the spyglass lens (every frame it is shown), the water reflection, the
  shadow projectors' (re-rendered on each model update), FShadowManager's blur temporaries (made per call), and the
  screen-flash capture. **Their contents are undefined after a reset** until redrawn; only the screen-flash capture
  (TimedEffects, captured once) can show garbage, for the rest of one flash.
- No other game-owned default-pool resource exists in `src/` (grep for CreateTexture / CreateOffscreenPlainSurface /
  D3DPOOL_DEFAULT / cached IDirect3D*9 pointers): the Bink frame surface was the only one, now released and re-made
  through a reset notification. The movie loop draws with the device directly and never goes through the engine, so
  ShowFrame now pokes the engine (a ClearBuffer, which runs LostDeviceRestore) when TestCooperativeLevel fails, and
  skips frames until the device is back.

## DXVK (pinned 3.2.1 by packaging)

- `dxvk.conf`: nothing needs setting for this game. The device asks for vsync (PRESENT_INTERVAL_ONE) already, so no
  frame cap is needed. Useful for testing only: `dxvk.hud = fps,frametimes`. Keep `d3d9.countLosableResources` at
  its default (true) so a leaked default-pool object still makes SetResolution's Reset fail loudly.
- *Verify 1*: `d3d9.deviceLossOnFocusLoss` exists in 3.2.1 and defaults to false (TestCooperativeLevel stays D3D_OK
  on alt-tab). If it defaults to true, set it false in the shipped `dxvk.conf`.
- *Verify 2*: whether DXVK applies `SetGammaRamp` on a windowed swap chain. It does not matter any more (SetGamma
  skips it outside exclusive mode), but if it does work, the slider could be enabled in borderless later.

## First-run test matrix

Run `pirates64.exe` from the game folder, each WindowMode (0, 1, 2) x with DXVK / without. DXVK ships as
`d3d9x64.dll` (user, 2026-11-13: so the original game keeps working), which `pirates64.exe` imports statically through a
generated import library; no code here loads or names the DLL. Deleting it therefore stops the exe from loading at
all, so "without DXVK" means whatever system-d3d9 fallback the packaging worker provides under that name (ask them;
not decided here):

| Action | Expect |
|---|---|
| Alt+Tab away and back; Win key; Win+D; click on a second monitor | borderless / windowed: no mode change, no black frame, game time and music paused while away, still drawing; exclusive without DXVK: mode change, recovers |
| Lock (Win+L) and unlock; UAC prompt; Ctrl+Alt+Del | recovers; cursor clipped again after return (borderless, exclusive) |
| Desktop resolution change while running | borderless window re-covers the monitor; no crash |
| In-game resolution change (options), accept and reject | borderless: window stays monitor-sized, picture rescales; mouse lands right |
| Any of the above during an intro movie | movie stops on focus loss (vanilla); with the system d3d9 a device loss mid-movie no longer breaks Reset |
| Mouse at a non-desktop resolution in borderless (e.g. 1024 x 768 on 2560 x 1440) | clicks land on what is drawn (menu, wheel over pedia) |
| `ClipCursor = 0` | cursor leaves the window freely |
| Options page | gamma greyed outside exclusive; Display Mode row changes the setting and asks for a restart |
| DXVK present, no Vulkan | the game's error message, not a crash |
| `/headlesstest` | no clip, no activation |
| Display scaled 125 % / 150 % (Settings > Display), each WindowMode | sharp picture (no Windows bitmap scaling); windowed client area exactly WindowWidth x WindowHeight pixels; clicks land right |
| Windowed, drag the window between monitors of different scale | frame changes, client area keeps its pixel size, no device reset, no blur |
| Two monitors, `Monitor = 2`, each WindowMode | borderless covers monitor 2; windowed opens centred on it; exclusive goes full screen on it; the options page's resolution list is monitor 2's; remarks line "Monitor 2: Direct3D adapter n" |
| `Monitor = 9` (no such monitor), and `Monitor` with the second monitor unplugged | primary, key kept in Config.ini |
| No `Config.ini`, `Monitor = 2` set by hand in an otherwise empty file | first-run resolution is monitor 2's desktop size |
| Options page with two monitors / with one | "Monitor" row shown / hidden; choosing another asks for a restart and writes `Monitor` |
| Windowed: drag the border, maximise, restore, Win+Left/Right snap, double-click the caption | back buffer re-created once at the end (not during the drag), picture sharp and the right shape, HUD and menus refit, mouse lands right; `WindowWidth` / `WindowHeight` in Config.ini are the new client size |
| Windowed: drag smaller than 640 x 480 | stops at a 640 x 480 client area |
| Windowed: options-page resolution change, also while maximised | window resizes where it is (restored first); accept / reject both work |
| Windowed: resize during an intro movie and during a sea battle | movie surface survives the reset (OnDeviceReset); no crash |
| Windowed at a resolution larger than the work area | window starts at the work area's top left, caption visible |
| Crash (any mode): pirates64_crash_*.txt / .dmp beside the exe | message box names both; the cursor is released; in exclusive full screen the box may be behind the game (not handled) |

**Timing "instant"**: log a QPC timestamp at WM_ACTIVATEAPP (TRUE) and at the first successful SwapBuffers after it
(OutputMainRemarksF to the remarks file); target one to two frames (16 to 33 ms at 60 Hz). `dxvk.hud =
fps,frametimes` shows any hitch with DXVK. Not instrumented in code yet.

## Open

- Live switching of the display mode (now: restart).
- ~~A "which monitor" setting~~: done (2026-11-13, `[Modern] Monitor`; docs/features/alt_tab.md "Added later").
  DPI awareness and the resizable window are in the same section.
- Running the game during a window drag (a timer-driven frame inside the modal sizing loop): not done; the game freezes
  until the drag ends.
