cmake_minimum_required(VERSION 3.25)

if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
endif()
if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()

set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(fire VERSION 0.7.0 LANGUAGES CXX)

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
    src/fire.rc
)

target_compile_definitions(fire PRIVATE FIRE_VERSION=L"${PROJECT_VERSION}")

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
