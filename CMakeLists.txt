cmake_minimum_required(VERSION 3.24)

# Ensure older subprojects (such as zlib 1.3.1) configure cleanly under CMake 4.x+
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)

project(VPXHighScoreCards VERSION 0.9.0 LANGUAGES C CXX)
set(HSC_VERSION_STRING "0.9.0-beta.3")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Link MSVC runtime statically so plugin-highscorecards64.dll and CLI have zero external runtime DLL dependencies.
# VPX MsgPlugin / VPXPlugin interfaces are pure C ABI across the DLL boundary.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

option(HSC_ENABLE_FREETYPE "Enable FreeType font rendering" ON)
option(HSC_BUILD_TESTS "Build unit tests" ON)

if(NOT HSC_ENABLE_FREETYPE)
    message(FATAL_ERROR "HSC_ENABLE_FREETYPE must be ON for Phase 2+ dual-style FreeType rendering.")
endif()

include(FetchContent)

# --- nlohmann/json ---
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)

# --- zlib (static) ---
set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    zlib
    GIT_REPOSITORY https://github.com/madler/zlib.git
    GIT_TAG v1.3.1
    GIT_SHALLOW TRUE
)

# --- FreeType (static, zero external image/compression deps) ---
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    freetype
    GIT_REPOSITORY https://github.com/freetype/freetype.git
    GIT_TAG VER-2-13-3
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(nlohmann_json zlib freetype)

# --- Core Static Library ---
add_library(highscorecards_core STATIC
    core/src/atomic_io.cpp
    core/src/logger.cpp
    core/src/apng_encoder.cpp
    core/src/theme_yaml_sync.cpp
    core/src/memmap_loader.cpp
    core/src/central_paths.cpp
    core/src/spike_nvram_extractor.cpp
    core/src/nvram_extractor.cpp
    core/src/vpreg_extractor.cpp
    core/src/score_extractor.cpp
    core/src/content_hash.cpp
    core/src/state_cache.cpp
    core/src/batch_generator.cpp
    core/src/font_engine.cpp
    core/src/card_renderer.cpp
    core/src/renderer_hud.cpp
    core/src/renderer_dmd.cpp
)

target_include_directories(highscorecards_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/core/include
    SYSTEM PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/external/vpx_plugin_api
        ${zlib_SOURCE_DIR}
        ${zlib_BINARY_DIR}
)

target_link_libraries(highscorecards_core
    PUBLIC
        nlohmann_json::nlohmann_json
        zlibstatic
        freetype
)

target_compile_definitions(highscorecards_core PUBLIC
    HSC_HAS_FREETYPE=1
    HSC_VERSION_STRING="${HSC_VERSION_STRING}"
)

if(MSVC)
    target_compile_options(highscorecards_core PRIVATE /W4 /utf-8 /EHsc)
    target_compile_definitions(highscorecards_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

# --- VPX 10.9 Plugin DLL ---
add_library(plugin-highscorecards64 SHARED
    plugin/src/plugin_main.cpp
    plugin/src/paged_ui_sheet.cpp
)
set_target_properties(plugin-highscorecards64 PROPERTIES
    PREFIX ""
    OUTPUT_NAME "plugin-highscorecards64"
)
target_link_libraries(plugin-highscorecards64 PRIVATE highscorecards_core)
if(MSVC)
    target_compile_options(plugin-highscorecards64 PRIVATE /W4 /utf-8 /EHsc)
endif()

# Copy plugin.cfg and runtime assets alongside built binaries for self-contained execution
add_custom_command(TARGET plugin-highscorecards64 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/plugin/plugin.cfg"
        "$<TARGET_FILE_DIR:plugin-highscorecards64>/plugin.cfg"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/rom_aliases.json"
        "$<TARGET_FILE_DIR:plugin-highscorecards64>/rom_aliases.json"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
        "$<TARGET_FILE_DIR:plugin-highscorecards64>/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/custom_maps"
        "$<TARGET_FILE_DIR:plugin-highscorecards64>/custom_maps"
)

# --- Standalone CLI ---
add_executable(highscorecards-cli
    cli/src/main.cpp
)
target_link_libraries(highscorecards-cli PRIVATE highscorecards_core)
if(MSVC)
    target_compile_options(highscorecards-cli PRIVATE /W4 /utf-8 /EHsc)
endif()

# --- Unit Tests ---
if(HSC_BUILD_TESTS)
    enable_testing()
    add_executable(hsc_core_tests
        tests/core_tests.cpp
        plugin/src/paged_ui_sheet.cpp
    )
    target_include_directories(hsc_core_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/plugin/src
    )
    target_link_libraries(hsc_core_tests PRIVATE highscorecards_core)
    if(MSVC)
        target_compile_options(hsc_core_tests PRIVATE /W4 /utf-8 /EHsc)
    endif()
    add_test(NAME hsc_core_tests COMMAND hsc_core_tests)
endif()
