cmake_minimum_required(VERSION 3.20)
project(NativeDock VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(NativeDock WIN32
    src/main.cpp
    src/app/ApplicationCore.cpp
    src/app/ApplicationCore.h
    src/window/DockWindow.cpp
    src/window/DockWindow.h
    src/renderer/DockRenderer.cpp
    src/renderer/DockRenderer.h
    resources/app.manifest
)

target_compile_definitions(NativeDock PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

if(MSVC)
    target_compile_options(NativeDock PRIVATE /W4 /permissive- /EHsc)
else()
    target_compile_options(NativeDock PRIVATE -Wall -Wextra -Wpedantic)
endif()

target_link_libraries(NativeDock PRIVATE
    d2d1
    dwrite
    dwmapi
    user32
    ole32
)

set_target_properties(NativeDock PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
