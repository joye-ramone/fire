option(FARUI_BUILD_EXAMPLES "Build standalone farui examples" OFF)

add_library(farui STATIC
    src/app.cpp
    src/canvas.cpp
    src/crt_screen.cpp
    src/window.cpp
    src/widgets.cpp
    src/clipboard.cpp
    src/fonts.cpp
    src/hotkey.cpp
    src/text_edit.cpp
    src/text_viewer.cpp
    src/scroll_bar.cpp
    src/list_cursor.cpp
    src/list_box.cpp
    src/drop_list.cpp
    src/screen.cpp
    src/form.cpp
    src/char_window.cpp
    src/farui.cpp
)

# The shaders become arrays in headers. fxc comes with the Windows SDK.
find_program(FARUI_FXC fxc REQUIRED)
set(FARUI_SHADERS "${CMAKE_CURRENT_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${FARUI_SHADERS}")
function(farui_shader header profile entry)
    add_custom_command(OUTPUT "${FARUI_SHADERS}/${header}.h"
        COMMAND "${FARUI_FXC}" /nologo /O3 /WX /Qstrip_debug /Qstrip_reflect /T ${profile} /E ${entry}
                /Vn g_${header} /Fh "${FARUI_SHADERS}/${header}.h" "${CMAKE_CURRENT_SOURCE_DIR}/src/crt.hlsl"
        DEPENDS src/crt.hlsl
        VERBATIM)
    target_sources(farui PRIVATE "${FARUI_SHADERS}/${header}.h")
endfunction()
farui_shader(crt_corner vs_4_0 corner)
farui_shader(crt_blur_across ps_4_0 blur_across)
farui_shader(crt_blur_down ps_4_0 blur_down)
farui_shader(crt_bloom_lines ps_4_0 bloom_lines)
farui_shader(crt_bloom_across ps_4_0 bloom_across)
farui_shader(crt_bloom_down ps_4_0 bloom_down)
farui_shader(crt_trail ps_4_0 trail)
farui_shader(crt_burn ps_4_0 burn)
farui_shader(crt_screen_ps ps_4_0 screen)
target_include_directories(farui PRIVATE "${FARUI_SHADERS}")

target_include_directories(farui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(farui PUBLIC cxx_std_20)

target_compile_definitions(farui PUBLIC
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

if(MSVC)
    target_compile_options(farui PRIVATE /W4 /utf-8 /EHsc)
endif()

target_link_libraries(farui PUBLIC
    d2d1
    dwrite
    user32
    gdi32
    dwmapi
)

if(FARUI_BUILD_EXAMPLES)
    add_executable(farui_demo WIN32 examples/table_monitor.cpp)
    target_link_libraries(farui_demo PRIVATE farui)
    if(MSVC)
        target_compile_options(farui_demo PRIVATE /W4 /utf-8 /EHsc)
    endif()

    add_executable(farui_effects WIN32 examples/effects.cpp)
    target_link_libraries(farui_effects PRIVATE farui)
    if(MSVC)
        target_compile_options(farui_effects PRIVATE /W4 /utf-8 /EHsc)
    endif()

    add_executable(farui_controls WIN32 examples/controls.cpp)
    target_link_libraries(farui_controls PRIVATE farui)
    if(MSVC)
        target_compile_options(farui_controls PRIVATE /W4 /utf-8 /EHsc)
    endif()
endif()
