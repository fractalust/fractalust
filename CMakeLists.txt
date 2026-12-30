# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

# The version is written only in VERSION. Nix passes the full one with
# -DPROJECT_VERSION_FULL, which adds .<revCount>+g<rev> after "-dev".
# project() only accepts the numbers.
if(NOT DEFINED PROJECT_VERSION_FULL)
  file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PROJECT_VERSION_FULL LIMIT_COUNT 1)
endif()
string(REGEX MATCH "^[0-9]+(\\.[0-9]+)*" _version_numbers "${PROJECT_VERSION_FULL}")
if(NOT _version_numbers)
  message(FATAL_ERROR "VERSION must start with a number, got '${PROJECT_VERSION_FULL}'")
endif()
project(fractalust VERSION ${_version_numbers} LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)
include(GNUInstallDirs)

# OpenGL ES 3.0 instead of OpenGL 3.3. The shaders are the same 3.3 program
# with a GLSL ES 3.00 header. WebGL 2 and the R36S Mali-G31 provide ES 3.0.
# Emscripten always uses it.
if(EMSCRIPTEN)
  set(FRACTALUST_GLES_DEFAULT ON)
else()
  set(FRACTALUST_GLES_DEFAULT OFF)
endif()
option(FRACTALUST_GLES "Use OpenGL ES 3.0 instead of OpenGL 3.3" ${FRACTALUST_GLES_DEFAULT})

if(EMSCRIPTEN)
  # SDL3 is a static build (see nix/wasm.nix). Emscripten's toolchain limits
  # find_*() to its sysroot, so the prefix is used directly.
  if(NOT SDL3_ROOT OR NOT EXISTS "${SDL3_ROOT}/lib/libSDL3.a" OR NOT EXISTS "${SDL3_ROOT}/include/SDL3/SDL.h")
    message(FATAL_ERROR "Set SDL3_ROOT to a static SDL3 build with lib/libSDL3.a and include/SDL3/SDL.h")
  endif()
  set(SDL3_INCLUDE_DIRS "${SDL3_ROOT}/include")
  set(SDL3_LIBRARIES "${SDL3_ROOT}/lib/libSDL3.a")
  set(BUILD_TESTING OFF CACHE BOOL "No tests in the WebAssembly build" FORCE)
  set(FRACTALUST_OPENXR OFF CACHE BOOL "No headsets in the WebAssembly build" FORCE)
elseif(NOT SDL3_LIBRARIES)
  # A cross build whose SDL3 is not a CMake package passes SDL3_INCLUDE_DIRS
  # and SDL3_LIBRARIES (see nix/r36s.nix).
  find_package(SDL3 REQUIRED CONFIG)
  set(SDL3_LIBRARIES SDL3::SDL3)
endif()

add_library(fractalust_core STATIC
  src/ambience.cpp src/chips.c src/cockpit.cpp src/cockpit_valkyrie.cpp src/d64.cpp src/drive.cpp src/eidolon.cpp src/eidolon_controls.cpp src/fractalus.cpp src/fractalus_controls.cpp src/legend.cpp src/machine.cpp src/menu.cpp src/models.cpp
  src/rift.cpp src/rift_controls.cpp src/savestates.cpp src/scenery.cpp
  src/shapes.cpp src/t64.cpp src/trace.cpp src/zip.cpp)
target_include_directories(fractalust_core PUBLIC src)
target_include_directories(fractalust_core SYSTEM PUBLIC third_party/chips)
target_compile_options(fractalust_core PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra>)

add_library(fractalust_gl STATIC
  src/cave.cpp src/gl_api.cpp src/gl_window.cpp src/overlay.cpp src/pad_labels.cpp src/renderer.cpp src/vr.cpp)
target_include_directories(fractalust_gl PUBLIC ${SDL3_INCLUDE_DIRS})
target_compile_options(fractalust_gl PRIVATE -Wall -Wextra)
target_link_libraries(fractalust_gl PUBLIC fractalust_core ${SDL3_LIBRARIES})
if(FRACTALUST_GLES)
  target_compile_definitions(fractalust_gl PUBLIC FRACTALUST_GLES=1)
  message(STATUS "OpenGL ES 3.0")
endif()

# Head-mounted displays, --vr
find_package(OpenXR CONFIG QUIET)
option(FRACTALUST_OPENXR "Support head-mounted displays with OpenXR" ${OpenXR_FOUND})
if(FRACTALUST_OPENXR)
  find_package(OpenXR REQUIRED CONFIG)
  target_compile_definitions(fractalust_gl PUBLIC FRACTALUST_OPENXR)
  target_link_libraries(fractalust_gl PRIVATE OpenXR::openxr_loader ${CMAKE_DL_LIBS})
  # SteamVR's proximity button and standby, for auto. The header is enough
  # at build time; the library loads the user's runtime.
  find_path(OPENVR_INCLUDE_DIR NAMES openvr/openvr.h)
  find_library(OPENVR_LIBRARY NAMES openvr_api)
  if(OPENVR_INCLUDE_DIR AND OPENVR_LIBRARY)
    target_include_directories(fractalust_gl SYSTEM PRIVATE ${OPENVR_INCLUDE_DIR})
    target_compile_definitions(fractalust_gl PRIVATE FRACTALUST_OPENVR=1)
    target_link_libraries(fractalust_gl PRIVATE ${OPENVR_LIBRARY})
  endif()
  message(STATUS "OpenVR proximity: ${OPENVR_LIBRARY}")
endif()
message(STATUS "OpenXR (--vr): ${FRACTALUST_OPENXR}")

if(NOT EMSCRIPTEN)
  add_executable(fractalust-headless src/headless.cpp)
  target_compile_options(fractalust-headless PRIVATE -Wall -Wextra)
  target_link_libraries(fractalust-headless PRIVATE fractalust_gl)
