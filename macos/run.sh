#!/bin/sh
# Dev launcher for the macOS build (not the bundle; that is Phase 6).
# Usage: macos/run.sh [pirates64 args...]
# Env: PIRATES_GAME_DIR (default: repo root), BUILD_DIR (default build/macos; build/macos-metal for the Metal renderer),
# PIRATES64_DEBUG=1, SDL_AUDIO_DRIVER (inherited; dummy = silent) optional.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEPS="$ROOT/third_party/macos-arm64"
export VK_DRIVER_FILES="${VK_DRIVER_FILES:-$DEPS/moltenvk/lib/MoltenVK_icd.json}"
export SDL_VULKAN_LIBRARY="${SDL_VULKAN_LIBRARY:-$DEPS/vulkan-loader/lib/libvulkan.1.dylib}"
export PIRATES_GAME_DIR="${PIRATES_GAME_DIR:-$ROOT}"
BUILD_DIR="${BUILD_DIR:-build/macos}"
# (the Vulkan and DXVK variables are harmless to the Metal renderer)
export DXVK_LOG_PATH="${DXVK_LOG_PATH:-$ROOT/$BUILD_DIR}"
cd "$PIRATES_GAME_DIR"
exec "$ROOT/$BUILD_DIR/pirates64" "$@"
