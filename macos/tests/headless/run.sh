#!/bin/sh
# Deterministic scripted scene: macos/tests/headless/run.sh <scene> <tag> [build dir] [seed]
#   scene: sneak | landbattle | dance | shipbattle (scene.txt here, /mode= as below)
#   tag:   goes in the shots' names: build/det/<tag>_<shot>.bmp (game folder = repo root)
#   HOME_DIR: the HOME the game reads Config.ini from (default build/det/home, made here with AudioSystem = 0 from
#   CONFIG_SRC, default build/macos/gp/home_nomusic's Config.ini if there is one).
#   build: build/macos (DXVK, default) or build/macos-metal;  seed: /seed= (default 1; empty string = none)
# Compare two runs with bmpdiff (cmake --build build/macos-metal --target bmpdiff).
ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
SCENE=$1; TAG=$2; BUILD=${3:-build/macos}; SEED=${4:-1}
case $SCENE in sneak) MODE=sneak;; landbattle) MODE=landbattle;; dance) MODE=dance;; shipbattle) MODE=shipbattle;; *) echo "unknown scene" >&2; exit 2;; esac
mkdir -p "$ROOT/build/det"
# A HOME whose Config.ini has AudioSystem = 0: the dance's beats follow the music's playback position (real time) unless
# the game has no sound (it then counts them on the game's clock), and the audio thread is another thing that races.
HOME_DIR=${HOME_DIR:-$ROOT/build/det/home}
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
cd "$ROOT"
HOME=$HOME_DIR SDL_AUDIO_DRIVER=dummy BUILD_DIR=$BUILD timeout 300 macos/run.sh /headlesstest /script=build/det/$TAG-$SCENE.txt /mode=$MODE ${SEED:+/seed=$SEED} > build/det/$TAG-$SCENE.log 2>&1
RC=$?
echo "$SCENE $TAG exit $RC"
