# Instant alt-tab: DXVK, and a borderless window by default

Status: proposal, 2026-11-13. Direction from the user: ship DXVK's `d3d9.dll` with the game, with no D3D9Ex retrofit and
no D3D11 port. Read from `src/` and the Gamebryo 1.2.2 source unless a line says otherwise. **DXVK behaviour is from
DXVK's documentation and general knowledge, not tested on this game.** The items marked *verify* need a run.

## What the original does, and why its alt-tab is slow

- **The device** (`render/Renderer.cpp` CreateRenderer):
  - It is the window's size and is exclusive full screen when `FullScreen = 1` (the default). Adapter = FullScreen − 1.
  - The back buffer is X8R8G8B8 / D24S8, vsync, DISCARD, 2 back buffers and **lockable**: the movie player's non-stretch
    path locks it.
- **The window** (`platform/Application.cpp` CreateGameWindow):
  - Full screen is `WS_POPUP`; windowed is a captioned window at (W/8, H/8).
  - WndProc handles **WM_ACTIVATE only**. OnDeactivate (`platform/WinMain.cpp`) pauses the audio and sets
    `GF_UnkPaused`. OnActivate resumes both and draws a black full-screen quad.
  - Keys and mouse are dropped while inactive (`input/Input.cpp` FilterInputMessage). There is no ClipCursor, no
    WM_ACTIVATEAPP and no WM_SIZE handling.
- **Lost devices are the engine's job.** NiDX9Renderer calls LostDeviceRestore (TestCooperativeLevel) from BeginPaint,
  SwapBuffers, ClearBuffer and SetCameraData.
  - While the device is lost the frame is skipped; on NOTRESET it calls `Recreate()`. Recreate releases the default-pool
    VBs and IBs, the rendered textures and the shaders' lost-device state, then calls `Reset` and rebuilds them
    (`NiDX9Renderer.cpp` 820..985 and 4592).
  - The game registers no lost or reset callback. The one game-owned D3DPOOL_DEFAULT resource is the Bink surface or
    texture (`platform/MovieAndGamepad.cpp`); a Reset during a movie fails (D3DERR_INVALIDCALL).
- **Why exclusive alt-tab is slow:**
  - leaving exclusive mode is a display-mode change (when the game mode is not the desktop mode), seconds on modern
    monitors and HDR setups;
  - the device is lost for as long as the game is away, and the game loop spins (PEMF measured about 8,000 iterations a
    second);
  - coming back is another mode change, then Reset and the rebuild of every default-pool object.
- **Managed pool**: the engine's textures and static VBs and IBs are D3DPOOL_MANAGED (NiDX9SourceTextureData,
  NiDX9SourceCubeMapData, NiVBSet, the IB manager's default argument). This confirms the project note: a D3D9Ex retrofit
  would have to rewrite those uploads. It is moot now.

## What DXVK changes

- **Device loss**: DXVK's D3D9 does not report a lost device on focus loss. TestCooperativeLevel stays D3D_OK, so the
  engine's Recreate path is never taken on alt-tab. *Verify* in the shipped version that `d3d9.deviceLossOnFocusLoss`
  exists and defaults to off.
- **"Exclusive" full screen** under DXVK on Windows is emulated: the window is made full screen and the display mode is
  changed only if the requested size differs from the desktop's. **A mode change is still a mode change**: exclusive at a
  non-desktop resolution still blanks the monitor on alt-tab.
- **Borderless is therefore still the right default under DXVK.** The window is always the desktop resolution, so no mode
  change ever happens. It is also the only mode that is fast **without** DXVK: a windowed device is not lost on alt-tab.
- **Requirements**: a Vulkan driver. DXVK 2.x needs Vulkan 1.3; the 1.10.x line is the fallback for older drivers.
  Without a usable driver, `Direct3DCreate9` fails and InitEngine shows "Unable to initialize DirectX" (the game's own
  message). DXVK ships 32-bit and 64-bit `d3d9.dll`: the x64 one for the modern build, the x32 one for a modern Win32
  build. D3DX (`d3dx9_43`) works on top of DXVK's d3d9, because it only calls the device through its interface.
- **dxvk.conf** (shipped next to the exe, nothing set by default):
  - `d3d9.maxFrameRate`: a cap when vsync is off;
  - `d3d9.presentInterval`: force vsync on or off;
  - `dxvk.hud`: fps and frametime, for the verification below;
  - `d3d9.samplerAnisotropy`: optional;
  - `d3d9.countLosableResources`: keep the default, so that SetResolution's Reset still fails loudly if a default-pool
    object leaks.

## Loading d3d9 from the game's folder ("system only")

