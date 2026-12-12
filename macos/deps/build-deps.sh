#!/usr/bin/env bash
# Builds the libraries the macOS (arm64) build links and installs them as prebuilt libraries + headers:
#
#   third_party/macos-arm64/<lib>/{include,lib}
#     SDL3/          dylib       release-3.4.22  (as linux/docker/Dockerfile)
#     ffmpeg/        dylibs      n7.1.1          Bink decode only, LGPL, as the Dockerfile's configure line
#     vkd3d-shader/  static .a   vkd3d-2.2       HLSL compiler behind linux/d3dx (D3DXCompileShader, .fx)
#
# Layout: one directory per library with the usual include/ + lib/ (+ lib/pkgconfig with a relocatable prefix), so a
# CMake/pkg-config consumer needs only the directory. In the repo (like third_party/SDL3 etc.) so a clone builds
# without running this; this script is how they were made. Everything is arm64, minos 12.0, dylibs have install
# name @rpath/<name>, nothing links /opt/homebrew.
#
# Prerequisites (Homebrew): bison (system bison 2.3 is too old; /opt/homebrew/opt/bison/bin is used), meson, ninja,
# cmake, autoconf, automake, pkg-config. Xcode command line tools. Not linked against: nothing from Homebrew goes
# into the outputs. Sources and scratch go to build/macos-deps/ (gitignored). Each library is idempotent via a stamp.
#
# usage: macos/deps/build-deps.sh [lib ...]      (default: all; libs: sdl3 ffmpeg widl vkd3d)
#        macos/deps/build-deps.sh verify         (only the checks)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
HERE="$ROOT/macos/deps"
OUT="$ROOT/third_party/macos-arm64"
WORK="$ROOT/build/macos-deps"
SRC="$WORK/src"
STAMPS="$WORK/stamps"
JOBS="$(sysctl -n hw.ncpu)"

export MACOSX_DEPLOYMENT_TARGET=12.0
MINVER="-mmacosx-version-min=12.0"
export CFLAGS="-O2 -arch arm64 $MINVER" CXXFLAGS="-O2 -arch arm64 $MINVER" OBJCFLAGS="-O2 -arch arm64 $MINVER"
export LDFLAGS="-arch arm64 $MINVER"
export PATH="/opt/homebrew/opt/bison/bin:$PATH"
# Keep Homebrew out of every search path (pkg-config, cmake prefix) except for the build tools themselves.
export PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR=""
export CMAKE_IGNORE_PREFIX_PATH="/opt/homebrew;/usr/local"

SDL_TAG=release-3.4.22;         SDL_SHA=4efb4a0d95e8187a77f2574d197e6843e483c5bf
FFMPEG_TAG=n7.1.1;              FFMPEG_SHA=db69d06eeeab4f46da15030a80d539efb4503ca8
VKD3D_TAG=vkd3d-2.2;            VKD3D_SHA=ba11b4a87a784f1f7fc0f1ec24e7cd2f9152582e
VKHEADERS_TAG=vulkan-sdk-1.4.363.0
VKHEADERS_SHA=6802bb4733b63ed5efd3adb308a6c885ef180ea1
SPIRVHEADERS_SHA=496543121ce6419f23d6fa5d7194ba66c36212d2   # same sdk tag
WINE_VER=9.0
WINE_SHA256=7cfd090a5395f5b76d95bb5defac8a312c8de4c070c1163b8b58da38330ca6ee

mkdir -p "$SRC" "$STAMPS" "$OUT"

# stamp name embeds the pins and the content of this script's per-lib inputs, so changing a pin rebuilds.
need() {  # need <lib> <stampkey> <dest-dir>
  [ -f "$STAMPS/$1-$2" ] && [ -d "$3" ] && { echo "$1 up to date"; return 1; }
  rm -f "$STAMPS/$1"-*; return 0
}
done_() { touch "$STAMPS/$1-$2"; echo "$1 built"; }

# shallow clone of a pinned tag, verified against the pinned commit (tags can move).
clone() {  # clone <url> <tag> <sha> <dir> [extra git args]
  local url=$1 tag=$2 sha=$3 dir=$4; shift 4
  rm -rf "$dir"
  git clone -q --depth 1 -b "$tag" "$@" "$url" "$dir"
  [ "$(git -C "$dir" rev-parse HEAD)" = "$sha" ] || { echo "$dir: $tag is not commit $sha" >&2; exit 1; }
}

