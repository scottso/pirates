#!/bin/sh
# Dev launcher for the macOS build (not the bundle; that is Phase 6).
# Usage: macos/run.sh [pirates64 args...]
# Env: PIRATES_GAME_DIR (default: repo root), BUILD_DIR (default build/macos; build/macos-dxvk for the DXVK comparison build),
# PIRATES64_DEBUG=1, SDL_AUDIO_DRIVER (inherited; dummy = silent) optional.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEPS="$ROOT/third_party/macos-arm64"
export PIRATES_GAME_DIR="${PIRATES_GAME_DIR:-$ROOT}"
BUILD_DIR="${BUILD_DIR:-build/macos}"
# The DXVK build (cmake cache PIRATES_MAC_RENDERER=dxvk) needs MoltenVK and the Vulkan loader found; the Metal one (the default) neither
if grep -qs '^PIRATES_MAC_RENDERER:[A-Z]*=dxvk' "$ROOT/$BUILD_DIR/CMakeCache.txt"; then
  export VK_DRIVER_FILES="${VK_DRIVER_FILES:-$DEPS/moltenvk/lib/MoltenVK_icd.json}"
  export SDL_VULKAN_LIBRARY="${SDL_VULKAN_LIBRARY:-$DEPS/vulkan-loader/lib/libvulkan.1.dylib}"
  export DXVK_LOG_PATH="${DXVK_LOG_PATH:-$ROOT/$BUILD_DIR}"
fi
cd "$PIRATES_GAME_DIR"
exec "$ROOT/$BUILD_DIR/pirates64" "$@"
