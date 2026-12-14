# Tests of the POSIX side of the platform layer (src/platform/os), built on
# their own, outside the game's build. From the repository root:
#
#   cmake -S tools/platform_tests -B build-platform-tests -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE="$PWD"/cmake/toolchains/linux-i686.cmake
#   cmake --build build-platform-tests
#   ctest --test-dir build-platform-tests --output-on-failure
#
# The toolchain path must be absolute: CMake resolves a relative one against
# the build and source directories, not the directory it was started from.
cmake_minimum_required(VERSION 3.20)
project(gt3_platform_tests CXX)

if(WIN32)
    message(FATAL_ERROR "platform_tests check the POSIX implementations; Windows has the real calls")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)
get_filename_component(GT3PC_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)

enable_testing()

add_executable(ini_test ini_test.cpp ${GT3PC_ROOT}/src/platform/os/ini_posix.cpp)
target_include_directories(ini_test PRIVATE ${GT3PC_ROOT}/src)
target_compile_options(ini_test PRIVATE -Wall -Wextra)
add_test(NAME ini COMMAND ini_test)

add_executable(fs_test fs_test.cpp ${GT3PC_ROOT}/src/platform/os/fs_posix.cpp)
target_include_directories(fs_test PRIVATE ${GT3PC_ROOT}/src)
target_compile_options(fs_test PRIVATE -Wall -Wextra)
add_test(NAME fs COMMAND fs_test)

# The Win32 wide-character calls (src/platform/os/win_wide_posix.cpp) through
# win_compat.h alone, as a file written for <windows.h> reaches them: one line
# per call; `win_wide_test --plant <call>' makes that call's check fail (the
# control, exit 1).
add_executable(win_wide_test win_wide_test.cpp ${GT3PC_ROOT}/src/platform/os/win_wide_posix.cpp
    ${GT3PC_ROOT}/src/platform/os/ini_posix.cpp ${GT3PC_ROOT}/src/platform/os/fs_posix.cpp
    ${GT3PC_ROOT}/src/platform/os/eucjp.cpp)
