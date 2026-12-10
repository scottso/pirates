#!/bin/sh
# Deterministic scripted scene: macos/tests/headless/run.sh <scene> <tag> [build dir] [seed]
#   scene: sneak | landbattle | landbattlefight (starts the battle after the troop placement) | shipwright (town, then the shipwright: the world glow) | sail (the tavern's barmaid, whose rumour shows the spyglass lens; the rumour is random, see sail.txt) | dance | duel (the sword trails: chops and slashes, shots mid-swing; see duel.txt) | flash (shots every 100 ms: the 'a' series is the town menu fade after the Enter at 39 s, the 'b' series is 20.1-23.0 s; HOME_DIR with SceneFades = 0 gives the no-fade run to compare) | shipbattle (scene.txt here, /mode= as below) | shipsoak (shipbattle plus about 60 s of fighting, for the soak) | mansion (quickstart, the governor's mansion, first and second visit) | seamap (quickstart, sail away, the sea view and the pause-menu pages F1-F8) | intro (the movies, no keys, no /mode=) | menus (main menu, Load, credits, the options pages; no /mode=; toggles Controls, so it runs on its own copy of HOME_DIR) | newgame (Crew Signups, the tavern, the voyage; no /mode=; autosaves "arrival", so it runs on its own copy of HOME_DIR)
#   tag:   goes in the shots' names: build/det/<tag>_<shot>.bmp (game folder = repo root)
#   HOME_DIR: the HOME the game reads Config.ini from (default build/det/home, made here with AudioSystem = 0 from
#   CONFIG_SRC, default build/macos/gp/home_nomusic's Config.ini if there is one).
#   AL=1 in the environment: AdvancedLighting on (own HOME, build/det/home_al).
#   build: build/macos (DXVK, default) or build/macos-metal;  seed: /seed= (default 1; an empty 4th argument "" = no /seed=, an unseeded run)
# Compare two runs with bmpdiff (cmake --build build/macos-metal --target bmpdiff).
ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
SCENE=$1; TAG=$2; BUILD=${3:-build/macos}; SEED=${4-1}
case $SCENE in sneak) MODE=sneak;; landbattle|landbattlefight) MODE=landbattle;; dance) MODE=dance;; duel) MODE=duel;; shipwright|sail|flash|mansion|seamap) MODE=quickstart;; intro|menus|newgame) MODE=;; shipbattle|shipsoak) MODE=shipbattle;; *) echo "unknown scene" >&2; exit 2;; esac
mkdir -p "$ROOT/build/det"
# A HOME whose Config.ini has AudioSystem = 0: the dance's beats follow the music's playback position (real time) unless
# the game has no sound (it then counts them on the game's clock), and the audio thread is another thing that races.
# AL=1: a HOME whose Config.ini has AdvancedLighting = 1 (the world glow: 256x256 render textures, blur StretchRects)
if [ "$AL" = 1 ]; then HOME_DIR=${HOME_DIR:-$ROOT/build/det/home_al}; else HOME_DIR=${HOME_DIR:-$ROOT/build/det/home}; fi
CFG="$HOME_DIR/Library/Application Support/pirates64"
if [ ! -f "$CFG/Config.ini" ]; then
  mkdir -p "$CFG"
  SRC=${CONFIG_SRC:-$ROOT/build/macos/gp/home_nomusic/Library/Application Support/pirates64/Config.ini}
  if [ -f "$SRC" ]; then
    sed 's/^\[User Settings\]/[User Settings]\nAudioSystem = 0/' "$SRC" > "$CFG/Config.ini"
  else
    printf '[User Settings]\nAudioSystem = 0\nGameFolder = %s\n' "$ROOT" > "$CFG/Config.ini"
  fi
fi
sed "s/@T@/$TAG/g" "$ROOT/macos/tests/headless/$SCENE.txt" > "$ROOT/build/det/$TAG-$SCENE.txt"
if [ "$AL" = 1 ]; then sed -i.bak 's/^AdvancedLighting = .*/AdvancedLighting = 1/' "$CFG/Config.ini"; rm -f "$CFG/Config.ini.bak"; fi
cd "$ROOT"
# menus and newgame write to the HOME (Config.ini, the arrival save): run them on a copy
case $SCENE in menus|newgame) rm -rf "$ROOT/build/det/home_$TAG"; cp -R "$HOME_DIR" "$ROOT/build/det/home_$TAG"; HOME_DIR="$ROOT/build/det/home_$TAG";; esac
HOME=$HOME_DIR SDL_AUDIO_DRIVER=dummy BUILD_DIR=$BUILD timeout 300 macos/run.sh /headlesstest /script=build/det/$TAG-$SCENE.txt ${MODE:+/mode=$MODE} ${SEED:+/seed=$SEED} > build/det/$TAG-$SCENE.log 2>&1
RC=$?
echo "$SCENE $TAG exit $RC"
