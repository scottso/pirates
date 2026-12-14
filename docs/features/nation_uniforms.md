# Nation uniforms in land battles

The original builds a land battle's defenders from `musk_s`, `cav_s`, `art_s` and `land_battle_cpt_grd_s` (Spanish)
whatever the town's nation. The assets also hold the same four sets for England (`_e`), France (`_f`) and the
Netherlands (`_d`), which the original never loads. With the gameplay fix `FIX_NationUniforms` on (the default, like every fix; Options, "Gameplay Fixes...", "Land battle:
nation uniforms"; `[Fixes] NationUniforms`) `SetUpLandBattle` (land/LandBattleScene.cpp) picks the soldiers', cavalry's and captain's guard's model files,
inside the `PIRATES_MODERN` guard, before it builds them, by the town's nation as the town model is chosen: English `_e`, French `_f`, Dutch `_d`; any other owner, and the native village
(Montalban's hideout, city 44), keep `_s`. The artillery model is loaded but no unit is ever placed with it (the
defenders are soldiers, cavalry and guards), so `art_e/f/d` stay unused. Off is the original's behaviour. The party's own troops (`land_battle_crew_*`, the captain) are unchanged.

## What the audit checked

For each of the four unit types, in every nation:

- The same files as the Spanish set: `.kfm`, `.nif`, the `.kf` sequences (11 for `musk_`, 6 for `cav_`, 6 for
  `art_`, 11 for the guard), and the textures the `.nif` names (`E_`, `F_`, `D_army_master.dds`, the per-nation
  cannon texture, `land_battle_cpt_grd_<n>.dds`): no gaps. The textures have the Spanish ones' size, format
  (DXT1) and mip count.
- The `.kfm` files are identical to the Spanish ones apart from the file names: the same sequence names, event
  codes and indices.
- The node names the code and the animations use (`master_dummy`, `rifle_dummy`, `cannon_dummy`, the wheels, the
  `Bip01` bones, the horse links) match; the `.kf` files carry the same bones and text keys.

Checked visually in a scripted land battle against each nation (macOS headless harness): English red coats,
French blue, Dutch orange, Spanish black; with the option off the English town's defenders are black again.