- **Facts**: there is no static import of d3d9 in the original (lead's reading of the GOG image). `src/` loads it by bare
  name twice: `render/Renderer.cpp` GetSupportedShaderVersions and ChooseDeviceDesc. The engine loads it once
  (`NiDX9Renderer.cpp` 317..321: `D3D9D.DLL` first, in `_DEBUG` builds only). d3d9 is not a KnownDLL on this machine
  (registry checked), and `pirates.vcxproj` / `pirates.configurations.props` contain nothing that forces the system
  directory (no manifest, no delay-load, no SetDefaultDllDirectories).
- **Probes** (`build/tmp/d3d9probe`, x86, modern cl, each exe run as `Pirates!.exe` and under another name, with a
  dummy `d3d9.dll` beside it). These are the actual results on this machine:

  | Variant | Bound copy |
  |---|---|
  | `LoadLibrary` of binkw32, Mss32, d3dx9_43, then `LoadLibrary("D3D9.DLL")` | the exe-folder copy, both names |
  | the same, checking before the bare load | no d3d9 loaded after any of the three (d3dx9_43 does not pull it in at load time) |
  | **static import** (`d3d9.lib`, direct `Direct3DCreate9` call) | the exe-folder copy at process start, both names; a later bare `LoadLibrary` returns the same module |
  | static import, no local `d3d9.dll` | `C:\WINDOWS\SYSTEM32\d3d9.dll`, and the device is created normally |

  `sysmain.sdb` has no entry for Sid Meier's Pirates!. So **no compatibility shim keyed on the exe name, and no pinning
  by another DLL**, on this machine. The pirates-d3d9-hook README's "separate process" fits the Steam wrapper (a process
  whose application directory is not the game's folder). That is inferred, not shown, and it does not apply to our exe.
- **Recommendation: link d3d9 statically in the modern build, with no path logic.**
  - The game's two call sites (GetSupportedShaderVersions, ChooseDeviceDesc) call `Direct3DCreate9` directly.
  - The engine's LoadLibrary / GetProcAddress in `NiDX9Renderer.cpp` is replaced the same way through the port patch,
    and the `D3D9D.DLL` attempt goes. Otherwise a Debug build on a machine with the old SDK's debug runtime would
    bypass DXVK.
  - The loader's application-directory-first order picks `.\d3d9.dll` (DXVK) when it is there, and System32 when it is
    not.
  - The 2004 reason for LoadLibrary (a friendly "requires DirectX 9.0c" instead of a loader error) no longer applies:
    every supported Windows has d3d9.
  - The cost: no automatic fallback when DXVK is present but Vulkan is not. `Direct3DCreate9` returns NULL and the game
    says "Unable to initialize DirectX". The fallback is deleting the DLL, which is the user's own framing. An automatic
    fallback (then loading `<system dir>\d3d9.dll` by full path) is possible later if it proves needed.
- **Superseded in part (user, 2026-11-13: "rename the d3d9 dll so we're nice to the og game")**: the release sits flat
  in the game folder, where a 64-bit `d3d9.dll` would stop the 32-bit original. On x64 the static import is now
  `d3d9x64.dll` (an import library from `third_party/d3d9x64/d3d9x64.def`, in place of `d3d9.lib`), and DXVK ships under
  that name. So the system copy is never used by our exe, and deleting the DLL is no longer a fallback: the exe does
  not start without it. Nothing in DXVK 3.2.1 is keyed on its own file name (config by exe name, `dxvk.conf` from the
  current directory, log `<exe>_d3d9.log`). Two side effects, both from D3DX's DLLs looking for `d3d9.dll` by name:
  D3DX9_43 calls `DebugSetMute` only if a `d3d9.dll` is already loaded (GetModuleHandle first), and D3DCompiler_43
  loads one (GetModuleHandle, then LoadLibrary) to validate shaders it compiles, so the system d3d9.dll can come
  into the process for that, with no device made on it (checks/lanes/packaging.md).

## What the game still does itself (recommendation)

1. **Window mode**: a new Config.ini key, `WindowMode = 0` windowed, `1` exclusive, `2` borderless. The default is 2.
   `FullScreen` is still written (WindowMode != 0) so the vanilla exe can read the same file.
   - Borderless: a `WS_POPUP` window covering the monitor and a windowed device. The back buffer is the resolution
     setting, stretched on Present, so the slider still means "render resolution". The mouse is scaled client → back
     buffer (widescreen.md, item 3).
   - Exclusive and windowed stay selectable.
2. **Focus loss: keep vanilla.** Game time stops (`GF_UnkPaused`) and the audio pauses. A pirate game that keeps running
   while you read a wiki would be a gameplay change. While inactive, the frame loop is throttled (about 20 ms sleep per
   frame), which removes the busy spin; the window still redraws, so it is not black on a second monitor.
3. **No black quad on activate** in borderless. OnActivate's quad exists to hide the frame after a device restore; with
   instant alt-tab it is a visible black blink.
4. **Cursor**: clipped to the client area while active in borderless and exclusive, released on deactivate and re-applied
   on activate. Never clipped in windowed mode. This stops second-monitor clicks from stealing focus mid-battle.
5. **Remaining causes of device loss** (system d3d9 only; DXVK either has none or treats the case as fatal): the lock
   screen and the secure desktop (UAC, Ctrl+Alt+Del), another program's display-mode change, a driver reset (TDR), a
   monitor being plugged or unplugged, and RDP.
   - The engine's handling covers these, except the Bink surface: the movie player must release it on loss (an
     `AddLostDeviceNotificationFunc` / reset callback) or stop the movie.
   - PEMF's crashes after Reset came with its own hooks alive; their notes say the stock game survives the same test.

