# The native Linux build of the modern game: the same src/ and engine as the Windows x64 build, with
#   linux/winshim   the Win32 calls the game and the engine make, on SDL3 and POSIX
#   linux/d3dx      D3DX 9 (Wine's implementation, built natively; HLSL through vkd3d-shader)
#   linux/miles     the Miles calls the game makes, on an SDL3 audio stream
#   linux/bink      the Bink calls the game makes, on FFmpeg's Bink decoder
# Direct3D 9 is DXVK built natively (libdxvk_d3d9.so). Built inside linux/docker's image: see linux/build.sh.
cmake_minimum_required(VERSION 3.25)
project(pirates64 C CXX)

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(DEPS /opt/deps CACHE PATH "where SDL3, DXVK, vkd3d and FFmpeg are installed")
set(WINE_INCLUDE /usr/include/wine/wine/windows CACHE PATH "Wine's Windows SDK headers")

include(${CMAKE_CURRENT_SOURCE_DIR}/sources.cmake)
list(TRANSFORM GAMEBRYO_INCLUDE_DIRS PREPEND ${ROOT}/)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_EXTENSIONS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(PIRATES_ASAN "Build with AddressSanitizer" OFF)
if(PIRATES_ASAN)
  add_compile_options(-fsanitize=address -fsanitize-recover=address -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address)
endif()

# What every translation unit of the game and the engine gets: Windows' types and keywords.
add_library(win_compat INTERFACE)
target_include_directories(win_compat INTERFACE
  ${CMAKE_CURRENT_SOURCE_DIR}/compat/include
  ${ROOT}/build/casefix)
target_include_directories(win_compat SYSTEM INTERFACE
  ${WINE_INCLUDE}
  ${DEPS}/include)
target_compile_definitions(win_compat INTERFACE
  WIN32 _WINDOWS _DX9 NDEBUG PIRATES_LINUX
  WINE_UNICODE_NATIVE "__vectorcall=")
target_compile_options(win_compat INTERFACE
  -include ${CMAKE_CURRENT_SOURCE_DIR}/compat/pirates_linux.h
  -fdeclspec -fshort-wchar -fno-strict-aliasing -fwrapv
  -fno-delete-null-pointer-checks  # `if (this == NULL)` as in the original (clang drops it)
  -mavx2 -mfma -ffast-math -fno-finite-math-only)

set(PIRATES_PLATFORM_ID linux)
set(PIRATES_PLATFORM_LABEL Linux)
include(${CMAKE_CURRENT_SOURCE_DIR}/common.cmake)
pirates_add_libraries()

# The game's MSVC rand and srand (compat/pirates_crt.h, winshim/kernel.cpp): build with --target randcheck and run.
add_executable(randcheck EXCLUDE_FROM_ALL tests/randcheck.cpp)
target_link_libraries(randcheck PRIVATE win_compat winshim -L${DEPS}/lib -lSDL3 -lpthread -ldl)
set_target_properties(randcheck PROPERTIES BUILD_RPATH "${DEPS}/lib")

target_link_libraries(pirates64 PRIVATE win_compat
  -Wl,--start-group ${ENGINE_LIBS} winshim d3dx miles bink -Wl,--end-group
  -L${DEPS}/lib -lSDL3 -ldxvk_d3d9 -lpthread -ldl -lm
  -static-libstdc++ -static-libgcc)
set_target_properties(pirates64 PROPERTIES BUILD_RPATH "\$ORIGIN/lib" INSTALL_RPATH "\$ORIGIN/lib")
