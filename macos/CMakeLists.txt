# The native macOS (arm64) build of the modern game: the Linux build's tree (linux/CMakeLists.txt) with Apple clang,
# ld64 and macOS' own libraries. The same src/ and engine, and linux/winshim, linux/d3dx, linux/miles and linux/bink
# as they are; what the two builds share is in linux/common.cmake. Plan: docs/features/macos_port.md.
# Direct3D 9 is our own d3d9metal (macos/d3d9metal); it needs the Metal toolchain: xcodebuild -downloadComponent MetalToolchain.
# Entry: python build.py --mac.
cmake_minimum_required(VERSION 3.25)
set(CMAKE_OSX_ARCHITECTURES arm64)
set(CMAKE_OSX_DEPLOYMENT_TARGET 12.0)
project(pirates64 C CXX)

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(LINUX ${ROOT}/linux)

# Third-party libraries: <PIRATES_MAC_DEPS>/<library>/{include,lib}, made by macos/deps/build-deps.sh. A library that is
# not there is taken from Homebrew when PIRATES_MAC_HOMEBREW is set (headers and shared libraries only; the dev stopgap).
set(PIRATES_MAC_DEPS ${ROOT}/third_party/macos-arm64 CACHE PATH "arm64 SDL3, FFmpeg, vkd3d-shader")
# Direct3D 9 is macos/d3d9metal, which needs Xcode's Metal toolchain.
execute_process(COMMAND xcrun -sdk macosx metal --version RESULT_VARIABLE METAL_TOOLCHAIN_RESULT
                OUTPUT_QUIET ERROR_QUIET)
if(NOT METAL_TOOLCHAIN_RESULT EQUAL 0)
  message(FATAL_ERROR "the build needs Xcode's Metal toolchain; run: xcodebuild -downloadComponent MetalToolchain")
endif()
set(PIRATES_MAC_HOMEBREW "" CACHE PATH "fallback prefix (e.g. /opt/homebrew) for a library missing from PIRATES_MAC_DEPS; empty for none")
set(WINE_INCLUDE ${ROOT}/build/macos-deps/wine/include/wine/windows CACHE PATH
    "Wine's Windows SDK headers (macos/deps/wine-headers.sh)")
set(BISON_EXECUTABLE /opt/homebrew/opt/bison/bin/bison CACHE FILEPATH "bison 3 (the system's 2.3 fails on Wine's asmshader.y)")
macro(pirates_dep name dir)
  if(NOT DEFINED ${name}_PREFIX)
    if(IS_DIRECTORY ${PIRATES_MAC_DEPS}/${dir})
      set(${name}_PREFIX ${PIRATES_MAC_DEPS}/${dir})
    elseif(PIRATES_MAC_HOMEBREW AND IS_DIRECTORY ${PIRATES_MAC_HOMEBREW}/include)
      message(STATUS "${PIRATES_MAC_DEPS}/${dir} is missing: ${name} from ${PIRATES_MAC_HOMEBREW}")
      set(${name}_PREFIX ${PIRATES_MAC_HOMEBREW})
    else()
      set(${name}_PREFIX ${PIRATES_MAC_DEPS}/${dir})
      message(WARNING "${PIRATES_MAC_DEPS}/${dir} is missing (macos/deps/build-deps.sh)")
    endif()
  endif()
endmacro()
pirates_dep(SDL3 SDL3)
pirates_dep(FFMPEG ffmpeg)
pirates_dep(VKD3D vkd3d-shader)
set(DEPS ${PIRATES_MAC_DEPS})
# FFmpeg is the static Bink-only build when there is one, else shared libraries (Homebrew's, or a full build).
set(SDL3_LIBRARY ${SDL3_PREFIX}/lib/libSDL3.dylib)
if(EXISTS ${FFMPEG_PREFIX}/lib/libavformat.a)
  set(FFMPEG_LIBRARIES ${FFMPEG_PREFIX}/lib/libavformat.a ${FFMPEG_PREFIX}/lib/libavcodec.a
      ${FFMPEG_PREFIX}/lib/libswscale.a ${FFMPEG_PREFIX}/lib/libswresample.a ${FFMPEG_PREFIX}/lib/libavutil.a)
else()
  set(FFMPEG_LIBRARIES ${FFMPEG_PREFIX}/lib/libavformat.dylib ${FFMPEG_PREFIX}/lib/libavcodec.dylib
      ${FFMPEG_PREFIX}/lib/libswscale.dylib ${FFMPEG_PREFIX}/lib/libswresample.dylib ${FFMPEG_PREFIX}/lib/libavutil.dylib)