## Places to change (all `PIRATES_MODERN`)

1. `platform/WinMain.cpp` LoadConfigFile / WriteConfigFile: `WindowMode`. InitEngine: exclusive only for mode 1.
2. `platform/Application.cpp` CreateGameWindow: borderless covers the monitor that holds the window, and its size does
   not follow `WindowWidth` / `WindowHeight`.
3. `platform/WinMain.cpp` SetResolution: in borderless, no AdjustWindowRect or MoveWindow; only `Recreate(w, h)`.
4. `render/Renderer.cpp` GetSupportedShaderVersions and ChooseDeviceDesc: call `Direct3DCreate9` directly; no
   LoadLibrary. `pirates.vcxproj` already links `d3d9.lib`.
5. The port patch, `NiDX9Renderer.cpp` (the DX library load): `Direct3DCreate9` directly, with no `D3D9D.DLL`.
6. `platform/WinMain.cpp` OnActivate: no black quad unless exclusive.
7. `render/FrameRender.cpp` RenderFrame (and the menu loops that do not go through it): sleep while
   `!g_app.m_bActive`.
8. `platform/Application.cpp` WndProc: ClipCursor on WM_ACTIVATE and WM_SIZE, released on deactivate and WM_DESTROY.
9. `platform/MovieAndGamepad.cpp`: release and re-create the Bink surface around a device loss.
10. `render/Renderer.cpp` SetGamma: `SetGammaRamp` does nothing for a windowed device on the system d3d9, so the gamma
    slider is dead in borderless. *Verify* what DXVK does; if it is also dead, apply gamma in a final pass. That is a new
    render step: it needs your go-ahead, see the open questions.
11. Packaging (`build.py` or the release step): DXVK's x64 and x32 `d3d9.dll`, the licence (zlib), and an empty
    `dxvk.conf`.

That is 11 places.

## How to verify "instant"

- Log a QPC timestamp at WM_ACTIVATE (active) and at the first successful SwapBuffers after it, through the game's
  remarks; `dxvk.hud = fps,frametimes` shows any hitch. The target is one to two frames.
- The matrix: Alt+Tab, the Win key, Win+D, a click on a second monitor, a UAC prompt, Ctrl+Alt+Del, lock and unlock,
  monitor off and on, a desktop resolution change, and a change in the in-game resolution slider. Run it with DXVK, with
  the system d3d9 (DLL removed), on x64 and on x86. Also check that DXVK present with no Vulkan gives the error message
  and not a crash.

## Added later (2026-11-13): DPI awareness, the monitor choice, resizable windows

- **DPI** (`pirates.manifest`, embedded in the modern exe): per-monitor v2. Window sizes, monitor rectangles and mouse
  positions are physical pixels, so a client area of W x H is the W x H back buffer on a scaled display (125 %, 150 %)
  instead of being bitmap-stretched by Windows. Windowed frames are sized with `AdjustWindowRectExForDpi` at the
  monitor's DPI (CreateGameWindow: `GetDpiForMonitor`; SetResolution and WM_GETMINMAXINFO: the window's DPI).
  `WM_DPICHANGED` (windowed only) keeps the client area's pixel size and takes Windows' suggested position; a
  borderless or full-screen window keeps covering its monitor.
- **Monitor** (`[Modern] Monitor`): 0 the primary (default), N the N-th of `GetMonitorList`'s order: the primary first,
  then the others by left edge, then top edge. A number past the last monitor is the primary for that run (the key is
  kept). Borderless covers that monitor; windowed opens centred on its work area (top-left when larger than it);
  exclusive puts the window at its corner. The Direct3D adapter in every mode is the one whose `GetAdapterMonitor` is
  that monitor (`render/Renderer.cpp` FindGameMonitorAdapter; adapter 0 with one monitor), so the options page's mode
  list and the first run's default resolution (the monitor's registered mode) are that monitor's. Options page:
  "Monitor", shown only with more than one, after a restart like Display Mode.
- **Resizable window** (WindowMode 0): a sizing border and a working maximise button. When a drag ends
  (WM_EXITSIZEMOVE) or the window is maximised, restored or snapped (WM_SIZE outside a drag), `SetResolution` takes the
  client size (back buffer `Recreate`, the cameras and the interface refit as for an options-page change) and
  Config.ini is written, so the size is the saved resolution. During a drag nothing is reset: the old frame is
  stretched, and the game is frozen (Windows' modal sizing loop holds the thread; a timer-driven frame inside it was
  not done: the game's loops are not frame callbacks). Smallest client area 640 x 480 (WM_GETMINMAXINFO). The options
  page's resolution row resizes the window where it is (restoring it first if maximised) instead of the original's move
  to (W/8, H/8) of the primary monitor.

## Open questions

1. Gamma in borderless: add a gamma pass (a new render step), or drop the slider outside exclusive mode?
2. Throttled redraw while unfocused (proposed), or a full stop until reactivated?
3. Cursor clipping on by default in borderless (proposed), or opt-in?