# .pc files get an installed-prefix-relative prefix so the directory can be moved.
relocate_pc() {
  [ -d "$1/lib/pkgconfig" ] || return 0
  for f in "$1"/lib/pkgconfig/*.pc; do sed -i '' -e 's|^prefix=.*|prefix=${pcfiledir}/../..|' -e "s|$1|\${pcfiledir}/../..|g" "$f"; done
}

fix_id() { install_name_tool -id "@rpath/$(basename "$1")" "$1"; }

# ---------------------------------------------------------------- SDL3
build_sdl3() {
  local key="$SDL_SHA" dest="$OUT/SDL3"
  need sdl3 "$key" "$dest/lib" || return 0
  clone https://github.com/libsdl-org/SDL "$SDL_TAG" "$SDL_SHA" "$SRC/SDL"
  rm -rf "$dest"
  cmake -S "$SRC/SDL" -B "$SRC/SDL/b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$dest" \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 -DCMAKE_INSTALL_NAME_DIR=@rpath \
    -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF -DCMAKE_IGNORE_PREFIX_PATH="/opt/homebrew;/usr/local" \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
  cmake --build "$SRC/SDL/b" -j"$JOBS"
  cmake --install "$SRC/SDL/b"
  for f in "$dest"/lib/libSDL3*.dylib; do [ -L "$f" ] || fix_id "$f"; done
  relocate_pc "$dest"
  done_ sdl3 "$key"
}

# ---------------------------------------------------------------- FFmpeg (Bink only)
build_ffmpeg() {
  local key="$FFMPEG_SHA" dest="$OUT/ffmpeg"
  need ffmpeg "$key" "$dest/lib" || return 0
  clone https://github.com/FFmpeg/FFmpeg "$FFMPEG_TAG" "$FFMPEG_SHA" "$SRC/ffmpeg"
  rm -rf "$dest"
  ( cd "$SRC/ffmpeg"
    # The Dockerfile's line with --enable-static --disable-shared replaced by --enable-shared --disable-static
    # (dylibs, LGPL: no --enable-gpl/--enable-nonfree). --enable-pic kept (harmless on macOS).
    # --install-name-dir=@rpath gives the dylibs @rpath/lib*.dylib; arm64 has no nasm requirement.
    ./configure --prefix="$dest" --arch=arm64 --cc=clang --disable-everything --disable-programs --disable-doc \
      --disable-network --disable-autodetect --enable-pic --enable-shared --disable-static \
      --install-name-dir=@rpath \
      --extra-cflags="$MINVER" --extra-ldflags="$MINVER" \
      --enable-decoder=bink,binkaudio_rdft,binkaudio_dct --enable-demuxer=bink --enable-protocol=file \
      --enable-swscale --enable-swresample --disable-avdevice --disable-avfilter
    make -j"$JOBS"
    make install )
  rm -rf "$dest/share"
  relocate_pc "$dest"
  done_ ffmpeg "$key"
}

# ---------------------------------------------------------------- widl (build tool for vkd3d's headers)
# vkd3d generates its d3d*.h from .idl with Wine's widl. Linux gets widl-stable from apt (wine 9.0). Here widl is
# built from the wine-9.0 source: only tools/widl, and configure is patched (macos/deps/wine-widl.patch) not to
# demand an ARM64 PE cross-compiler, which only matters for the DLLs we never build. A host tool: not installed.
build_widl() {
  local key="$WINE_SHA256-$(shasum -a 256 "$HERE/wine-widl.patch" | cut -c1-12)" dest="$WORK/widl"
  need widl "$key" "$dest/widl" || return 0
  mkdir -p "$SRC/dl-wine"
  [ -f "$SRC/dl-wine/wine-$WINE_VER.tar.xz" ] || curl -fsSL -o "$SRC/dl-wine/wine-$WINE_VER.tar.xz" \
    "https://dl.winehq.org/wine/source/$WINE_VER/wine-$WINE_VER.tar.xz"
  echo "$WINE_SHA256  $SRC/dl-wine/wine-$WINE_VER.tar.xz" | shasum -a 256 -c - >/dev/null \
    || { echo "sha256 mismatch for wine-$WINE_VER.tar.xz" >&2; exit 1; }
  rm -rf "$SRC/wine" "$dest"; mkdir -p "$SRC/wine" "$dest"
  tar -xf "$SRC/dl-wine/wine-$WINE_VER.tar.xz" -C "$SRC/wine" --strip-components=1
  ( cd "$SRC/wine"
    patch -p1 < "$HERE/wine-widl.patch"
    mkdir b && cd b
    ../configure --enable-win64 --disable-tests --without-x --without-freetype
    make -j"$JOBS" tools/widl/widl )
  cp "$SRC/wine/b/tools/widl/widl" "$dest/widl.bin"
  # wrapper: the wine include dir (.idl imports like unknwn.idl) is the source tree's
  printf '#!/bin/sh\nexec "%s/widl.bin" -I"%s/include" "$@"\n' "$dest" "$SRC/wine" > "$dest/widl"
  chmod +x "$dest/widl"
  done_ widl "$key"
}

# ---------------------------------------------------------------- Vulkan + SPIR-V headers (build-time only, not installed)
# vkd3d-shader needs vulkan/vulkan.h and spirv/unified1/spirv.h (the Dockerfile gets them from apt). Both from the pinned SDK tag, installed to the scratch prefix $WORK/vkheaders.
build_vkheaders() {
  local key="$VKHEADERS_SHA-$SPIRVHEADERS_SHA"
  need vkheaders "$key" "$WORK/vkheaders/include" || return 0
  clone https://github.com/KhronosGroup/Vulkan-Headers "$VKHEADERS_TAG" "$VKHEADERS_SHA" "$SRC/vulkan-headers"
  clone https://github.com/KhronosGroup/SPIRV-Headers "$VKHEADERS_TAG" "$SPIRVHEADERS_SHA" "$SRC/spirv-headers"
  rm -rf "$WORK/vkheaders"
  for h in vulkan-headers spirv-headers; do
    cmake -S "$SRC/$h" -B "$SRC/$h/b" -G Ninja -DCMAKE_INSTALL_PREFIX="$WORK/vkheaders"
    cmake --install "$SRC/$h/b" >/dev/null
  done
  done_ vkheaders "$key"
}

# ---------------------------------------------------------------- vkd3d-shader (static)
build_vkd3d() {
  build_widl; build_vkheaders
  local key="$VKD3D_SHA-$(shasum -a 256 "$HERE/wine-widl.patch" | cut -c1-8)" dest="$OUT/vkd3d-shader"
  need vkd3d "$key" "$dest/lib" || return 0
  clone https://gitlab.winehq.org/wine/vkd3d.git "$VKD3D_TAG" "$VKD3D_SHA" "$SRC/vkd3d"
  rm -rf "$dest"
  ( cd "$SRC/vkd3d"
    mkdir -p "$WORK/bin"; ln -sf "$(command -v glibtoolize)" "$WORK/bin/libtoolize"   # autogen.sh wants libtoolize
    export PATH="$WORK/bin:$PATH"
    ./autogen.sh
    ./configure WIDL="$WORK/widl/widl" CPPFLAGS="-I$WORK/vkheaders/include" SONAME_LIBVULKAN=libvulkan.1.dylib --prefix="$dest" --disable-tests --disable-demos --disable-doc \
      --enable-static --disable-shared --with-pic CFLAGS="$CFLAGS -fno-lto"
    make -j"$JOBS"
    make install )
  rm -rf "$dest/share" "$dest/bin"
  # The game only links libvkd3d-shader (+ its headers); drop what it does not use.
  find "$dest/lib" -name '*.la' -delete
  rm -f "$dest"/lib/libvkd3d.a "$dest"/lib/libvkd3d-utils.a "$dest"/lib/pkgconfig/libvkd3d.pc "$dest"/lib/pkgconfig/libvkd3d-utils.pc
  relocate_pc "$dest"
  done_ vkd3d "$key"
}

# ---------------------------------------------------------------- verification
verify() {
  local bad=0 f
  echo "== verify $OUT"
  while IFS= read -r f; do
    [ -L "$f" ] && continue
    local arch minos id
    arch="$(lipo -archs "$f")"
    minos="$(vtool -arch arm64 -show-build "$f" | awk '/minos/{print $2; exit}')"
    id="$(otool -D "$f" | sed -n 2p)"
    printf '%-60s arch=%s minos=%s id=%s\n' "${f#$ROOT/}" "$arch" "$minos" "$id"
    [ "$arch" = arm64 ] || { echo "  BAD arch"; bad=1; }
    awk -v m="$minos" 'BEGIN{split(m,a,".");exit !(a[1]+0<12 || (a[1]+0==12 && a[2]+0==0))}' || { echo "  BAD minos"; bad=1; }
    case "$id" in @rpath/*) ;; *) echo "  BAD install name"; bad=1;; esac
    if otool -L "$f" | tail -n +2 | grep -E '/opt/homebrew|/usr/local|/Users/' ; then echo "  BAD links a non-system path"; bad=1; fi
  done < <(find "$OUT" -name '*.dylib')
  while IFS= read -r f; do
    local arch minos
    arch="$(lipo -archs "$f")"
    minos="$(otool -l "$f" 2>/dev/null | awk '/minos/{print $2}' | sort -uV | tail -1)"
    printf '%-60s arch=%s max-minos=%s (static)\n' "${f#$ROOT/}" "$arch" "$minos"
    [ "$arch" = arm64 ] || { echo "  BAD arch"; bad=1; }
    awk -v m="$minos" 'BEGIN{split(m,a,".");exit !(a[1]+0<12 || (a[1]+0==12 && a[2]+0==0))}' || { echo "  BAD minos"; bad=1; }
  done < <(find "$OUT" -name '*.a')
  if grep -rIl -E '/opt/homebrew|/Users/' "$OUT" --include='*.pc' --include='*.cmake' --include='*.json' 2>/dev/null; then
    echo "  BAD: text files above reference an absolute path"; bad=1; fi
  du -sh "$OUT"; du -sh "$OUT"/*
  [ $bad = 0 ] && echo "verify: OK" || { echo "verify: FAILED"; return 1; }
}

targets=("$@"); [ ${#targets[@]} -gt 0 ] || targets=(sdl3 ffmpeg vkd3d verify)
for t in "${targets[@]}"; do
  case "$t" in
    sdl3) build_sdl3;; ffmpeg) build_ffmpeg;; widl) build_widl;; vkd3d) build_vkd3d;;
    verify) verify;;
    *) echo "unknown target $t" >&2; exit 2;;
  esac
done