endif()

include(${LINUX}/sources.cmake)
list(TRANSFORM GAMEBRYO_INCLUDE_DIRS PREPEND ${ROOT}/)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# What every translation unit of the game and the engine gets: Windows' types and keywords (the Linux build's, with
# macos/compat/pirates_macos.h in front of them). No -ffast-math, -mavx2 or -mfma (the plan's floating point decision).
add_library(win_compat INTERFACE)
target_include_directories(win_compat INTERFACE
  ${CMAKE_CURRENT_SOURCE_DIR}/compat
  ${LINUX}/compat
  ${LINUX}/compat/include)
target_include_directories(win_compat SYSTEM INTERFACE
  ${WINE_INCLUDE}
  ${SDL3_PREFIX}/include)
target_compile_definitions(win_compat INTERFACE
  WIN32 _WINDOWS _DX9 NDEBUG PIRATES_MACOS
  WINE_UNICODE_NATIVE "__vectorcall=")
target_compile_options(win_compat INTERFACE
  -include ${CMAKE_CURRENT_SOURCE_DIR}/compat/pirates_macos.h
  -fdeclspec -fshort-wchar -fno-strict-aliasing -fwrapv
  -fno-delete-null-pointer-checks  # as the Linux build: also keeps a null check that follows a dereference of the same pointer
  -ffp-contract=off -fno-math-errno
  -ffile-prefix-map=${ROOT}=.)

set(PIRATES_PLATFORM_ID macos)
set(PIRATES_PLATFORM_LABEL macOS)
include(${LINUX}/common.cmake)
# EXCLUDE_FROM_ALL: the libraries' test programs are Linux's; the libraries themselves are built as pirates64 needs them.
pirates_add_libraries(EXCLUDE_FROM_ALL)

# Screenshot comparison for the renderer work (max / mean error and % of pixels over a threshold): build with --target bmpdiff.
add_executable(bmpdiff EXCLUDE_FROM_ALL tests/bmpdiff.cpp)

# linux/winshim's Windows-1252 text narrowing (%S, %C, MultiByteToWideChar): build with --target cp1252check and run.
add_executable(cp1252check EXCLUDE_FROM_ALL tests/cp1252check.cpp)
target_include_directories(cp1252check PRIVATE ${LINUX}/winshim)
target_link_libraries(cp1252check PRIVATE win_compat winshim ${SDL3_LIBRARY})
set_target_properties(cp1252check PROPERTIES BUILD_RPATH "${SDL3_PREFIX}/lib")

# The SM1.x shader translator of macos/d3d9metal (pure C++), unit tested with Wine's assembler and Metal:
# build with --target sm1check, run as: sm1check [game folder]  (the game's shaders are checked when a folder is given).
enable_language(OBJCXX)
# The Metal half is its own object library: Apple's headers must not see the game's compatibility prefix (win_compat).
add_library(sm1check_mtl OBJECT tests/sm1check_mtl.mm)
target_compile_options(sm1check_mtl PRIVATE -fobjc-arc)
set_target_properties(sm1check_mtl PROPERTIES EXCLUDE_FROM_ALL TRUE)
add_executable(sm1check EXCLUDE_FROM_ALL tests/sm1check.cpp d3d9metal/sm1_translate.cpp $<TARGET_OBJECTS:sm1check_mtl>)
target_link_libraries(sm1check PRIVATE win_compat d3dx winshim ${SDL3_LIBRARY} "-framework Metal" "-framework Foundation")
target_compile_options(sm1check PRIVATE -fno-rtti -fno-fast-math)
set_target_properties(sm1check PROPERTIES BUILD_RPATH "${SDL3_PREFIX}/lib")

# The fixed-function key of macos/d3d9metal (what decides how many Metal pipelines there are): build with
# --target ffkeycheck and run.
add_executable(ffkeycheck EXCLUDE_FROM_ALL tests/ffkeycheck.cpp d3d9metal/ff_state.cpp d3d9metal/vertex_layout.cpp)
target_link_libraries(ffkeycheck PRIVATE win_compat winshim ${SDL3_LIBRARY})
target_compile_options(ffkeycheck PRIVATE -fno-rtti -fexceptions)
set_target_properties(ffkeycheck PROPERTIES CXX_STANDARD 20 CXX_EXTENSIONS ON BUILD_RPATH "${SDL3_PREFIX}/lib")

