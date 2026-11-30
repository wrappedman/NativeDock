cmake_minimum_required(VERSION 3.20)
project(NativeDock VERSION 1.0.0 LANGUAGES CXX)

# NativeDock is a Windows-only desktop application (Win32 + Direct2D/DirectWrite/WIC/D3D11).
# The platform-independent unit tests can be built on any host with -DNATIVEDOCK_BUILD_TESTS=ON.
option(NATIVEDOCK_BUILD_TESTS "Build the unit and Windows UI tests" OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT WIN32 AND NOT NATIVEDOCK_BUILD_TESTS)
    message(FATAL_ERROR "NativeDock targets Windows only (Win32 / Direct2D). Build the tests with -DNATIVEDOCK_BUILD_TESTS=ON.")
endif()

if(WIN32)
# All sources under src/ (the project is deliberately flat: one .cpp/.h pair per unit).
file(GLOB_RECURSE NATIVEDOCK_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")

# Icon + manifest (Per-Monitor V2 DPI awareness, Common Controls v6).
enable_language(RC)
list(APPEND NATIVEDOCK_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/resources/app.rc")

add_executable(NativeDock WIN32 ${NATIVEDOCK_SOURCES})

target_include_directories(NativeDock PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

target_compile_definitions(NativeDock PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    WINVER=0x0A00
    _WIN32_WINNT=0x0A00
    _WIN32_IE=0x0A00
)

if(MSVC)
    target_compile_options(NativeDock PRIVATE /W4 /permissive- /EHsc /utf-8 /MP)
    target_compile_definitions(NativeDock PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(NativeDock PRIVATE -Wall -Wextra -Wno-unused-parameter)
    # GUI subsystem + UTF-8 source files
    target_link_options(NativeDock PRIVATE -mwindows)
    target_compile_options(NativeDock PRIVATE -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

target_link_libraries(NativeDock PRIVATE
    d2d1            # Direct2D 1.1 rendering
    dwrite          # DirectWrite text
    d3d11           # D3D11 device backing the D2D device context
    dxgi            # swap chain
    dwmapi          # DWM attributes (corner preference, dark mode, cloaked)
    windowscodecs   # WIC icon decoding / high quality scaling
    shcore          # monitor DPI
    user32
    gdi32
    shell32
    shlwapi         # path helpers
    ole32           # OLE drag & drop target
    oleaut32
    uuid
    comdlg32        # file dialogs
    comctl32        # tab / list / trackbar controls
    advapi32        # registry (run key)
    version         # version resources (file descriptions)
)

set_target_properties(NativeDock PROPERTIES
    OUTPUT_NAME "NativeDock"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# Copy the README next to the binary for "portable" builds.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
    add_custom_command(TARGET NativeDock POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
                "$<TARGET_FILE_DIR:NativeDock>/README.md")
endif()
endif()   # WIN32

# ---------------------------------------------------------------------------------------------
# Platform-independent unit tests (run on any host)
# ---------------------------------------------------------------------------------------------
if(NATIVEDOCK_BUILD_TESTS)
    enable_testing()
    add_executable(test_json tests/test_json.cpp src/util/Json.cpp)
    target_include_directories(test_json PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(test_json PRIVATE cxx_std_17)
    add_test(NAME test_json COMMAND test_json)
    add_executable(test_placement tests/test_placement.cpp)
    target_include_directories(test_placement PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(test_placement PRIVATE cxx_std_17)
    add_test(NAME test_placement COMMAND test_placement)
    add_executable(test_dock_length tests/test_dock_length.cpp)
    target_include_directories(test_dock_length PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_features(test_dock_length PRIVATE cxx_std_17)
    add_test(NAME test_dock_length COMMAND test_dock_length)
    if(WIN32)
        set(TEST_SETTINGS_SOURCES ${NATIVEDOCK_SOURCES})
        list(FILTER TEST_SETTINGS_SOURCES EXCLUDE REGEX "/src/main\\.cpp$")
        add_executable(test_settings_win tests/test_settings_win.cpp ${TEST_SETTINGS_SOURCES})
        target_include_directories(test_settings_win PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_compile_definitions(test_settings_win PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00 _WIN32_IE=0x0A00)
        get_target_property(TEST_SETTINGS_LIBS NativeDock LINK_LIBRARIES)
        target_link_libraries(test_settings_win PRIVATE ${TEST_SETTINGS_LIBS})
        add_test(NAME test_settings_win COMMAND test_settings_win)
    endif()
endif()
