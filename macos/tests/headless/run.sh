#!/bin/sh
# Deterministic scripted scene: macos/tests/headless/run.sh <scene> <tag> [build dir] [seed]
#   scene: sneak | landbattle | landbattlefight (starts the battle after the troop placement) | shipwright (town, then the shipwright: the world glow) | sail (the tavern's barmaid, whose rumour shows the spyglass lens; the rumour is random, see sail.txt) | dance | duel (the sword trails: chops and slashes, shots mid-swing; see duel.txt) | flash (shots every 100 ms: the 'a' series is the town menu fade after the Enter at 39 s, the 'b' series is 20.1-23.0 s; HOME_DIR with SceneFades = 0 gives the no-fade run to compare) | shipbattle (scene.txt here, /mode= as below) | shipsoak (shipbattle plus about 60 s of fighting, for the soak) | mansion (quickstart, the governor's mansion, first and second visit) | seamap (quickstart, sail away, the sea view and the pause-menu pages F1-F8) | intro (the movies, no keys, no /mode=) | menus (main menu, Load, credits, the options pages; no /mode=; toggles Controls, so it runs on its own copy of HOME_DIR) | newgame (Crew Signups, the tavern, the voyage; no /mode=; autosaves "arrival", so it runs on its own copy of HOME_DIR)
#   tag:   goes in the shots' names: build/det/<tag>_<shot>.bmp (game folder = repo root); an earlier run's shots under the tag are removed first
#   Click/move coordinates in shipbattle, shipsoak and shipwright are for 1280x720 and scaled by the HOME's WindowHeight / 720 (those scenes work at both sizes; the others are timed for one size, see their headers).
#   After the run: a warning on stderr if shots are missing or all identical (an exit 0 alone does not mean the scene was reached).
#   HOME_DIR: the HOME the game reads Config.ini from (default build/det/home, made here with AudioSystem = 0 and a 1280x720 window;
#   CONFIG_SRC: a Config.ini to start from).
#   AL=1 in the environment: AdvancedLighting on (own HOME, build/det/home_al).
#   build: the build folder (default build/macos);  seed: /seed= (default 1; an empty 4th argument "" = no /seed=, an unseeded run)
# Compare two runs with bmpdiff (cmake --build build/macos --target bmpdiff).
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
  # CONFIG_SRC: a Config.ini to start from (optional). The generated one always has AudioSystem = 0 and a 1280x720 window:
  # the scripts' click coordinates and timings are written for that size (ship scenes scale them by WindowHeight / 720).
  if [ -n "$CONFIG_SRC" ] && [ -f "$CONFIG_SRC" ]; then
    grep -v '^\(WindowWidth\|WindowHeight\|AudioSystem\) *=' "$CONFIG_SRC" | sed 's/^\[User Settings\]/[User Settings]\nAudioSystem = 0\nWindowWidth = 1280\nWindowHeight = 720/' > "$CFG/Config.ini"
  else
    printf '[User Settings]\nAudioSystem = 0\nWindowWidth = 1280\nWindowHeight = 720\nGameFolder = %s\n' "$ROOT" > "$CFG/Config.ini"
  fi
fi
# Stale shots of an earlier run under this tag would pass for this run's: remove them first
rm -f "$ROOT/build/det/${TAG}_"*.bmp
sed "s/@T@/$TAG/g" "$ROOT/macos/tests/headless/$SCENE.txt" > "$ROOT/build/det/$TAG-$SCENE.txt"
# shipbattle, shipsoak and shipwright: click/move coordinates are written for 1280x720 and scaled by WindowHeight / 720
case $SCENE in shipbattle|shipsoak|shipwright)
  WH=$(sed -n 's/^WindowHeight *= *//p' "$CFG/Config.ini" | tr -d '\r ' | head -1)
  awk -v s="${WH:-720}" '$1 ~ /^[0-9]/ && ($2=="click"||$2=="move"){$3=int($3*s/720+0.5);$4=int($4*s/720+0.5)}{print}' "$ROOT/build/det/$TAG-$SCENE.txt" > "$ROOT/build/det/$TAG-$SCENE.tmp" && mv "$ROOT/build/det/$TAG-$SCENE.tmp" "$ROOT/build/det/$TAG-$SCENE.txt";;
esac
if [ "$AL" = 1 ]; then
  if grep -q '^AdvancedLighting *=' "$CFG/Config.ini"; then sed -i.bak 's/^AdvancedLighting *=.*/AdvancedLighting = 1/' "$CFG/Config.ini"; rm -f "$CFG/Config.ini.bak"
  else sed -i.bak 's/^\[User Settings\]/[User Settings]\nAdvancedLighting = 1/' "$CFG/Config.ini"; rm -f "$CFG/Config.ini.bak"; fi
fi
cd "$ROOT"
# menus and newgame write to the HOME (Config.ini, the arrival save): run them on a copy
case $SCENE in menus|newgame) rm -rf "$ROOT/build/det/home_$TAG"; cp -R "$HOME_DIR" "$ROOT/build/det/home_$TAG"; HOME_DIR="$ROOT/build/det/home_$TAG";; esac
HOME=$HOME_DIR SDL_AUDIO_DRIVER=dummy BUILD_DIR=$BUILD timeout 300 macos/run.sh /headlesstest /script=build/det/$TAG-$SCENE.txt ${MODE:+/mode=$MODE} ${SEED:+/seed=$SEED} > build/det/$TAG-$SCENE.log 2>&1
RC=$?
echo "$SCENE $TAG exit $RC"
# An exit 0 does not mean the scene was reached (a click off screen, a menu not yet up, a different size's timing):
# warn when shots are missing or when every shot is byte-identical (a menu waiting). The intro scene misses some on purpose.
WANT=$(grep -c '^[0-9+][0-9]* shot ' "$ROOT/build/det/$TAG-$SCENE.txt")
HAVE=$(ls "$ROOT/build/det/${TAG}_"*.bmp 2>/dev/null | wc -l | tr -d ' ')
if [ "$HAVE" -lt "$WANT" ]; then echo "WARNING: $SCENE $TAG: $HAVE of $WANT shots written" >&2; fi
if [ "$HAVE" -ge 3 ]; then
  DIFFERENT=$(md5 -q "$ROOT/build/det/${TAG}_"*.bmp | sort -u | wc -l | tr -d ' ')
  if [ "$DIFFERENT" -le 1 ]; then echo "WARNING: $SCENE $TAG: all $HAVE shots are identical: the scene was probably not reached" >&2; fi
fi
exit $RC
