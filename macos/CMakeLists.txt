# The native macOS (arm64) build of the modern game: the Linux build's tree (linux/CMakeLists.txt) with Apple clang,
# ld64 and macOS' own libraries. The same src/ and engine, and linux/winshim, linux/d3dx, linux/miles and linux/bink
# as they are; what the two builds share is in linux/common.cmake. Plan: docs/features/macos_port.md.
# Direct3D 9 is our own d3d9metal (the default), or with -DPIRATES_MAC_RENDERER=dxvk DXVK (macos/dxvk-macos.patch) on MoltenVK,
# kept for development comparisons.
# Entry: python build.py --mac.
cmake_minimum_required(VERSION 3.25)
set(CMAKE_OSX_ARCHITECTURES arm64)
set(CMAKE_OSX_DEPLOYMENT_TARGET 12.0)
project(pirates64 C CXX)

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(LINUX ${ROOT}/linux)

# Third-party libraries: <PIRATES_MAC_DEPS>/<library>/{include,lib}, made by macos/deps/build-deps.sh. A library that is
# not there is taken from Homebrew when PIRATES_MAC_HOMEBREW is set (headers and shared libraries only; the dev stopgap).
set(PIRATES_MAC_DEPS ${ROOT}/third_party/macos-arm64 CACHE PATH "arm64 SDL3, FFmpeg, vkd3d-shader, MoltenVK, Vulkan loader")
# The Direct3D 9 implementation: metal (the default; macos/d3d9metal, needs the Metal toolchain: xcodebuild -downloadComponent
# MetalToolchain) or dxvk (DXVK on MoltenVK, for development comparisons). A cache variable: a build folder keeps the renderer
# it was configured with (build.py --mac says so), so give the dxvk build a folder of its own (build/macos-dxvk).
set(PIRATES_MAC_RENDERER metal CACHE STRING "Direct3D 9 on macOS: metal or dxvk")
set_property(CACHE PIRATES_MAC_RENDERER PROPERTY STRINGS metal dxvk)
message(STATUS "Direct3D 9 renderer: ${PIRATES_MAC_RENDERER}")
if(NOT PIRATES_MAC_RENDERER STREQUAL "dxvk" AND NOT PIRATES_MAC_RENDERER STREQUAL "metal")
  message(FATAL_ERROR "PIRATES_MAC_RENDERER is dxvk or metal, not '${PIRATES_MAC_RENDERER}'")
endif()
if(PIRATES_MAC_RENDERER STREQUAL "metal")
  execute_process(COMMAND xcrun -sdk macosx metal --version RESULT_VARIABLE METAL_TOOLCHAIN_RESULT
                  OUTPUT_QUIET ERROR_QUIET)
  if(NOT METAL_TOOLCHAIN_RESULT EQUAL 0)
    message(FATAL_ERROR "PIRATES_MAC_RENDERER=metal needs Xcode's Metal toolchain; run: "
                        "xcodebuild -downloadComponent MetalToolchain")
  endif()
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
# DXVK is the one patched library: built at build time into build/macos-deps/dxvk (build.py --mac, macos/deps/build-deps.sh dxvk).
if(NOT DEFINED DXVK_PREFIX)
  set(DXVK_PREFIX ${ROOT}/build/macos-deps/dxvk)
endif()
if(PIRATES_MAC_RENDERER STREQUAL "dxvk")
  pirates_dep(MOLTENVK moltenvk)
  pirates_dep(VULKAN vulkan-loader)
endif()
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
  -ffp-contract=off -fno-math-errno)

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

# Direct3DCreate9: DXVK's d3d9 when it is built (without it the link census lists what is missing), or d3d9metal.
set(PIRATES_RPATHS @loader_path/lib ${SDL3_PREFIX}/lib)
if(PIRATES_MAC_RENDERER STREQUAL "metal")
  add_subdirectory(d3d9metal)
  set(PIRATES_D3D9 d3d9metal)
  list(APPEND PIRATES_RPATHS ${CMAKE_CURRENT_BINARY_DIR}/d3d9metal)
  # The window is a Metal one (SdlHost.cpp), and there is no DXVK environment to set (linux/winshim/main.cpp).
  target_compile_definitions(pirates64 PRIVATE PIRATES_D3D9METAL)
  target_compile_definitions(winshim PRIVATE PIRATES_D3D9METAL)
  # d3d9metal's stencil masks and cull modes against Direct3D 9's rules (the spyglass lens, the sword trails), through the
  # device itself: build with --target stencilcheck, run from this build folder.
  add_executable(stencilcheck EXCLUDE_FROM_ALL tests/stencilcheck.cpp)
  target_link_libraries(stencilcheck PRIVATE win_compat winshim d3d9metal ${SDL3_LIBRARY})
  set_target_properties(stencilcheck PROPERTIES BUILD_RPATH "${SDL3_PREFIX}/lib;${CMAKE_CURRENT_BINARY_DIR}/d3d9metal")
  # State blocks (the screen flash's CreateStateBlock / Apply round trip, reference counts): --target statecheck.
  add_executable(statecheck EXCLUDE_FROM_ALL tests/statecheck.cpp)
  target_link_libraries(statecheck PRIVATE win_compat winshim d3d9metal ${SDL3_LIBRARY})
  set_target_properties(statecheck PROPERTIES BUILD_RPATH "${SDL3_PREFIX}/lib;${CMAKE_CURRENT_BINARY_DIR}/d3d9metal")
elseif(EXISTS ${DXVK_PREFIX}/lib/libdxvk_d3d9.dylib)
  set(PIRATES_D3D9 ${DXVK_PREFIX}/lib/libdxvk_d3d9.dylib)
  list(APPEND PIRATES_RPATHS ${DXVK_PREFIX}/lib)
else()
  message(STATUS "${DXVK_PREFIX}/lib/libdxvk_d3d9.dylib is missing: pirates64 is linked without DXVK")
endif()
# ld64 resolves archives in any order, so no --start-group; libc++ is dynamic (-static-libstdc++ has no meaning here).
target_link_libraries(pirates64 PRIVATE win_compat ${ENGINE_LIBS} winshim d3dx miles bink ${SDL3_LIBRARY} ${PIRATES_D3D9})
set_target_properties(pirates64 PROPERTIES BUILD_RPATH "${PIRATES_RPATHS}" INSTALL_RPATH "@loader_path/lib")
