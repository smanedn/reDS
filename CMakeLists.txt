cmake_minimum_required(VERSION 3.20)
project(reDS VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(WIN32)
    add_compile_definitions(
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _CRT_SECURE_NO_WARNINGS
        _USE_MATH_DEFINES
        __WIN32__
    )
endif()

# ------------------------------------------------------------------------------
# melonDS 1.1 Core (static library, 100% savestate compatible with melonDS 1.1)
# ------------------------------------------------------------------------------
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/third_party/melonDS/cmake")

# Detect host/target architecture for melonDS ARM JIT
if(CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64|X64")
    set(ARCHITECTURE "x86_64" CACHE STRING "" FORCE)
    add_compile_definitions(ARCHITECTURE_x86_64=1)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|aarch64|AARCH64")
    set(ARCHITECTURE "ARM64" CACHE STRING "" FORCE)
    add_compile_definitions(ARCHITECTURE_ARM64=1)
endif()

set(DIRENT_INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/third_party/dirent/include" CACHE PATH "" FORCE)
set(ENABLE_OGLRENDERER ON CACHE BOOL "" FORCE)
set(ENABLE_GDBSTUB OFF CACHE BOOL "" FORCE)
if(ARCHITECTURE STREQUAL "x86_64" OR ARCHITECTURE STREQUAL "ARM64")
    set(ENABLE_JIT ON CACHE BOOL "" FORCE)
else()
    set(ENABLE_JIT OFF CACHE BOOL "" FORCE)
endif()
set(BUILD_QT_SDL OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

add_subdirectory(third_party/melonDS/src)

# Silence noisy third-party MSVC warnings on melonDS core and enable C++20 + GCC builtin shims
if(MSVC)
    target_compile_options(core PRIVATE /W0 "$<$<COMPILE_LANGUAGE:CXX>:/std:c++20>" "$<$<COMPILE_LANGUAGE:CXX>:/Zc:char8_t->")
    target_compile_options(core PUBLIC "/FI${CMAKE_SOURCE_DIR}/src/platform/msvc_compat.h")
    target_compile_options(teakra PRIVATE /W0)
endif()

# ------------------------------------------------------------------------------
# GLAD (OpenGL 4.3 Core, bundled with melonDS)
# ------------------------------------------------------------------------------
add_library(glad STATIC
    third_party/melonDS/src/frontend/glad/glad.c
)
target_include_directories(glad PUBLIC
    "${CMAKE_SOURCE_DIR}/third_party/melonDS/src/frontend/glad"
)

# ------------------------------------------------------------------------------
# SDL2 (static)
# ------------------------------------------------------------------------------
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/SDL2 EXCLUDE_FROM_ALL)

# ------------------------------------------------------------------------------
# Dear ImGui (SDL2 + OpenGL3 backend)
# ------------------------------------------------------------------------------
add_library(imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/backends/imgui_impl_sdl2.cpp
    third_party/imgui/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui PUBLIC
    "${CMAKE_SOURCE_DIR}/third_party/imgui"
    "${CMAKE_SOURCE_DIR}/third_party/imgui/backends"
)
target_link_libraries(imgui PUBLIC SDL2::SDL2-static)

# ------------------------------------------------------------------------------
# Header-only dependencies
# ------------------------------------------------------------------------------
add_library(reds_third_party INTERFACE)
target_include_directories(reds_third_party INTERFACE
    "${CMAKE_SOURCE_DIR}/third_party/glm"
    "${CMAKE_SOURCE_DIR}/third_party/json/single_include"
    "${CMAKE_SOURCE_DIR}/third_party/stb"
    "${CMAKE_SOURCE_DIR}/third_party/tinygltf/attic"
    "${CMAKE_SOURCE_DIR}/third_party/melonDS/src"
    "${CMAKE_SOURCE_DIR}/third_party/melonDS/src/xxhash"
)

# ------------------------------------------------------------------------------
# reDS Executable
# ------------------------------------------------------------------------------
add_executable(reDS
    src/main.cpp
    src/platform/PlatformImpl.cpp
    src/platform/FileDialog.cpp
    src/core/Config.cpp
    src/core/GeometryCapture.cpp
    src/core/Emulator.cpp
    src/core/GameLibrary.cpp
    src/core/RemasterPack.cpp
    src/core/AssetManager.cpp
    src/core/ClipRecorder.cpp
    src/renderer/RemasterShaders.cpp
    src/renderer/ProceduralMeshes.cpp
    src/renderer/ObjectTracker.cpp
    src/renderer/RemasterRenderer3D.cpp
    src/renderer/DisplayCompositor.cpp
    src/ui/Theme.cpp
    src/ui/AppUI.cpp
)

target_include_directories(reDS PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
)

target_link_libraries(reDS PRIVATE
    core
    glad
    imgui
    SDL2::SDL2-static
    reds_third_party
)

if(WIN32)
    target_link_libraries(reDS PRIVATE
        opengl32
        comdlg32
        ole32
        shell32
        dwmapi
        uxtheme
        winmm
        imm32
        version
        setupapi
        cfgmgr32
    )
    if(MSVC)
        target_compile_options(reDS PRIVATE /W3 /utf-8 /Zc:char8_t-)
        target_link_options(reDS PRIVATE /STACK:8388608)
    endif()
endif()

# Copy built-in starter packs next to binary
add_custom_command(TARGET reDS POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/packs"
        "$<TARGET_FILE_DIR:reDS>/packs"
)