# The game's MSVC rand and srand (linux/compat/pirates_crt.h, linux/winshim/kernel.cpp): build with --target randcheck and run.
add_executable(randcheck EXCLUDE_FROM_ALL ${LINUX}/tests/randcheck.cpp)
target_link_libraries(randcheck PRIVATE win_compat winshim ${SDL3_LIBRARY})
set_target_properties(randcheck PROPERTIES BUILD_RPATH "${SDL3_PREFIX}/lib")

# The SDL key table (src/platform/SdlKeys.h): the number pad is the Num-Lock-off keys. Build with --target keycheck.
add_executable(keycheck EXCLUDE_FROM_ALL tests/keycheck.cpp)
target_include_directories(keycheck PRIVATE ${ROOT}/src)
target_link_libraries(keycheck PRIVATE win_compat winshim ${SDL3_LIBRARY})
set_target_properties(keycheck PROPERTIES BUILD_RPATH "${SDL3_PREFIX}/lib")

# Cmd+W reaches the game as Ctrl+W: SDL's Close menu item loses its key (macos/CocoaMenu.mm). Its own object library, as
# Apple's headers must not see the game's compatibility prefix (win_compat).
add_library(cocoa_menu OBJECT CocoaMenu.mm)
target_compile_options(cocoa_menu PRIVATE -fobjc-arc)
target_sources(pirates64 PRIVATE $<TARGET_OBJECTS:cocoa_menu>)
target_link_libraries(pirates64 PRIVATE "-framework Cocoa")

# Apple Spatial Audio for linux/miles (headphone audio, docs/features/headphone_audio.md): AUSpatialMixer through the
# AudioToolbox C API, plain C++. Its own object library for the same reason, and linked into miles, which alone gets
# PIRATES_MILES_APPLE_SPATIAL (the Linux miles compiles none of it).
add_library(miles_spatial OBJECT miles_spatial.cpp)
target_include_directories(miles_spatial PRIVATE ${LINUX}/miles/src)
target_compile_options(miles_spatial PRIVATE -Wall -Wextra -fno-rtti -fno-exceptions)
set_target_properties(miles_spatial PROPERTIES CXX_STANDARD 17 CXX_EXTENSIONS OFF)
if(TARGET miles)
  get_target_property(MILES_TYPE miles TYPE)
  if(MILES_TYPE STREQUAL "STATIC_LIBRARY")
    target_sources(miles PRIVATE $<TARGET_OBJECTS:miles_spatial>)
    target_compile_definitions(miles PRIVATE PIRATES_MILES_APPLE_SPATIAL)
    target_link_libraries(miles PUBLIC "-framework AudioToolbox" "-framework CoreAudio" "-framework CoreFoundation")
  endif()
endif()

# Direct3DCreate9: d3d9metal's.
set(PIRATES_RPATHS @loader_path/lib ${SDL3_PREFIX}/lib ${CMAKE_CURRENT_BINARY_DIR}/d3d9metal)
add_subdirectory(d3d9metal)
# d3d9metal's stencil masks and cull modes against Direct3D 9's rules (the spyglass lens, the sword trails), through the
# device itself: build with --target stencilcheck, run from this build folder.
add_executable(stencilcheck EXCLUDE_FROM_ALL tests/stencilcheck.cpp)
target_link_libraries(stencilcheck PRIVATE win_compat winshim d3d9metal ${SDL3_LIBRARY})
set_target_properties(stencilcheck PROPERTIES BUILD_RPATH "${SDL3_PREFIX}/lib;${CMAKE_CURRENT_BINARY_DIR}/d3d9metal")
# State blocks (the screen flash's CreateStateBlock / Apply round trip, reference counts): --target statecheck.
add_executable(statecheck EXCLUDE_FROM_ALL tests/statecheck.cpp)
target_link_libraries(statecheck PRIVATE win_compat winshim d3d9metal ${SDL3_LIBRARY})
set_target_properties(statecheck PROPERTIES BUILD_RPATH "${SDL3_PREFIX}/lib;${CMAKE_CURRENT_BINARY_DIR}/d3d9metal")
# Multisampling (4x through the present parameters, StretchRect and Clear onto the multisampled back buffer): --target msaacheck.
add_executable(msaacheck EXCLUDE_FROM_ALL tests/msaacheck.mm)
target_link_libraries(msaacheck PRIVATE win_compat winshim d3d9metal ${SDL3_LIBRARY})
set_target_properties(msaacheck PROPERTIES BUILD_RPATH "${SDL3_PREFIX}/lib;${CMAKE_CURRENT_BINARY_DIR}/d3d9metal")
# ld64 resolves archives in any order, so no --start-group; libc++ is dynamic (-static-libstdc++ has no meaning here).
target_link_libraries(pirates64 PRIVATE win_compat ${ENGINE_LIBS} winshim d3dx miles bink ${SDL3_LIBRARY} d3d9metal)
set_target_properties(pirates64 PROPERTIES BUILD_RPATH "${PIRATES_RPATHS}")

