# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this project is

A static-disassembly reimplementation of **Sid Meier's Pirates!** (2004 Firaxis remake) in C++. The plan is to take the shipped 32-bit Windows binary, decompile/reverse it function-by-function, and reproduce its behaviour in modern C++ that runs natively on current systems — option 3 from the user's framing ("be a complete schizo and try to disassemble the whole game into C++").

**Goal (user, 2026-11-11): reconstructed source for the whole game that behaves the same as the original. Byte-exactness is not required** (the game's own code is LTCG and there is no PDB).

## Goals (agreed 2026-11-12)

What gets delivered, in priority order (when the first two conflict, the source wins):

1. **The source**: one tree that builds the complete game. Game code is ours, vendor libraries are linked, assets come from the player's own install.
2. **A game that works on a modern machine**, for other people to download and run, not only for us.

Two build configurations of the same tree:

- **Matching build**: cl 13.10, x86, against the original libraries. **It is an oracle only** (user, 2026-11-13): the gate compiles files with it and compares each function with the original. It will never be the complete game: Firaxis linked a modified Gamebryo (two added virtual functions and more, NOTES 2026-11-12 night) and the SDK's prebuilt libraries cannot be given them. Do not spend effort making it link or run as the whole game.
- **Modern build**: current MSVC, **x64**. **This is the build the game runs in, for the first time and from then on**; its engine is Gamebryo 1.2.2 from source with our patch, into which Firaxis's engine changes are ported. Behaviour is compared by running it against the original exe. Miles and Bink have x64 DLLs (9.x, from the med2 project); the audio calls need porting from the 6.6a API in this configuration only.

Method: **rebuild, do not swap.** Decompile the whole game band, build it (the modern build), then compare against the original. No reconstructed functions hosted inside the original process (the PEMF approach); the per-function gates from the earlier projects (structural audit against the original function, differential tracing) carry the correctness instead.

Features, on top of the faithful reconstruction and kept identifiable as changes:

- **In**: widescreen (correct mouse, the motivating bug) and alt-tab. These fall out of owning the code; no early hook or patch for them.
- **The deliverable, in the user's words (2026-11-13)**: "x64 + with alt-tab fixed + widescreen fixed (and modern resolutions added!) + WASD controls". So also in: modern resolutions in the options list (the original offers 4:3 only: `BuildModeList` filters `height * 100 / width == 75`), and WASD controls. User, same day: **alt-tab** must be instant ("dx9 with shit alt-tab. We need to make alt-tabbing instant"); decided the same day: **ship DXVK** next to the exe for that ("How about slapping DXVK on it and calling it a day?"), no D3D9Ex retrofit, no DX11; the original game and engine load `D3D9.DLL` by bare name (`render/Renderer.cpp`, `NiDX9Renderer.cpp`); the modern x64 build instead imports Direct3D 9 statically from `d3d9x64.dll`, DXVK's DLL renamed so the 32-bit original in the same folder keeps the system copy (user, 2026-11-13; `third_party/d3d9x64/`, `checks/lanes/packaging.md`); widescreen must work at **any** aspect ratio including ultrawide (no 16:9 bool); **WASD** is a numpadless control scheme for other people (the user is fine on the numpad), toggleable, its layout to be decided by us taking inspiration from the other projects (`docs/prior`); **widescreen**: whether to switch on Firaxis's dormant 16:9 path (`g_bWidescreen`, never written) or write our own was asked and is answered in `docs/features/` once the proposal there is agreed.
- **Allowed, opt-in, defaults vanilla**: gameplay changes. None are chosen yet.
- **Undecided**: where settings live (in-game, config file, launcher).
- **Not goals**: byte matching, a modding API (forks get that for free), the Challenge Pack launcher.

**The workflow is copied from the ck2 project at `D:\vault\ck2`** (repo shape, `LEDGER.md` / `NOTES.md` discipline, pinned target, headless scripted Ghidra). ck2 works from a full private PDB and Pirates! has none, so its PDB-driven gates (line gate, type extractor, contribution delink) do not exist here; `NOTES.md` lists what carries over. **Read `LEDGER.md` first, and grep `NOTES.md` before concluding anything is new.**

The modern build plays the whole game from the reconstructed source in `src/` and is released; the repository is public (2026-12-03), with the modern build's libraries checked in under `third_party/` so a clone builds on its own. `STYLE.md` has the rules for writing the source. What is not decided is listed in `LEDGER.md` under Open: **don't invent answers to those.**

## Commands

```bash
python tools/pirlib/paths.py                 # resolve paths + hash-check the pinned Pirates!.exe
python tools/pirlib/rich.py "Pirates!.exe"   # Rich header: toolchain / object census
python tools/ghidra/mkproject.py [--force]   # import + auto-analyse into build/<target>/ghidra (once)
python tools/ghidra/gproj.py                 # open the project read-only, print a summary
python tools/ghidra/export_facts.py          # functions/symbols/data/calls TSV -> build/<target>/ghidra/facts
```

The whole analysis pipeline, in order, is in `LEDGER.md` ("The pipeline"). Day to day:

```bash
python tools/ghidra/decomp.py <rva|name> [--asm]        # decompiled C of a target function, with callers and callees
python tools/gate/tucheck.py <file.cpp> [--diff NAME]   # compile with cl 13.10, compare each claimed function with the original
python tools/gate/strict.py <file.cpp> | --all [--show NAME]   # what tucheck leaves out: strings, floats, small values, per-call constant arguments, vtables -> results/strict
python tools/map/fnmap.py                               # the retail05 <-> gog function and data map -> build/map
```

- `decomp.py` output already carries Adam Milazzo's names, struct fields, enums and parameter lists (brought across from the 2005 database through the map) and the Gamebryo / D3DX / Windows types.
- `build/idb/idb_types.h` and `idb_globals.h` (generated by `tools/types/mkheader.py`) are the game's structs and globals as C++; the gate puts `build/idb` on the include path.
- The gate compiles **without `/GL`**, so its comparison is structural (instruction similarity, callees, constants, globals), and a function is tied to its original by a row in a `claims.tsv` next to the source (decorated symbol, gog rva). `tests/pilot/` is the worked example.

**Two images are analysed side by side.** `config.toml` `[targets]`: `gog` is the target (the 2007 compile, `artifacts/target/gog/Pirates!.exe`) and the default for every tool; `retail05` is the 2005 compile at the repo root, kept because Adam Milazzo's database and the pvp project's addresses are for it. `PIRATES_TARGET=retail05 python tools/...` runs a tool on the other one. Per-target output is under `build/<target>/`. **An address means nothing without its target**: the two compiles do not share addresses.

Machine-specific paths live only in `config.toml`. The Ghidra install is shared with ck2. The disassembler is **scripted Ghidra via PyGhidra**; the IDA + ida-pro-mcp setup (`.mcp.json`) is superseded, though `pirates.idb` (Adam Milazzo's annotations) is still the source of prior names.

## What's actually in the directory

This is a verbatim copy of the retail install:

- `Pirates!.exe` — PE32 i386 GUI binary, ~3.3 MB, **v1.0.2.0 build 30927**, Firaxis. This copy is the 2005 compile with patches in `.text` (`retail05`). **The target is the GOG exe (2007 compile, same version number), at `artifacts/target/gog/Pirates!.exe`**; see Commands.
- `ChallengePack.exe` — separate .NET assembly (the Challenge Pack DLC launcher). Different tech stack; treat as a side-quest, not part of the main RE work.
- `Mss32.dll` + `miles/win32/*.m3d`,`*.asi`,`*.flt` — Miles Sound System runtime. Audio goes through this.
- `binkw32.dll` + `Assets/Bink/*.bik` — RAD Bink Video for intro/logo movies.
- `msvcp71.dll`, `msvcr71.dll` — **Visual C++ 2003 (MSVC 7.1)** runtime. The original was built with MSVC 2003 — useful for matching calling conventions, name-mangling, RTTI layout, and CRT behaviour during decompilation.
- `Assets/Pak[0-8].FPK`, `Assets/lang0.FPK` — proprietary pack archives holding most game data. Format is undocumented; an unpacker is one of the first tools that'll be needed.
- `Assets/Bink/`, `Assets/Sounds/`, `Assets/Interface/`, `Assets/Shaders/FX/` — loose assets outside the FPKs. Sounds are plain `.wav`; shaders are FX (D3D9 effects).
- `Support/readme_*.htm` — the shipped HTML readme. Has install/system info, not game internals.
- `custom/` — user-replaceable DDS textures (flags, sail emblems). Useful as a known-format reference when figuring out asset loading.
- `milessrc/` — **Miles Sound System 6.6g SDK source** (in-tree). Headers + lib + 98 source files. The right version-match for Pirates!'s Mss32.dll. See "Working notes" below.
- `*.url` — marketing bookmarks. Ignore.

## Working notes for the RE effort

A few facts worth keeping in mind that aren't obvious from listing files:

- **32-bit, i386, MSVC 7.1, single binary.** Decompilers (Ghidra, IDA, Binary Ninja) all handle this comfortably.
- **Two tiers, per the Rich header:** 161 `/GL` (LTCG) C++ objects built with cl 13.10.3077, and about 570 non-LTCG objects from statically linked libraries. LTCG functions can have whole-program custom calling conventions.
- **Statically linked middleware: Gamebryo 10.1.0.0** (NiMain, NiAnimation, NiCollision, NiDX9), D3DX, zlib, libpng.
- **RTTI is off.** The image has four type descriptors, all CRT/STL. Class hierarchies cannot be recovered from MSVC RTTI.
- **No base relocation table**, and the section table has been rewritten by some tool (page-rounded virtual sizes, empty `.modCode` / `.modData` sections appended). Origin not yet established.
- **The image names its PDB** (`c:\Projects\branches\piratespcpatch\Pirates\Release\Pirates!.pdb` in the 2005 compile) but we do not have it.
- **External middleware (Miles, Bink) stays as-is.** Stable C-ABI DLLs that the shipped binary links against. Decomp surfaces them as ordinary imports; keep calling `Mss32.dll` / `binkw32.dll` directly. Replacing them would diverge from original behaviour without solving anything — the compat issues live in `Pirates!.exe` itself.
- **Pirates!'s `Mss32.dll` is MSS 6.6a (2004 build).** Confirmed by the embedded `DLS Listing - Version 6.6a` and `MIDI Listing - Version 6.6a` copyright strings. Ignore the PE resource `FileVersion: 3.0.0.0` — RAD never updated VERSIONINFO across major bumps; that field is stale stub metadata on most of their middleware.
- **Miles SDK source at `milessrc/` is version 6.6g** (`mss.h` defines `MSS_VERSION "6.6g"`). 6.6g vs 6.6a is patch-level drift — same major.minor — so signatures and struct layouts match closely. **Use this as the primary semantic reference for any Pirates! code path that touches Miles.**
  - `milessrc/include/mss.h` — full Miles API header (~5500 lines).
  - `milessrc/lib/mss.lib` — companion lib.
  - `milessrc/src/` — 98 files of MSS implementation: DSP (autopan, bandpass, chorus, compress, flange, parmeq, phaser, allpass, delay, ringmod, shelfeq, lowpass/highpass), DLS synth + parsing, MIDI ↔ XMI, MP3 codec, EAX/IA3D headers, hand-written x86 math asm (math_a / math_amd / math_sse).
- **Miles + bitness:** No x64 build of MSS exists pre-9.x. Going 64-bit would require either porting 6.6g ourselves or jumping to a much later MSS — which the user's domain knowledge says involves significant API churn (don't assume compat). This is a real constraint behind the 32-bit Windows default, not just a stylistic choice.
- **MSS 9.3 SDK at `D:\vault\milesss-v9.3b` is not a reference for 6.6a work.** Don't use 9.3 headers, libs, or PDBs to type or explain the original's Miles calls — too much API drift between 6 and 9 to trust. Miles 9.x is, however, what the x64 modern build will link (user, 2026-11-12: "a bit of a porting work but nothing back-breaking").
- **We have Bink *headers*** (no source — location TBD). Enough to correctly type Bink imports during decomp (`BINK*`, `BINKBUF*`, function signatures, enums) instead of reverse-typing from call sites. Execution still goes through `binkw32.dll`.
- **FPK archives are the gating item for asset work.** Until the format is reversed, the game's data model can only be inferred from code. There may be community tools for this (Pirates! has had a modding scene); check before writing one from scratch.
- **D3D9** is the rendering API (FX shaders confirm this). Keep it; it still works on Win11. Render-backend abstractions are a not-yet-decided question, not a default.
- **The matching build is 32-bit Windows**, like the original. That keeps Miles/Bink/D3D9 ABI-compatible, makes behaviour comparison against the original straightforward, and avoids whole categories of pointer-size and FP-semantics divergence during decomp. **x64 is a goal for the modern build** (user, 2026-11-12; see Goals). Linux (x86-64, PR #1, ratherDashing) and macOS (arm64, PR #3, scottso) builds were contributed and merged (2026-12-08 and 2026-12-09); both reuse `linux/` (SDL3, the winshim, a Miles replacement, FFmpeg for Bink, DXVK natively on Linux), and the macOS build adds `macos/` (`python build.py --mac`, `docs/features/macos_port.md`). The macOS build renders through `libd3d9metal` (`macos/d3d9metal/`, our own D3D9-on-Metal library exporting `Direct3DCreate9`; details in `docs/features/macos_port.md`; building, running and command-line options are in `macos/README.md`), which is linked in unconditionally (default since M6, 2026-12-10). DXVK is no longer selectable on macOS: M8 (2026-12-11) removed the option, the DXVK build, MoltenVK and the Vulkan loader from the Mac build (Windows and Linux keep DXVK). The Metal renderer reached upstream with PR #6 (merged 2026-12-12); `macos-metal` carries the later work (M7, M8, prewarm). It implements only the Direct3D 9 calls, formats and shader versions (1.1) the game uses today (no cube or volume textures, for one). It supports 2x and 4x MSAA (the Apple GPU maximum) with alpha-to-coverage, and the macOS build defaults to 4x (`PIRATES_D3D9METAL_MSAA`, 2026-12-12). Shared code that uses anything new checks the device's caps and falls back when it is missing; adding it to `libd3d9metal` is the macOS maintainer's work, not a condition for the Windows change (user, 2026-12-12). Neither changes the Windows builds; their shared-code changes are `#if` branches.
- **Compiler choice is split by component:**
  - Greenfield code, tooling, build scripts, anything standalone → **modern MSVC (VS2022)**. Modern C++, working tooling (ASAN, TTD, decent IntelliSense), targets 32-bit i386 fine.
  - The hook DLL is a special case. Calling conventions, plain struct layouts, and vtable layouts for single/multiple inheritance are stable enough across MSVC 7.1↔2022 that simple hooks work fine. **STL ABI is not stable** — `std::string`, `std::vector`, `std::map` have different layouts. Exceptions and RTTI also don't survive a compiler mismatch.
  - For hooks at clean C-style API surfaces (DirectInput, Win32 messages, D3D9, Miles, Bink) — modern MSVC is fine, no STL on the boundary.
  - For hooks deep in the game's own C++ logic (UI, save/load, internal subsystems) — boundary types include STL. Two real options: write VS7.1-layout adapter structs (`vs7_string`, etc.) and never let real STL types cross, OR install **VS2003 specifically for the hook DLL**. The right call depends on volume of deep-hook work; defer the decision until we actually hit it.
  - DON'T pretend "boundary discipline" makes STL on the seam go away — for hooks of existing C++ functions, the boundary types are dictated by the original's signatures, not by us.

## Build / run / test

The as2 project's shape (`D:\vault\as2`): one MSBuild project at the repo root, `pirates.sln` / `pirates.vcxproj`, over one tree, `src/`. Debug and Release, Win32 and x64.

```bash
python build.py --matching            # Release|Win32 with the original toolchain -> build/msbuild/Win32/ReleaseMatching/Pirates!.exe
python build.py [-b] [-d] [--no-pdb]  # as2's shape: package release/Pirates64.7z from the built Release|x64; -b builds first
python build.py --dev [-p x64|Win32] [--debug] [--compile]   # only build the modern game (installed VS, C++ latest); --compile: no link
```

- **Matching** is `/p:PiratesMatching=true`: the extracted VS .NET 2003 (cl 13.10.3077 `/GL`, link 7.10 `/LTCG`), the Feb 2003 Platform SDK, DirectX Summer 2004, the Gamebryo 1.1.2 libs, Miles. It builds and links. Its flags (`/O2 /GL /MD /GR-`) are a guess, not measured against the game. cl and link go through `tools/toolchain/vc71shim.cs` (built by the project into `build/vc71shim`) because they cannot read MSBuild's UTF-16 response files; the D4002 / LNK4044 warnings about unknown switches are expected.
- **Modern** builds, links and runs the placeholder for x64 and Win32. It does not use the original's libraries (they exist only for x86 and VC7.1): the engine is **Gamebryo 1.2.2 built from source** with our port patch (`python tools/gamebryo/port.py prepare`, `build [--x86]`, `props`; the patch is `third_party/gamebryo-1.2.2/port.patch`, the source itself stays in `artifacts/`), D3DX is the redistributable d3dx9_43, Miles is 9.3. 1.2.2 is not 1.1.2: nine engine functions the game calls are missing from it (NOTES 2026-11-12). Game code is compiled `/permissive-` (the port patch qualifies the engine templates' dependent names); the engine's own `.cpp` files stay `/permissive`. Bink (med2's binkw64 / binkw32) is linked; the Miles 6.6 to 9.3 differences are handled with `#ifdef PIRATES_MODERN` at the call sites, with med2's `sound2_impl.inl` as the reference (NOTES). `PIRATES_BUGFIX` / `PIRATES_MODERN` are defined only here. Flags are as2's modern set (user, 2026-11-12): `/arch:AVX2` with `src/cpu_gate.cpp` as the entry point, `/fp:fast`, `/MT`, exceptions off, unity build, whole-program optimisation.
- The placeholder `src/scaffold.cpp` is gone (2026-11-13): `src/platform/WinMain.cpp` is the real entry. The modern build does not link until enough of the game is written. New source files are added to `pirates.vcxproj` by hand, as self-closing `<ClCompile Include=... />` lines.
- **`STYLE.md` is how `src/` is written and laid out**: files by subsystem (`src/<subsystem>/<File>.cpp`, directories made as their first file lands), no addresses in source, `PIRATES_BUGFIX` / `PIRATES_MODERN` for anything that is not the original's. `checks/claims/<File>.tsv` ties each function to its original, `checks/known_different.tsv` and `checks/provisional_names.tsv` hold the exceptions, `python tools/gate/progress.py` counts. There is no test runner beyond the gate.
- `pirates.user.props` (untracked; copy the `.example`) sets `PiratesGameDir`, the debugger's working directory.

To run the original game for reference behaviour, launch `Pirates!.exe` directly on a Windows machine — it works on Win11 in most cases, with the usual caveats that motivated this project (compatibility quirks on modern hardware).

## House rules (from global CLAUDE.md, worth restating for this project)

- The user is an expert in C++/Python/C#. Skip tutorial-level explanations.
- For open-ended tasks, ask what's actually wrong before reading code, and read the relevant system end-to-end before patching.
- Flag improvements; don't silently overengineer.
- Don't fabricate commands, file paths, or "common tasks" that haven't been established. If the answer is "we haven't decided yet," say that.
