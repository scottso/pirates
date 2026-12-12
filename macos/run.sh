#!/bin/sh
# Dev launcher for the macOS build (not the bundle; that is Phase 6).
# Usage: macos/run.sh [pirates64 args...]
# Env: PIRATES_GAME_DIR (default: repo root), BUILD_DIR (default build/macos),
# PIRATES64_DEBUG=1, SDL_AUDIO_DRIVER (inherited; dummy = silent) optional.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export PIRATES_GAME_DIR="${PIRATES_GAME_DIR:-$ROOT}"
BUILD_DIR="${BUILD_DIR:-build/macos}"
# The WASD scheme reads KeyMap_WASD.ini from the game folder (the Linux AppRun copies it there); a dev run from the
# repo root has neither it nor the HD assets, so link them from dist/ when absent (never over anything of the user's).
# With an external PIRATES_GAME_DIR this puts links into that folder, pointing into the repo. Never fatal (set -e).
for f in KeyMap_WASD.ini pirates64_assets; do
    if [ ! -e "$PIRATES_GAME_DIR/$f" ] && [ ! -L "$PIRATES_GAME_DIR/$f" ] && [ -e "$ROOT/dist/$f" ]; then
        ln -s "$ROOT/dist/$f" "$PIRATES_GAME_DIR/$f" 2>/dev/null || true
    fi
done
cd "$PIRATES_GAME_DIR"
exec "$ROOT/$BUILD_DIR/pirates64" "$@"