# ---- The .app bundle: cmake --build build/macos --target app  ->  build/macos/app/Pirates64.app
#                      cmake --build build/macos --target app-zip  ->  build/macos/Pirates64-macOS-arm64.zip
# Contents/MacOS/pirates64, Contents/Frameworks (SDL3, the five FFmpeg libraries and libd3d9metal, each under the
# install name the rest of the build knows it by), Contents/Resources (d3d9metal.metallib, KeyMap_WASD.ini,
# Pirates64.icns, pirates64_assets, readme, licences). The game's own data is never in it: the player's install is found as in the dev
# build (linux/winshim/main.cpp). Signed ad hoc by default; hardened runtime, Developer ID and notarization are open
# (docs/features/macos_port.md, Phase 6). macos/bundle.cmake fixes the rpaths, signs, and checks the result.
set(PIRATES_BUNDLE_ID "org.pirates64.Pirates64" CACHE STRING "CFBundleIdentifier (decided 2026-12-12)")
set(PIRATES_SIGN_IDENTITY "-" CACHE STRING "codesign identity for the bundle ('-' is ad hoc)")
set(APP ${CMAKE_BINARY_DIR}/app/Pirates64.app)
set(APP_ZIP ${CMAKE_BINARY_DIR}/Pirates64-macOS-arm64.zip)
string(TIMESTAMP BUILD_DATE "%Y%m%d")
# CFBundleShortVersionString: our release's, from its v<x.y.z> tag. The release workflow passes it (its checkout has
# no tags); otherwise the newest tag reachable from HEAD, and 0.0.0 before the first. Read at configure time.
if(NOT PIRATES_VERSION)
  execute_process(COMMAND git -C ${ROOT} describe --tags --abbrev=0 --match "v[0-9]*"
                  OUTPUT_VARIABLE PIRATES_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
string(REGEX MATCH "[0-9]+(\\.[0-9]+)*" PIRATES_VERSION "${PIRATES_VERSION}")
if(NOT PIRATES_VERSION)
  set(PIRATES_VERSION 0.0.0)
endif()
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in ${CMAKE_BINARY_DIR}/Info.plist @ONLY)

# The player's readme (package/README.txt, the one source): the build's date and commit, and the keyboard controls, which are
# the same on every platform and are taken from dist/README.txt, from its "Keyboard controls" heading up to "If the game
# crashes". It goes into the bundle and, beside the app, into the zip. Nothing else of the Windows readme applies here.
set(PIRATES_README ${CMAKE_BINARY_DIR}/README.txt)
file(READ ${ROOT}/dist/README.txt WINDOWS_README)
string(FIND "${WINDOWS_README}" "Keyboard controls\n-----" KEYS_BEGIN)
string(FIND "${WINDOWS_README}" "If the game crashes\n-----" KEYS_END)
if(KEYS_BEGIN LESS 0 OR KEYS_END LESS KEYS_BEGIN)
  message(FATAL_ERROR "dist/README.txt: the sections 'Keyboard controls' and 'If the game crashes' are not found (macos/CMakeLists.txt takes the keys from between them)")
endif()
math(EXPR KEYS_LENGTH "${KEYS_END} - ${KEYS_BEGIN}")
string(SUBSTRING "${WINDOWS_README}" ${KEYS_BEGIN} ${KEYS_LENGTH} KEYBOARD_CONTROLS)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ROOT}/dist/README.txt)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/package/README.txt ${PIRATES_README} @ONLY NEWLINE_STYLE UNIX)
file(READ ${PIRATES_README} README_CHECK)
if(README_CHECK MATCHES "[{][A-Z_]+[}]|@[A-Za-z_]+@")
  message(FATAL_ERROR "the macOS readme has an unfilled placeholder (${CMAKE_MATCH_0})")
endif()

