# Run at the end of `cmake --install --component app` (macos/CMakeLists.txt): finishes Pirates64.app.
# Inputs: APP_DIR (the bundle), SIGN_IDENTITY ("-" is ad hoc).
#  1. Rpaths: every absolute LC_RPATH (the dev build's third_party and build-tree folders) is deleted from the
#     libraries; the executable's single @executable_path/../Frameworks comes from INSTALL_RPATH.
#  2. Signs inside out (libraries, executable, bundle).
#  3. Fails the install when the executable or a library names a dylib that is neither a system one nor in
#     Contents/Frameworks, or keeps an absolute (non-@) LC_RPATH.

set(FRAMEWORKS "${APP_DIR}/Contents/Frameworks")
set(EXECUTABLE "${APP_DIR}/Contents/MacOS/pirates64")
file(GLOB BUNDLED_LIBS "${FRAMEWORKS}/*.dylib")

function(bundle_rpaths file out)
  execute_process(COMMAND otool -l "${file}" OUTPUT_VARIABLE text COMMAND_ERROR_IS_FATAL ANY)
  string(REGEX MATCHALL "cmd LC_RPATH[^\n]*\n[^\n]*\n *path [^\n]*" blocks "${text}")
  set(paths)
  foreach(block IN LISTS blocks)
    string(REGEX REPLACE ".*path ([^ \n]*) \\(offset.*" "\\1" path "${block}")
    list(APPEND paths "${path}")
  endforeach()
  set(${out} "${paths}" PARENT_SCOPE)
endfunction()

function(bundle_deps file out)
  execute_process(COMMAND otool -L "${file}" OUTPUT_VARIABLE text COMMAND_ERROR_IS_FATAL ANY)
  string(REGEX MATCHALL "\n\t[^ \n]+ \\(compatibility" lines "${text}")
  set(deps)
  foreach(line IN LISTS lines)
    string(REGEX REPLACE "^\n\t([^ ]+) .*" "\\1" dep "${line}")
    list(APPEND deps "${dep}")
  endforeach()
  set(${out} "${deps}" PARENT_SCOPE)
endfunction()

# 1.
foreach(lib IN LISTS BUNDLED_LIBS)
  bundle_rpaths("${lib}" rpaths)
  foreach(path IN LISTS rpaths)
    if(NOT path MATCHES "^@")
      execute_process(COMMAND install_name_tool -delete_rpath "${path}" "${lib}" COMMAND_ERROR_IS_FATAL ANY)
    endif()
  endforeach()
endforeach()

# 2. (install_name_tool and CMake's own rpath rewrite invalidate signatures, so this comes after them.)
foreach(file IN LISTS BUNDLED_LIBS ITEMS "${EXECUTABLE}" "${APP_DIR}")
  execute_process(COMMAND codesign --force --timestamp=none -s "${SIGN_IDENTITY}" "${file}"
                  RESULT_VARIABLE rc ERROR_VARIABLE err)
  if(rc)
    message(FATAL_ERROR "codesign failed for ${file}: ${err}")
  endif()
endforeach()

# 3.
set(problems)
foreach(file IN LISTS BUNDLED_LIBS ITEMS "${EXECUTABLE}")
  get_filename_component(self "${file}" NAME)
  bundle_rpaths("${file}" rpaths)
  foreach(path IN LISTS rpaths)
    if(NOT path MATCHES "^@")
      list(APPEND problems "${self}: absolute rpath ${path}")
    endif()
  endforeach()
  bundle_deps("${file}" deps)
  foreach(dep IN LISTS deps)
    if(dep MATCHES "^(/usr/lib/|/System/Library/)")
      continue()
    elseif(dep MATCHES "^@rpath/(.+)$")
      # the match runs first, so CMAKE_MATCH_1 is this dependency's name
      if(EXISTS "${FRAMEWORKS}/${CMAKE_MATCH_1}")
        continue()
      endif()
    endif()
    list(APPEND problems "${self}: dependency ${dep} is not a system library and not in Contents/Frameworks")
  endforeach()
endforeach()
if(problems)
  string(REPLACE ";" "\n  " problems "${problems}")
  message(FATAL_ERROR "Pirates64.app is not self-contained:\n  ${problems}")
endif()
execute_process(COMMAND codesign --verify --deep --strict "${APP_DIR}" RESULT_VARIABLE rc ERROR_VARIABLE err)
if(rc)
  message(FATAL_ERROR "codesign --verify failed: ${err}")
endif()
message(STATUS "Pirates64.app: self-contained, signed (${SIGN_IDENTITY})")
