# Ledger

Scannable status. `NOTES.md` holds the reasoning and the evidence; this holds the state.
Update this when a number moves, not when a thought occurs.

Target: `artifacts/target/gog/Pirates!.exe`, the GOG exe: 3,323,288 bytes, PE32 x86, v1.0.2.0 build 30927, linked 2007-02-16.
Second image, not the target: `Pirates!.exe` at the repo root (`retail05`, the 2005 compile, patched), kept for the function map.
Product: **C++ source that behaves the same as the original** (not byte-exact). Goals: `CLAUDE.md`, "Goals".

---

## The one-line status

Target is the GOG exe. Its `.text` is half Gamebryo 1.1.2 and Summer 2004 D3DX, byte for
byte; the game's own code is one 1.2 MB band of 2,894 functions. The 2005 compile maps onto
it almost one to one, so Adam Milazzo's names, types and comments are on the target. The
original toolchain builds through `pirates.vcxproj`. The modern x64 build plays the whole game from `src/`, and is
released (`changelog.txt`). Gate, 2026-12-03 (`python tools/gate/progress.py`): 2,502 of the 2,895 functions claimed,
1,895 done (65.5% of the functions, 41.4% of the bytes), 347 open.

## The work queue, measured (target `gog`)

| band | RVA | functions | bytes | state |
|---|---|---|---|---|
| game (LTCG) | 0x1000 - 0x134410 | 2,894 (+101 library COMDATs, 6,243 bytes) | 1,196,471 | **to reconstruct**. 248 hand-named, 2,105 with a prototype and argument locations from IDA |
| Gamebryo 1.1.2 | from 0x134410 | 3,611 | 636,071 | vendor libs, 3,329 vendor names, demangled |
| D3DX9 Summer 2004 (with its libjpeg / libpng / zlib) | after Gamebryo | 2,009 | 742,328 | vendor lib, 1,775 vendor names |
| CRT / ATL static pieces | scattered | 25 | 1,707 | vendor |
| unclaimed inside the library bands | | 2,148 | 129,990 | library code that did not match byte for byte, and the static initialisers at the end of `.text` (466 of them, in the CRT's table at RVA 0x317000). Not examined |

`python tools/libmatch/coverage.py` regenerates this (`build/gog/libmatch/owners.tsv`).

## The pipeline, in order (each step idempotent; all of it is the default target unless `PIRATES_TARGET` says otherwise)

    python tools/ghidra/mkproject.py                      # import + auto-analyse
    python tools/libmatch/match.py <tag> <libs>           # x3: gamebryo, d3dx9, vc71 (NOTES has the arguments)
    python tools/ghidra/apply_names.py build/gog/libmatch/*.names.tsv
    python tools/ghidra/export_facts.py
    python tools/map/fnmap.py                             # retail05 <-> gog; needs both targets' facts and build/idb
    python tools/ghidra/mkfuncs.py build/map/newstarts.gog.tsv
    python tools/map/xlate_idb.py                         # IDA export re-addressed -> build/gog/idb
    python tools/ghidra/apply_idb.py
    python tools/ghidra/apply_names.py build/gog/libmatch/*.names.tsv    # again: vendor names stay primary
    python tools/types/mktypes.py                         # library types PDB with cl 13.10
    python tools/types/import_types.py
    python tools/ghidra/demangle.py
    python tools/idb/export_types.py                      # IDA types, typed data, prototypes (needs idalib)
    python tools/types/import_idb_types.py
    python tools/types/mkheader.py                        # build/idb/idb_types.h, idb_globals.h
    python tools/ghidra/export_facts.py
    python tools/libmatch/coverage.py

Working on a function: `python tools/ghidra/decomp.py <rva|name> [--asm]`, then
`python tools/gate/tucheck.py <file.cpp> [--diff NAME]`.

The modern build's narrowings: `python tools/modern/c4244.py [--update]` compiles Release|x64 with C4244 an error
and fails on any site not in `checks/c4244_baseline.tsv` (keyed by file, warning text and source line text, not line
numbers). The baseline only shrinks: `--update` takes out the sites that went; a new narrowing gets a type or a cast
that says it is meant, not a row.

## Settled

| | |
|---|---|
| Target pin | Two images in `config.toml` `[targets]`, both hash-checked by `tools/pirlib/paths.py`: `gog` (default, the target) and `retail05`. `PIRATES_TARGET` selects; output under `build/<target>/` |
| The three builds | **2005-07-06 compile** = retail 1.02 (3,325,952 bytes), ours (the same plus patches and two empty sections) and Adam Milazzo's database. **2007-02-16 compile** = GOG (3,323,288 bytes, sha256 `6e88b90e...`), and Steam is that code under a packer (1,189,888 bytes on disk, `5342209c...`); PEMF and the nicolas-found42 project are keyed to it. NOTES, "Three builds" |
| Tiers | Rich header: 161 `/GL` C++ objects (cl 13.10.3077) and about 570 non-LTCG objects. Identical in both compiles apart from the import count (516 / 518) |
| RTTI / relocations | RTTI off (4 type descriptors, all CRT/STL); no base relocations |
| Ghidra projects | `build/gog/ghidra`: 11,260 functions; vendor names demangled, IDA's names / comments / types / prototypes carried over through the map, library types from the compiler's own PDB. Holds a second program, `libtypes.exe`, the source of those types. `build/retail05/ghidra`: IDA annotations (`apply_idb.py`) and the vendor names, 11,151 functions |
| IDA annotations (`retail05` addresses) | `tools/idb/export_names.py` -> `build/idb`: 10,401 functions, 32,275 comments, 460 local types. Of its 1,161 "user" function names, 808 sit on library code; **247 are in the game band** |
| Toolchain | cl 13.10.3077 / link 7.10.3077 at `artifacts/toolchain/vs2003`, with the Platform SDK Feb 2003, the DirectX Summer 2004 SDK, the Gamebryo 1.1.2 SDK and Miles on INCLUDE / LIB (`tools/toolchain/vc71.py`). `tools/toolchain/smoke.py` compiles `/GL`, links `/LTCG` against NiMain, NiAnimation, NiCollision, NiDX9Renderer, d3dx9 and mss |
| Function map | `tools/map/fnmap.py` -> `build/map`: 10,762 pairs between the two compiles, 10,621 instruction-identical; 11,811 data addresses. The game band differs in 36 functions |
| Build | `pirates.sln` / `pirates.vcxproj` (as2's shape), `build.py`. Matching: cl 13.10 `/GL` + link 7.10 `/LTCG` through MSBuild, builds. Modern (as2's flag set, x64): stops in the Gamebryo 1.1.2 headers |
| Game data | `tools/fpk/unfpk.py` -> `unpacked/` (tracked in git; the FPK archives themselves are not): 15,116 files, 847 MB, no name in two archives. 8,610 `.kf`, 3,344 `.dds`, 1,249 `.nif`, 1,180 `.kfm`, and the text / ini / csv tables |
| Prior work, surveyed | PEMF: about 1,300 distinct addresses, `src/core/game.h` (97 KB of structs), `docs/GAME_API.md`; GOG build. pvp: the ship battle on retail 1.02, a dozen functions and the ship table layout. Pirates-Unbound: widescreen patches, Steam / GOG build. nicolas-found42: Ghidra output for all 8,181 functions of the GOG build with placeholder names, generated C++ candidates (6 of 7,862 byte-matched), 562 vtable records; no names |

## Open

1. (closed 2026-11-12: repinned to the GOG exe.)
2. (closed 2026-11-12: the function map exists, `build/map/fnmap.tsv`; 2,944 of 2,980 game-band pairs are instruction-identical. NOTES.) Still to enter: pvp's ship-battle addresses (retail05, now translatable) and PEMF's 83 `game.h` addresses and structs (gog-native).
3. (closed 2026-11-12: `src/platform/EvalTimelock.cpp`, matching build only, defines `NiInitTimeLock` so the evaluation library's copy is never linked. The matching exe runs through `NiInit` / `NiShutdown` and exits 0.)
4. **The modern build's libraries.** Engine: Gamebryo 1.2.2 from source, ported by a 15-file patch (`third_party/gamebryo-1.2.2/port.patch`, `tools/gamebryo/port.py`); nine libraries build for x64 and x86. D3DX: Microsoft's redistributable d3dx9_43. Miles 9.3. The modern scaffold links and runs on both (`pirates64.exe`, `pirates32.exe`: engine start-up, a node update, shutdown). **Open:** nine engine functions the game calls do not exist in 1.2.2 (NOTES; six on `NiKFMTool`), nothing has rendered or loaded a file yet on the ported engine, and Bink x64 / x86 is linked (ten imports, same API). Miles: 32 of the game's 71 imports do not exist in 9.3 (the 3D-provider API and four stream calls; NOTES); they get `#ifdef PIRATES_MODERN` at the call sites when the audio code is written.
5. **Build system: in** (as2's shape, `pirates.vcxproj`, `build.py`). Matching (cl 13.10 `/GL`, link 7.10 `/LTCG`), modern x64 and modern Win32 all build, link and run the placeholder. The game's real compiler flags: Open 11.
6. **Gates.** The per-function structural gate exists (`tools/gate/tucheck.py`): one file compiled by cl 13.10 `/O2` without `/GL`, each claimed function compared with the original (instruction similarity, callees, constants, and globals with the field offset). Two pilots: a leaf (`identical`) and a function with a register argument and calls (`match`, similarity 0.70, differing only where arguments travel). A deliberately wrong field write is caught. Not built: the whole-exe comparison after an LTCG link, and differential tracing.
7. (closed 2026-11-12: library types from a cl 13.10 PDB and IDA's types, globals and prototypes are in the gog project. NOTES.)
10. **Translation-unit partition: open.** 161 original source files, and no cheap signal says which function belongs to which. Tried: the static-initialiser table (466 entries, in address order, at the end of `.text`; good for finding classes, since many register a Gamebryo RTTI name) and data locality (rank correlation between data address and code position 0.20, so data order does not follow code order). Cutting where no local call or data reference crosses gives 456 pieces, 376 of them single functions. Decided 2026-11-12: `src/` is filed by subsystem (`STYLE.md`); the original partition stays unknown and nothing waits on it.
11. **Compiler flags.** Measured on the game band: no security cookie checks (0 of 2,826 functions), frame pointers omitted (29 `push ebp; mov ebp, esp`), no SSE, `_ftol2` called 805 times with no inline `fistp` (no `/QIfist`), 9 C++ exception frames. Consistent with `/O2 /MD /GR-`, and the pilot matched with exactly that. Untested: `/G6` against `/G7`, the exception model.
12. (closed 2026-11-12: `STYLE.md`, `checks/claims/<File>.tsv`, `checks/known_different.tsv`, `checks/provisional_names.tsv`, `tools/gate/progress.py`; as2's rules, files by subsystem.)
8. (retail05 figures; gog has 40,243 bytes in no instruction after the map's function starts) 71,100 bytes of `.text` unreached by either tool's function list; 9,237 Gamebryo and 3,861 D3DX library sections absent from the image (unreferenced, or different objects); not examined.
9. pvp's ship-battle names and layout are not yet entered as a name table.
13. **The game's engine is a modified Gamebryo 1.1.2** (NOTES 2026-11-12 night): the node classes have a virtual the SDK lacks (**corrected 2026-11-13, `docs/engine_changes.md`: it is slot 19, +0x4c, after `UpdateDownwardPass`; 0xDB0A0 is `NiAVObject::UpdateWorldData` compiled in the game band, not the added virtual; eight changes in all, listed there**), and 95 library functions are in the image only with 4-byte displacement shifts. Extent not established. The matching build links the stock libraries, so it cannot hold that virtual: **decided (user, 2026-11-13): it is the per-function oracle only and will never be the complete game; the game runs in the modern build.** The modern build's engine is ours to patch; the inventory of what Firaxis changed is being written to `docs/engine_changes.md`.
14. **macOS build** (merged 2026-12-09, PR #3 by scottso; docs/features/macos_port.md, whose decisions section is the port author's, not the user's). Run only on the author's Mac. Not verified here: anything on macOS; its DXVK moved from 3.1.1 to 3.2.1 at the merge with the patch re-checked against 3.2.1's source but not built. Superseded by the Metal-only Mac build: DXVK (3.2.1), MoltenVK and the Vulkan loader are no longer part of it (`macos/dxvk-macos.patch` is gone); Windows and Linux are unchanged.