set_target_properties(pirates64 PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks")
install(TARGETS pirates64 RUNTIME DESTINATION Pirates64.app/Contents/MacOS COMPONENT app)
install(FILES ${CMAKE_BINARY_DIR}/Info.plist DESTINATION Pirates64.app/Contents COMPONENT app)
# Each library is installed under the name it is linked by (its install name, @rpath/<name>): the real file is copied
# to that name, so the bundle holds no symlinks.
set(PIRATES_BUNDLE_LIBS
  ${SDL3_PREFIX}/lib/libSDL3.0.dylib
  ${FFMPEG_PREFIX}/lib/libavformat.61.dylib ${FFMPEG_PREFIX}/lib/libavcodec.61.dylib ${FFMPEG_PREFIX}/lib/libavutil.59.dylib
  ${FFMPEG_PREFIX}/lib/libswscale.8.dylib ${FFMPEG_PREFIX}/lib/libswresample.5.dylib
  $<TARGET_FILE:d3d9metal>)
foreach(lib IN LISTS PIRATES_BUNDLE_LIBS)
  # a generator expression has no REALPATH at configure time; the third-party files are symlinks, d3d9metal's is not
  if(lib MATCHES "^\\$<")
    install(FILES ${lib} DESTINATION Pirates64.app/Contents/Frameworks COMPONENT app)
  else()
    get_filename_component(name ${lib} NAME)
    get_filename_component(real ${lib} REALPATH)
    install(FILES ${real} DESTINATION Pirates64.app/Contents/Frameworks RENAME ${name} COMPONENT app)
  endif()
endforeach()
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/d3d9metal/d3d9metal.metallib ${ROOT}/dist/KeyMap_WASD.ini
        ${CMAKE_CURRENT_SOURCE_DIR}/package/Pirates64.icns
        ${PIRATES_README} ${CMAKE_CURRENT_SOURCE_DIR}/package/THIRD_PARTY_MACOS.txt
        DESTINATION Pirates64.app/Contents/Resources COMPONENT app)
install(DIRECTORY ${ROOT}/dist/pirates64_assets DESTINATION Pirates64.app/Contents/Resources COMPONENT app)
# The licence texts: SDL3 (zlib), the LGPL 2.1 (FFmpeg, Wine, vkd3d), d3d9metal's DXVK and dxbc-spirv notices, the MIT notices of the vendored bcdec, stb_dxt and dr_libs, and the Apache 2.0 text of the SADIE II HRIRs.
install(FILES ${SDL3_PREFIX}/share/licenses/SDL3/LICENSE.txt
        DESTINATION Pirates64.app/Contents/Resources/licenses RENAME SDL3-LICENSE.txt COMPONENT app)
install(FILES ${LINUX}/d3dx/wine/COPYING.LIB
        DESTINATION Pirates64.app/Contents/Resources/licenses RENAME COPYING.LGPL-2.1.txt COMPONENT app)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/d3d9metal/LICENSES.md
        DESTINATION Pirates64.app/Contents/Resources/licenses RENAME d3d9metal-LICENSES.md COMPONENT app)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/package/licenses/EMBEDDED-SOURCES.txt
        DESTINATION Pirates64.app/Contents/Resources/licenses COMPONENT app)
install(FILES ${LINUX}/miles/third_party/sadie2_d1/LICENSE.txt
        DESTINATION Pirates64.app/Contents/Resources/licenses RENAME SADIE-II-LICENSE.txt COMPONENT app)
# Last: rpaths, ad hoc signature (inside out), and the check that nothing outside the bundle is referenced.
install(CODE "
  set(APP_DIR \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/Pirates64.app\")
  set(SIGN_IDENTITY \"${PIRATES_SIGN_IDENTITY}\")
  include(\"${CMAKE_CURRENT_SOURCE_DIR}/bundle.cmake\")
" COMPONENT app)

add_custom_target(app
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${APP}
  COMMAND ${CMAKE_COMMAND} --install ${CMAKE_BINARY_DIR} --component app --prefix ${CMAKE_BINARY_DIR}/app
  DEPENDS pirates64 d3d9metal
  COMMENT "Pirates64.app" VERBATIM)
# ditto keeps the code signature and the bundle's structure (zip(1) would store symlinks and attributes differently).
# The zip holds Pirates64.app and README.txt (the player's readme, the same file as in the bundle) side by side; the bundle is copied into a staging
# folder with ditto (a byte-for-byte copy, the signature stays valid) and the folder's contents are zipped.
add_custom_target(app-zip
  COMMAND ${CMAKE_COMMAND} -E rm -f ${APP_ZIP}
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/zipstage
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/zipstage
  COMMAND ditto --norsrc --noextattr ${APP} ${CMAKE_BINARY_DIR}/zipstage/Pirates64.app
  COMMAND ${CMAKE_COMMAND} -E copy ${PIRATES_README} ${CMAKE_BINARY_DIR}/zipstage/README.txt
  COMMAND ditto -c -k --norsrc --noextattr ${CMAKE_BINARY_DIR}/zipstage ${APP_ZIP}
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/zipstage
  DEPENDS app
  COMMENT "Pirates64-macOS-arm64.zip" VERBATIM)
