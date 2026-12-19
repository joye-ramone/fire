cmake_minimum_required(VERSION 3.25)

if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
endif()
if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()

set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(fire LANGUAGES CXX RC)

# --- Version: what fire.exe's Properties, the window's badge and the tray
# tooltip show. It comes from git - the newest v* tag, plus the number of
# commits since it - so a build of a tagged commit is that version and nothing
# has to be edited for a release. Without git (a source zip) it is the fallback
# below. -DFIRE_VERSION=1.2.3 overrides.
# It is worked out when CMake configures, not on every build.
set(FIRE_VERSION_FALLBACK "0.0.0") # unknown
if(NOT FIRE_VERSION)
    find_package(Git QUIET)
    if(GIT_FOUND)
        execute_process(
            COMMAND ${GIT_EXECUTABLE} describe --tags --match "v[0-9]*" --dirty
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            OUTPUT_VARIABLE FIRE_VERSION
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )
    endif()
endif()
if(NOT FIRE_VERSION MATCHES "^v?[0-9]+\\.[0-9]+")
    set(FIRE_VERSION "${FIRE_VERSION_FALLBACK}")
endif()
string(REGEX REPLACE "^v" "" FIRE_VERSION_TEXT "${FIRE_VERSION}")
string(REGEX MATCH "^([0-9]+)\\.([0-9]+)(\\.([0-9]+))?(-([0-9]+)-g[0-9a-f]+)?" _version_parts "${FIRE_VERSION_TEXT}")
set(FIRE_VERSION_MAJOR "${CMAKE_MATCH_1}")
set(FIRE_VERSION_MINOR "${CMAKE_MATCH_2}")
set(FIRE_VERSION_PATCH "${CMAKE_MATCH_4}")
set(FIRE_VERSION_BUILD "${CMAKE_MATCH_6}") # commits since the tag
foreach(_part PATCH BUILD)
    if(FIRE_VERSION_${_part} STREQUAL "")
        set(FIRE_VERSION_${_part} 0)
    endif()
endforeach()
message(STATUS "fire version: ${FIRE_VERSION_TEXT}")
configure_file(src/version.h.in ${CMAKE_BINARY_DIR}/generated/version.h @ONLY)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Reusable Far Manager–style Win32 + Direct2D/DirectWrite UI library
add_subdirectory(lib/farui)

add_executable(fire WIN32
    src/main.cpp
    src/config.cpp
    src/history.cpp
    src/calc.cpp
    src/fuzzy.cpp
    src/sources_static.cpp
    src/sources_live.cpp
    src/sysinfo.cpp
    src/tetris.cpp
    src/settings_dialog.cpp
    src/console_window.cpp
    src/file_viewer.cpp
    src/launcher.cpp
    src/ui.cpp
    src/ui_actions.cpp
    src/ui_updates.cpp
    third_party/ghupdate/update.cpp # vendored, unmodified; see its VERSION.txt
    src/fire.rc
)

# version.h, for the sources and the resource compiler; ghupdate/update.h.
target_include_directories(fire PRIVATE ${CMAKE_BINARY_DIR}/generated third_party)

if(MSVC)
    target_compile_options(fire PRIVATE /W4 /utf-8 /EHsc)
    target_link_options(fire PRIVATE /SUBSYSTEM:WINDOWS)
else()
    target_compile_options(fire PRIVATE -Wall -Wextra -O2)
    target_link_options(fire PRIVATE -mwindows)
endif()

target_link_libraries(fire PRIVATE
    farui
    shell32
    ole32
    shlwapi
    powrprof
    psapi
    advapi32
    iphlpapi
    ws2_32
    bcrypt
    windowscodecs
)

set_target_properties(fire PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/out"
)

add_custom_command(TARGET fire POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E echo "Built: $<TARGET_FILE:fire>"
    COMMAND cmd /c "if not exist \"$<TARGET_FILE_DIR:fire>\\fire.ini\" copy /Y \"${CMAKE_SOURCE_DIR}\\fire.ini\" \"$<TARGET_FILE_DIR:fire>\\fire.ini\" >nul"
)
