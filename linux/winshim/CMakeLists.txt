file(GLOB WINSHIM_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(winshim STATIC ${WINSHIM_SOURCES})
target_include_directories(winshim PRIVATE ${ROOT}/src ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(winshim PRIVATE win_compat)
target_compile_options(winshim PRIVATE -Wall -Wno-unused-parameter -Wno-missing-field-initializers)

# The CPU gate must run on a CPU without AVX2: it is the one file that is not compiled for it.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/cpucheck.cpp PROPERTIES COMPILE_OPTIONS "-mno-avx2;-mno-fma;-mno-avx")
endif()
