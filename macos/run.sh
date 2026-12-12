#!/bin/sh
# Dev launcher for the macOS build (not the bundle; that is Phase 6).
# Usage: macos/run.sh [pirates64 args...]
# Env: PIRATES_GAME_DIR (default: repo root), BUILD_DIR (default build/macos),
# PIRATES64_DEBUG=1, SDL_AUDIO_DRIVER (inherited; dummy = silent) optional.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export PIRATES_GAME_DIR="${PIRATES_GAME_DIR:-$ROOT}"
BUILD_DIR="${BUILD_DIR:-build/macos}"
cd "$PIRATES_GAME_DIR"
exec "$ROOT/$BUILD_DIR/pirates64" "$@"