target_include_directories(win_wide_test PRIVATE ${GT3PC_ROOT}/src)
target_compile_options(win_wide_test PRIVATE -Wall -Wextra)
add_test(NAME win_wide COMMAND win_wide_test)
set_tests_properties(win_wide PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME win_wide_planted COMMAND win_wide_test --plant CloseHandle)
set_tests_properties(win_wide_planted PROPERTIES WILL_FAIL TRUE ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")

# Where an engine's add-ons are (src/platform/addon_folders.h) over the
# wide-character calls: [Addons] Folder absolute ("/.."), from the ini's own
# folder ("..\main"), empty and missing.
add_executable(addon_folders_test addon_folders_test.cpp ${GT3PC_ROOT}/src/platform/os/win_wide_posix.cpp
    ${GT3PC_ROOT}/src/platform/os/ini_posix.cpp ${GT3PC_ROOT}/src/platform/os/fs_posix.cpp
    ${GT3PC_ROOT}/src/platform/os/eucjp.cpp)
target_include_directories(addon_folders_test PRIVATE ${GT3PC_ROOT}/src)
target_compile_options(addon_folders_test PRIVATE -Wall -Wextra)
add_test(NAME addon_folders COMMAND addon_folders_test)
set_tests_properties(addon_folders PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")

# EUC-JP as Windows' code page 20932 has it (src/platform/os/eucjp.cpp): the
# samples of the Windows build's databases, the code page's NLS file (Wine's:
# a Bottles prefix has one; none: that part is skipped) and glibc's iconv.
set(GT3PC_CP20932_NLS "$ENV{HOME}/.var/app/com.usebottles.bottles/data/bottles/bottles/gt3pc/drive_c/windows/syswow64/c_20932.nls"
    CACHE FILEPATH "code page 20932's NLS file (c_20932.nls) eucjp_test compares with; - for none")
if(NOT GT3PC_CP20932_NLS STREQUAL "-" AND NOT EXISTS "${GT3PC_CP20932_NLS}")
    message(STATUS "eucjp_test: no ${GT3PC_CP20932_NLS}; the NLS file part is skipped")
    set(GT3PC_CP20932_NLS "-" CACHE FILEPATH "" FORCE)
endif()
add_executable(eucjp_test eucjp_test.cpp ${GT3PC_ROOT}/src/platform/os/eucjp.cpp)
target_include_directories(eucjp_test PRIVATE ${GT3PC_ROOT}/src)
target_compile_options(eucjp_test PRIVATE -Wall -Wextra)
add_test(NAME eucjp COMMAND eucjp_test ${CMAKE_CURRENT_SOURCE_DIR}/eucjp_samples.txt ${GT3PC_CP20932_NLS})

# The interface's languages (src/platform/ui_text.cpp): the catalogues built
# in by the build's own generator (cmake/embed_languages.cmake, from lang/),
# the session's language by SDL_GetPreferredLocales (SDL3 from
# CMAKE_PREFIX_PATH or ~/opt/i386; without it ui_text.cpp reads the locale's
# variables itself), and a program without the catalogues as the control.
set(GT3PC_TEST_CATALOGUE ${CMAKE_CURRENT_BINARY_DIR}/languages_catalogue.cpp)
file(GLOB GT3PC_TEST_POS LIST_DIRECTORIES false CONFIGURE_DEPENDS ${GT3PC_ROOT}/lang/*.po)
add_custom_command(OUTPUT ${GT3PC_TEST_CATALOGUE}
    COMMAND ${CMAKE_COMMAND} -DOUT=${GT3PC_TEST_CATALOGUE} -DLANG_DIR=${GT3PC_ROOT}/lang
            -P ${GT3PC_ROOT}/cmake/embed_languages.cmake
    DEPENDS ${GT3PC_TEST_POS} ${GT3PC_ROOT}/cmake/embed_languages.cmake
    VERBATIM)
find_package(SDL3 CONFIG QUIET PATHS $ENV{HOME}/opt/i386 NO_DEFAULT_PATH)
find_package(SDL3 CONFIG QUIET)
foreach(t ui_text_test ui_text_none_test)
    add_executable(${t} ui_text_test.cpp ${GT3PC_ROOT}/src/platform/ui_text.cpp)
    target_include_directories(${t} PRIVATE ${GT3PC_ROOT}/src)
    target_compile_options(${t} PRIVATE -Wall -Wextra)
    if(SDL3_FOUND)
        target_link_libraries(${t} PRIVATE SDL3::SDL3)
    else()
        target_compile_definitions(${t} PRIVATE GT3PC_UI_TEXT_NO_SDL)
    endif()
endforeach()
target_sources(ui_text_test PRIVATE ${GT3PC_TEST_CATALOGUE})
if(SDL3_FOUND)
    message(STATUS "ui_text_test: SDL3 ${SDL3_VERSION} (${SDL3_DIR})")
else()
    message(STATUS "ui_text_test: no SDL3; the locale's variables read without it")
endif()
add_test(NAME ui_text COMMAND ui_text_test)
add_test(NAME ui_text_none COMMAND ui_text_none_test --none)

# The PNG files (src/platform/png_image.cpp over LodePNG, cmake/lodepng.cmake:
# downloaded once into third_party/): pixels and the pHYs chunk's aspect
# ratio written and read back.
include(${GT3PC_ROOT}/cmake/lodepng.cmake)
add_executable(png_test png_test.cpp ${GT3PC_ROOT}/src/platform/png_image.cpp
    ${GT3PC_ROOT}/src/platform/os/fs_posix.cpp)
target_include_directories(png_test PRIVATE ${GT3PC_ROOT}/src)
target_compile_options(png_test PRIVATE -Wall -Wextra)
target_link_libraries(png_test PRIVATE gt3_lodepng)
add_test(NAME png COMMAND png_test)

# The crash report (src/platform/posix/crash_posix.cpp): a child's SIGSEGV
# reported with the guilty function's name, the control without the handler,
# and another thread's stack (log_stack).  The log without SDL's message box.
find_package(Threads REQUIRED)
add_executable(crash_test crash_test.cpp ${GT3PC_ROOT}/src/platform/posix/crash_posix.cpp
    ${GT3PC_ROOT}/src/platform/posix/log_posix.cpp ${GT3PC_ROOT}/src/platform/posix/memstat_posix.cpp)
target_include_directories(crash_test PRIVATE ${GT3PC_ROOT}/src)
target_compile_options(crash_test PRIVATE -Wall -Wextra)
target_compile_definitions(crash_test PRIVATE GT3PC_LOG_NO_SDL)
target_link_libraries(crash_test PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
add_test(NAME crash COMMAND crash_test)

# The game heap's arena (src/platform/posix/heap_arena_posix.cpp): below
# 0x80000000, the default size and GT3PC_HEAP_MB's.
add_executable(arena_test arena_test.cpp ${GT3PC_ROOT}/src/platform/posix/heap_arena_posix.cpp
    ${GT3PC_ROOT}/src/platform/posix/log_posix.cpp)
target_include_directories(arena_test PRIVATE ${GT3PC_ROOT}/src)
target_compile_options(arena_test PRIVATE -Wall -Wextra)
target_compile_definitions(arena_test PRIVATE GT3PC_LOG_NO_SDL)
target_link_libraries(arena_test PRIVATE Threads::Threads)
add_test(NAME arena COMMAND arena_test)
add_test(NAME arena_env COMMAND arena_test 1024)
set_tests_properties(arena_env PROPERTIES ENVIRONMENT GT3PC_HEAP_MB=1024)

# The game window on SDL3 (src/platform/sdl/window_sdl.cpp): its keys as the
# Windows virtual keys, the hotkeys, the mouse, the keys' names (SDL's) and
# the Windows build's gt3pc.ini (window_test_win.ini, written by
# win_ini_probe.cpp) read the same - SDL's dummy video driver, no display.
# The same program opens a real window for keys injected from outside
# (`window_test keys <ini> <seconds> --expect ..', xdotool) and for the
# display modes (`window_test modes [WxH]'); those need a display and are
# not run by ctest.  The controllers (src/platform/gamepad.cpp) on the
# window's loop: SDL's own virtual gamepad and wheel plugged in and out
# (`window_test pads', no /dev/uinput), and the keyboard alone without a
# device (`window_test nopads'), both on the dummy driver.
if(SDL3_FOUND)
    add_executable(window_test window_test.cpp ${GT3PC_ROOT}/src/platform/sdl/window_sdl.cpp
        ${GT3PC_ROOT}/src/platform/gamepad.cpp ${GT3PC_ROOT}/src/platform/joy_names.cpp
        ${GT3PC_ROOT}/src/platform/wheel_ffb.cpp ${GT3PC_ROOT}/src/platform/input_map.cpp ${GT3PC_ROOT}/src/platform/ui_text.cpp
        ${GT3PC_ROOT}/src/platform/os/ini_posix.cpp ${GT3PC_ROOT}/src/platform/png_image.cpp
        ${GT3PC_ROOT}/src/platform/os/fs_posix.cpp)
    target_include_directories(window_test PRIVATE ${GT3PC_ROOT}/src)
    target_compile_options(window_test PRIVATE -Wall -Wextra)
    set_source_files_properties(${GT3PC_ROOT}/src/platform/sdl/window_sdl.cpp PROPERTIES
        COMPILE_DEFINITIONS GT3PC_WINDOW_ICON="${GT3PC_ROOT}/gt3pc.ico"
        OBJECT_DEPENDS ${GT3PC_ROOT}/gt3pc.ico)
    target_link_libraries(window_test PRIVATE SDL3::SDL3 gt3_lodepng Threads::Threads)
    add_test(NAME window_map COMMAND window_test map ${CMAKE_CURRENT_SOURCE_DIR}/window_test_win.ini)
    set_tests_properties(window_map PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME window_pads COMMAND window_test pads ${CMAKE_CURRENT_SOURCE_DIR}/window_test_win.ini)
    add_test(NAME window_nopads COMMAND window_test nopads ${CMAKE_CURRENT_SOURCE_DIR}/window_test_win.ini)
    set_tests_properties(window_pads window_nopads PROPERTIES
        ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;TMPDIR=${CMAKE_CURRENT_BINARY_DIR}")
else()
    message(STATUS "window_test: no SDL3; not built")
endif()

# The Direct3D 11 device on DXVK-native (src/platform/gpu.cpp) on the SDL3
# window: the device made, 120 frames cleared with a colour and presented
# (the colour read back), the frame rate with and without vsync, and
# exclusive fullscreen applied and left (`gpu_test modes', not run by
# ctest: a display that can change its mode).  It needs a display and a
# Vulkan device: without a display it is skipped (exit 77).  DXVK-native
# from cmake/dxvk.cmake (a system package, else ~/opt/i386), its libraries
# found at run time through LD_LIBRARY_PATH (set for ctest).
set(GT3PC_DXVK_OPTIONAL ON)
include(${GT3PC_ROOT}/cmake/dxvk.cmake)
if(SDL3_FOUND AND TARGET gt3_dxvk)
    add_executable(gpu_test gpu_test.cpp ${GT3PC_ROOT}/src/platform/gpu.cpp
        ${GT3PC_ROOT}/src/platform/sdl/window_sdl.cpp ${GT3PC_ROOT}/src/platform/gamepad.cpp
        ${GT3PC_ROOT}/src/platform/joy_names.cpp ${GT3PC_ROOT}/src/platform/wheel_ffb.cpp
        ${GT3PC_ROOT}/src/platform/input_map.cpp ${GT3PC_ROOT}/src/platform/ui_text.cpp
        ${GT3PC_ROOT}/src/platform/os/ini_posix.cpp ${GT3PC_ROOT}/src/platform/png_image.cpp
        ${GT3PC_ROOT}/src/platform/os/fs_posix.cpp ${GT3PC_ROOT}/src/platform/posix/memstat_posix.cpp)
    target_include_directories(gpu_test PRIVATE ${GT3PC_ROOT}/src)
    target_compile_options(gpu_test PRIVATE -Wall -Wextra)
    target_link_libraries(gpu_test PRIVATE gt3_dxvk SDL3::SDL3 gt3_lodepng Threads::Threads)
    set(_gt3pc_gpu_path "${GT3PC_DXVK_LIBDIR}")
    if(TARGET SDL3::SDL3-shared)
        string(APPEND _gt3pc_gpu_path ":$<TARGET_FILE_DIR:SDL3::SDL3-shared>")
    endif()
    set(_gt3pc_gpu_env "LD_LIBRARY_PATH=${_gt3pc_gpu_path}" "SDL_AUDIO_DRIVER=dummy")
    add_test(NAME gpu_frames COMMAND gpu_test frames 120)
    add_test(NAME gpu_frames_vsync COMMAND gpu_test frames 120 --vsync 1)
    set_tests_properties(gpu_frames gpu_frames_vsync PROPERTIES ENVIRONMENT "${_gt3pc_gpu_env}" SKIP_RETURN_CODE 77)
else()
    message(STATUS "gpu_test: no SDL3 or no DXVK-native; not built")
endif()

# The game-thread scheduler and the FPU mode (sched/, also buildable alone).
add_subdirectory(sched)

# The sound output over SDL3 and the .mp3 decoder (audio/, also buildable
# alone; the music it plays: GT3PC_TEST_ADS, GT3PC_TEST_MP3, audio/CMakeLists.txt).
add_subdirectory(audio)