endif()

add_executable(fractalust src/main.cpp src/game_data.c src/user_dirs.c src/startup_report.c)
target_compile_options(fractalust PRIVATE -Wall -Wextra)
target_compile_definitions(fractalust PRIVATE FRACTALUST_VERSION="${PROJECT_VERSION_FULL}")
target_link_libraries(fractalust PRIVATE fractalust_gl)

if(WIN32)
  enable_language(RC)
  configure_file(mk/windows/fractalust.rc.in fractalust.rc @ONLY)
  target_sources(fractalust PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/fractalust.rc)
  target_compile_definitions(fractalust_gl PRIVATE _WIN32_WINNT=0x0601)
  target_compile_definitions(fractalust PRIVATE _WIN32_WINNT=0x0601)
  if(MINGW)
    # Console subsystem: missing ROM/disk errors must be readable in the terminal.
    target_link_options(fractalust PRIVATE -static-libgcc -static-libstdc++ -mconsole)
    if(TARGET fractalust-headless)
      target_link_options(fractalust-headless PRIVATE -static-libgcc -static-libstdc++ -mconsole)
    endif()
  endif()
endif()

if(EMSCRIPTEN)
  # The codebase uses C++ exceptions for error reporting.
  target_compile_options(fractalust_core PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fexceptions>)
  target_compile_options(fractalust_gl PRIVATE -fexceptions)
  target_compile_options(fractalust PRIVATE -fexceptions)
  # The web page: fractalust.html (also as index.html) with its .js and .wasm.
  set_target_properties(fractalust PROPERTIES SUFFIX ".html")
  target_link_options(fractalust PRIVATE
    --shell-file ${CMAKE_CURRENT_SOURCE_DIR}/mk/wasm/shell.html
    -fexceptions
    -sDISABLE_EXCEPTION_CATCHING=0
    -sALLOW_MEMORY_GROWTH=1
    # Emscripten 6 makes growable memory a resizable ArrayBuffer, which
    # TextDecoder rejects (a blank page at startup); grow the classic way.
    -sGROWABLE_ARRAYBUFFERS=0
    -sFORCE_FILESYSTEM=1
    -lidbfs.js
    -sMIN_WEBGL_VERSION=2
    -sMAX_WEBGL_VERSION=2
    -sGL_ENABLE_GET_PROC_ADDRESS=1
    -sSTACK_SIZE=1048576
    -sINVOKE_RUN=0
    "-sEXPORTED_RUNTIME_METHODS=FS,callMain"
    -sENVIRONMENT=web)
  set_property(TARGET fractalust APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/mk/wasm/shell.html)
  set(_web ${CMAKE_CURRENT_BINARY_DIR}/fractalust)
  install(FILES ${_web}.html ${_web}.js ${_web}.wasm DESTINATION .)
  install(FILES ${_web}.html DESTINATION . RENAME index.html)
else()
  install(TARGETS fractalust RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(BUILD_TESTING)
  add_test(NAME version COMMAND fractalust --version)
  set_tests_properties(version PROPERTIES PASS_REGULAR_EXPRESSION "^fractalust [0-9]")
  add_executable(test_drive tests/test_drive.cpp)
  target_link_libraries(test_drive PRIVATE fractalust_core)
  add_test(NAME drive COMMAND test_drive)
  add_executable(test_images tests/test_images.cpp)
  target_link_libraries(test_images PRIVATE fractalust_core)
  add_test(NAME images COMMAND test_images)
  add_executable(test_fractalus tests/test_fractalus.cpp)
  target_link_libraries(test_fractalus PRIVATE fractalust_core)
  add_test(NAME fractalus COMMAND test_fractalus)
  add_executable(test_eidolon tests/test_eidolon.cpp)
  target_link_libraries(test_eidolon PRIVATE fractalust_core)
  add_test(NAME eidolon COMMAND test_eidolon)
  add_executable(test_rift tests/test_rift.cpp)
  target_link_libraries(test_rift PRIVATE fractalust_core)
  add_test(NAME rift COMMAND test_rift)
  add_executable(test_vr tests/test_vr.cpp)
  target_link_libraries(test_vr PRIVATE fractalust_core)
  add_test(NAME vr COMMAND test_vr)
  add_executable(test_controls tests/test_controls.cpp)
  target_link_libraries(test_controls PRIVATE fractalust_core)
  add_test(NAME controls COMMAND test_controls)
  add_executable(test_models tests/test_models.cpp)
  target_link_libraries(test_models PRIVATE fractalust_core)
  add_test(NAME models COMMAND test_models)
  add_executable(test_ambience tests/test_ambience.cpp)
  target_link_libraries(test_ambience PRIVATE fractalust_core)
  foreach(part game wind music atmosphere both) # independent, for ctest -j
    add_test(NAME ambience_${part} COMMAND test_ambience ${part})
  endforeach()
  add_executable(test_scenery tests/test_scenery.cpp)
  target_link_libraries(test_scenery PRIVATE fractalust_core)
  add_test(NAME scenery COMMAND test_scenery)
  add_executable(test_menu tests/test_menu.cpp)
  target_link_libraries(test_menu PRIVATE fractalust_core)
  add_test(NAME menu COMMAND test_menu)
  add_executable(test_pad_labels tests/test_pad_labels.cpp)
  target_link_libraries(test_pad_labels PRIVATE fractalust_gl)
  add_test(NAME pad_labels COMMAND test_pad_labels)
  add_executable(test_cockpit tests/test_cockpit.cpp)
  target_link_libraries(test_cockpit PRIVATE fractalust_core)
  add_test(NAME cockpit COMMAND test_cockpit)
endif()
