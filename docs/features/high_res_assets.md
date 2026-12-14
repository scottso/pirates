# High Res Assets (opt-in denser world textures)

**Status: tested in the macOS headless runner, one machine, one folder build (2026-12-12), and played by the user on
macOS, who accepted it; Windows and Linux not built or tested, no speed figures, memory not re-measured after the last change.** Checked: `menus` (21 shots) pixel-identical
on vs off at 2560x1440; `seamap` pause and map pages identical (the sea view differs, as it should); duel, ship battle
(2560x1440 and 5120x2800) differ only in the world, the HUD and keypad identical by eye. Served in the runs: all ten
sea terrain tiles, `lb_grass*`, `ocean1-3`, caustics, ships, deck and tavern props, crew and landing-party skins,
governor and player outfits. Not run: the town scenes' every building, the landing party's `lp_*` tiles, the
hills terrain, any scene with a ranked player outside the mansion. Gain seen at 5K: rope, wood grain, hulls, sail
emblems; the painted characters' coats look the same (the source art is flat).

`[Modern] HighResAssets = 1` in `Config.ini` (or `/HIGHRES` on the command line, for one run) makes the game load
world textures from a `High Res Assets/` folder in the game folder (also the Options, Video Settings row "High Res Textures", a check box shown only when the folder holds a texture; it writes the key when the page closes and applies at the next start, because the folder is mounted at start-up and loaded textures are cached by name), falling back to the normal lookup for any
texture not in it. Off (the default), no folder is read and no index is made. A log line at start says how many
textures the folder holds and from where, or that it is missing; a hit is logged at the detail level.

## How it works

- `g_pHighResAssetIndex` (`core/AssetIndex.cpp`, `MountHighResAssets`) is a plain name map over the folder (an
  `AssetMap`, no FPK mounting), made in `InitEngine` next to the `custom` mounts. It is not in `g_pAssetIndexes`, so
  `FindAsset` and the other readers never see it.
- It is consulted only by `AssetFile` (the `NiFile` the engine opens), for `.dds .tga .bmp .jpg` read while a
  `NiFile::TextureUploadScope` is open on the thread: that is `NiDX9SourceTextureData::Create`, the engine making a
  texture for the GPU (`engine_changes.md` 21; thread-local, because NIFs load on the background thread). So the
  terrain's height and tile maps, the wake and sparkle lookup BMPs, `CreateTgaTexture`, font glyph pixels and
  every direct `AssetStream` reader (map screen, landscape cells, PCX, text, tables, audio) cannot get a file from it.
- A name that resolves to a loose file elsewhere (`custom/`, a loose file under `Assets/`) is served from there, not
  from the folder.
- The key is the bare lower-cased file name; member names are unique across the packs, so the folder is flat.

## Building the folder

```
python3 tools/highres/build_highres.py <texup-out> <unpacked> <game folder> [--dry-run]
```

`<texup-out>` is texup's output (`PakN/<name>`), `<unpacked>` the unpacked game (`PakN/<name>`, `index.tsv`). The
textures are copied (not linked) into `<game folder>/High Res Assets/`; the assets are never committed.

Candidates (about 2,000 of the 3,833 textures): textures a `.nif`/`.kf`/`.kfm` names, the terrain, caustic and water
sparkle textures `Landscape.ini`, `LandscapeHills.ini` and `WaterSparkle.ini` name, and the names the code builds
(`tools/highres/include.tsv`, each row with the code site that loads it as a world texture: player outfits and heads,
crew, governor and mayor skins, ship war/copper and nation variants, damage maps). Dropped from them:

- `tools/highres/exclude.tsv`: data images (map BMPs, terrain maps, wake and sparkle tables, sky ramps), interface art
  and families (icons, portraits, keypads, buttons, pedia, hall of fame, crew count, treasure map icons and the like);
- font textures (named by the `.fnt` members);
- any texture an interface NIF references, even when a world NIF uses it too (the texture palette shares by name, so
  the interface would get the dense one): the interface NIFs are the NIF/KFM literals in `src/` whose statement
  mentions `g_spInterfaceRoot` or that sit in a pure-interface source (`ui/MessageBox.cpp`, `ui/StatusScreen.cpp`,
  `ui/MapScreen.cpp`, `ui/FleetStatusScreen.cpp`, `menu/LoadSaveMenu.cpp`, `OptionsMenu.cpp`, `PauseMenu.cpp`,
  `pedia/PediaPages.cpp`), plus `tools/highres/ui_nifs.tsv` (button and scroll bar families the source reaches through
  helpers); a KFM names its NIF through `MODEL#`. Not the whole of `ui/`: the career and retirement screens name the
  duel's 3D deck and sky NIFs;
- any texture whose name matches a literal in `src/` that an interface loader gets (`SceneModel`,
  `LoadInterfaceTexture`, `ShowMessageBox`, ...) or that sits in an interface source file;
- 8-bit paletted originals.

The tool prints counts by source and by reason, and the final set's match count against the interface-loader
literals (it must be 0).

## What is and is not covered

Covered: ships, buildings, props, characters (as listed above), terrain ground textures, caustics, water sparkle.
Not covered: the interface, fonts, map screen, terrain data maps, and anything that also has a name in an interface
loader (these stay original so the layout and the data are unchanged). A texture the game loads by a name no rule
here finds is simply not replaced.

## Mipmaps

`LoadTexture` gives a `.dds` no mip chain unless the caller passes a format (terrain textures do). That choice looks
incidental (a default for 128-512 pixel skins and decals, not a pixel-exact use: the interface does not go through
it for names this feature serves). So when the option is on and the folder serves the name
(`IsHighResAsset`, `core/AssetIndex.cpp`), `LoadTexture` asks for a chain; every other name, and everything with the
option off, is unchanged. Not isolated with an A/B run: the 5K runs above had it on and showed no shimmer in stills.

## Cost

VRAM and load time rise with the textures: a 4x upscale is 16 times the pixels (the set is about 3.3 GB on disk).
There is no texture budget in the game. Not measured.
