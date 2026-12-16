add_library(farui STATIC
    src/farui.cpp
)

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

target_link_libraries(farui PUBLIC
    d2d1
    dwrite
    user32
    gdi32
    dwmapi
)
