cmake_minimum_required(VERSION 3.22)
project(akmw40 LANGUAGES C CXX)

set(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")
get_filename_component(REPO_ROOT "${REPO_ROOT}" ABSOLUTE)
set(AK_SDL3_DIR "${REPO_ROOT}/build/sdl3-src/SDL3-3.4.18")
if(NOT EXISTS "${AK_SDL3_DIR}/CMakeLists.txt" OR NOT EXISTS "${REPO_ROOT}/build/gen/ak_rec.cpp")
    message(FATAL_ERROR "SDL3's source or build/gen isn't there: build with tools/android/build.sh")
endif()

set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory("${AK_SDL3_DIR}" "${CMAKE_BINARY_DIR}/sdl3")

set(AK_SRCS
    src/sms/sms.cpp src/sms/vdp.cpp src/sms/psg.cpp src/rt/rec.cpp src/host/game.cpp src/host/miracle.cpp
    src/host/arena.cpp src/host/food.cpp src/host/title_art.cpp src/host/icons.cpp src/host/i18n.cpp src/host/text.cpp
    src/host/msgtext.cpp src/host/endtext.cpp src/host/menu_sfx.cpp src/host/fm.cpp src/host/zip.cpp
    src/engine/engine.cpp src/engine/verify.cpp src/engine/hooks.cpp build/gen/ak_routines.cpp
    src/render/build.cpp src/render/akwide.cpp src/render/artpack.cpp src/render/cells.cpp src/render/glyphs.cpp
    build/gen/z80_interp.cpp build/gen/ak_rec.cpp src/render/renderer.cpp src/render/gl.cpp src/render/gfx_gl.cpp
    build/gen/shaders.cpp src/host/main.cpp src/host/menu.cpp src/host/settings.cpp src/render/gfx_sdlgpu.cpp
    src/pack/packgen.cpp src/pack/dumps.cpp src/pack/enhance.cpp src/pack/backdrops.cpp src/pack/writepng.cpp
    third_party/emu2413/emu2413.c third_party/puff/puff.c)
list(TRANSFORM AK_SRCS PREPEND "${REPO_ROOT}/")

add_library(main SHARED ${AK_SRCS})
set_target_properties(main PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_include_directories(main PRIVATE "${REPO_ROOT}/src" "${REPO_ROOT}/src/z80" "${REPO_ROOT}/build/gen")
set(AK_VERSION "dev" CACHE STRING "the version in the build (app/build.gradle: git describe)")
target_compile_definitions(main PRIVATE "AK_BUILD_ID=\"${AK_VERSION}-android\"")
target_compile_options(main PRIVATE -O2 -ffp-contract=off -Wno-unused-function
    $<$<COMPILE_LANGUAGE:C>:-w>)
set_source_files_properties("${REPO_ROOT}/build/gen/ak_rec.cpp" "${REPO_ROOT}/build/gen/ak_routines.cpp"
    PROPERTIES COMPILE_OPTIONS "-O1")
target_link_libraries(main PRIVATE SDL3::SDL3 GLESv3 EGL android log)
