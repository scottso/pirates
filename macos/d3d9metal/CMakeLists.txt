# libd3d9metal.dylib: Direct3D 9 on Metal for the macOS build. It exports only
# Direct3DCreate9. Plan: docs/features/macos_port.md (Metal backend).
#
# Two halves, because Objective-C's BOOL and Wine's collide: the Direct3D side (.cpp) includes Wine's headers and the
# game's compatibility prefix, the Metal side (.mm, ARC) includes Apple's, and metal_backend.h is all they share.
# The backend's own shaders are compiled to d3d9metal.metallib at build time; nothing from the game is checked in.
enable_language(OBJCXX)
set(CMAKE_OBJCXX_STANDARD 20)

add_library(d3d9metal_d3d OBJECT
  d3d9_entry.cpp device.cpp device_draw.cpp ff_state.cpp formats.cpp resources.cpp sm1_translate.cpp vertex_layout.cpp)
target_link_libraries(d3d9metal_d3d PRIVATE win_compat)
target_compile_options(d3d9metal_d3d PRIVATE -fno-rtti -fexceptions -fvisibility=hidden -Wall -Wno-unused-variable -Wno-missing-exception-spec)
set_target_properties(d3d9metal_d3d PROPERTIES CXX_STANDARD 20 CXX_EXTENSIONS ON POSITION_INDEPENDENT_CODE ON)

# log.cpp is here because the game's compatibility prefix (win_compat) redirects snprintf and fopen to the shim.
add_library(d3d9metal_mtl OBJECT backend.mm draw.mm frame.mm log.cpp pipelines.mm pso_cache.cpp present.mm resources.mm shader.mm)
target_include_directories(d3d9metal_mtl PRIVATE ${SDL3_PREFIX}/include)
target_compile_options(d3d9metal_mtl PRIVATE -fobjc-arc -fvisibility=hidden -Wall)
set_target_properties(d3d9metal_mtl PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(d3d9metal SHARED $<TARGET_OBJECTS:d3d9metal_d3d> $<TARGET_OBJECTS:d3d9metal_mtl>)
target_link_libraries(d3d9metal PRIVATE ${SDL3_LIBRARY} "-framework Metal" "-framework QuartzCore"
                      "-framework Foundation" "-framework CoreGraphics")
target_link_options(d3d9metal PRIVATE -Wl,-exported_symbol,_Direct3DCreate9)
set_target_properties(d3d9metal PROPERTIES
  LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
  BUILD_RPATH "${SDL3_PREFIX}/lib")

# d3d9metal.metallib beside the dylib: one .air per .metal file (fast math is the Metal compiler's default and is left
# on: -fno-fast-math measured 2026-12-18 changes a few hundred pixels per frame by rounding, no visible or frame-time
# difference), then metallib. Debug and RelWithDebInfo keep line tables and the sources for the GPU debugger.
set(METAL_SOURCES shaders/clear.metal shaders/present.metal shaders/blit.metal shaders/fixedfunc.metal)
set(METAL_FLAGS -std=macos-metal2.4 -mmacosx-version-min=12.0)
if(CMAKE_BUILD_TYPE MATCHES "^(Debug|RelWithDebInfo)$")
  list(APPEND METAL_FLAGS -gline-tables-only -frecord-sources)
endif()
set(METAL_AIR)
foreach(source ${METAL_SOURCES})
  get_filename_component(name ${source} NAME_WE)
  set(air ${CMAKE_CURRENT_BINARY_DIR}/${name}.air)
  add_custom_command(OUTPUT ${air}
    COMMAND xcrun -sdk macosx metal -c ${METAL_FLAGS} ${CMAKE_CURRENT_SOURCE_DIR}/${source} -o ${air}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${source} ${CMAKE_CURRENT_SOURCE_DIR}/ff_shared.h
    COMMENT "Metal ${source}" VERBATIM)
  list(APPEND METAL_AIR ${air})
endforeach()
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/d3d9metal.metallib
  COMMAND xcrun -sdk macosx metallib ${METAL_AIR} -o ${CMAKE_CURRENT_BINARY_DIR}/d3d9metal.metallib
  DEPENDS ${METAL_AIR} COMMENT "d3d9metal.metallib" VERBATIM)
add_custom_target(d3d9metal_shaders ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/d3d9metal.metallib)
add_dependencies(d3d9metal d3d9metal_shaders)
