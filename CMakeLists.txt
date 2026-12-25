# Silent Hill Collection (SH2: Restless Dreams + SH4: The Room) — Multi-Game Native Android ARM64 Port
# Builds TWO fully isolated native game engines sharing SDL3 + glslang:
#   - libsh2recomp.so (XDK 3925, runs in android:process=":sh2")
#   - libsh4recomp.so (XDK 5849, runs in android:process=":sh4")
cmake_minimum_required(VERSION 3.22)
project(shcollection_port LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(REPO ${CMAKE_CURRENT_SOURCE_DIR})
set(SDK ${REPO}/sdk)
set(XBE_GENERATED_SH2 ${REPO}/generated/sh2 CACHE PATH "Statically recompiled SH2 default.xbe output")
set(XBE_GENERATED_SH4 ${REPO}/generated/sh4 CACHE PATH "Statically recompiled SH4 default.xbe output")

include(FetchContent)

# Shared SDL3 (windowing, Vulkan surface, audio stream, physical gamepad)
set(SDL_DIR "${REPO}/third_party/SDL")
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
add_subdirectory("${SDL_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/SDL" EXCLUDE_FROM_ALL)

# Shared glslang (HLSL -> SPIR-V runtime shader translation)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)
set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
set(SKIP_GLSLANG_INSTALL ON CACHE BOOL "" FORCE)
set(ALLOW_EXTERNAL_SPIRV_TOOLS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    glslang
    GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
    GIT_TAG 15.1.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(glslang)

# SDK portable runtime (compiled per target so each sees its own XDK image_symbols.h)
file(GLOB SDK_RUNTIME_SOURCES "${SDK}/runtime/*/*.cpp")
list(FILTER SDK_RUNTIME_SOURCES EXCLUDE REGEX
    "/runtime/app/|/core/input\\.cpp$|/core/log\\.cpp$|/gpu/(d3d12|render_thread)\\.cpp$|/audio/xaudio2\\.cpp$"
)

# Shared host engine modules
set(COMMON_ENGINE_SOURCES
    ${REPO}/engine/core/config.cpp
    ${REPO}/engine/core/cheats.cpp
    ${REPO}/engine/core/logger.cpp
    ${REPO}/engine/core/perf_hint.cpp
    ${REPO}/engine/core/storage.cpp
    ${REPO}/engine/core/runtime_host.cpp
    ${REPO}/engine/core/jni_bridge.cpp
    ${REPO}/engine/video/gpu_queue.cpp
    ${REPO}/engine/video/shader_compiler.cpp
    ${REPO}/engine/video/vk_backend.cpp
    ${REPO}/engine/audio/sdl_audio.cpp
    ${REPO}/engine/input/pad_hub.cpp
    ${REPO}/engine/entry/main.cpp
)

function(add_sh_recomp_target TARGET_NAME GAME_MACRO CONFIG_TOML GEN_DIR)
    set(EXTRA_SOURCES ${ARGN})
    if(NOT EXISTS "${GEN_DIR}/x86_func_mapping.cpp")
        message(FATAL_ERROR "Missing recompiled code in ${GEN_DIR}. Run xbe_recomp ${CONFIG_TOML} --xdk sdk/xdk first.")
    endif()

    file(STRINGS "${CONFIG_TOML}" PART_LINE REGEX "^partitions *=")
    string(REGEX MATCH "[0-9]+" PART_COUNT "${PART_LINE}")
    math(EXPR LAST_PART "${PART_COUNT} - 1")

    set(RECOMP_SOURCES "${GEN_DIR}/x86_func_mapping.cpp")
    foreach(idx RANGE ${LAST_PART})
        list(APPEND RECOMP_SOURCES "${GEN_DIR}/x86_recomp.${idx}.cpp")
    endforeach()

    add_library(${TARGET_NAME} SHARED
        ${SDK_RUNTIME_SOURCES}
        ${COMMON_ENGINE_SOURCES}
        ${EXTRA_SOURCES}
        ${RECOMP_SOURCES}
    )

    target_include_directories(${TARGET_NAME} PRIVATE
        ${REPO}/engine
        ${REPO}/engine/compat
        ${SDK}/runtime
        ${SDK}/harness/compat
        ${GEN_DIR}
    )

    target_compile_definitions(${TARGET_NAME} PRIVATE
        ${GAME_MACRO}=1
        XBE_VERBOSE_LOG=1
        XBE_RENDER_THREAD=1
        ENABLE_HLSL=1
    )

    target_compile_options(${TARGET_NAME} PRIVATE
        -fno-strict-aliasing
        -fsigned-char
    )

    # Host & SDK sources compiled with bionic/memfd shim, -O3, and ThinLTO for minimal draw-call CPU overhead
    set_source_files_properties(${SDK_RUNTIME_SOURCES} ${COMMON_ENGINE_SOURCES} ${EXTRA_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-include;${REPO}/engine/compat/crt_shim.h;-O3;-flto=thin;-ffunction-sections;-fdata-sections"
    )
    set_source_files_properties(${RECOMP_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-O3;-w;-fno-strict-aliasing;-fsigned-char"
    )

    target_link_libraries(${TARGET_NAME} PRIVATE
        SDL3::SDL3
        glslang
        glslang-default-resource-limits
        SPIRV
        vulkan
        android
        log
        dl
    )

    target_link_options(${TARGET_NAME} PRIVATE -flto=thin -Wl,--gc-sections -Wl,-z,max-page-size=16384)
endfunction()

# 1. Silent Hill 2: Restless Dreams (USA, XDK 3925)
add_sh_recomp_target(sh2recomp SH_GAME_SH2 "${REPO}/config/silenthill2.toml" "${XBE_GENERATED_SH2}"
    ${REPO}/engine/video/d3d_5233_ext.cpp
    ${REPO}/engine/video/d3d_3925_ext.cpp
    ${REPO}/engine/games/sh2/game_hooks_sh2.cpp
)

# 2. Silent Hill 4: The Room (USA, XDK 5849)
add_sh_recomp_target(sh4recomp SH_GAME_SH4 "${REPO}/config/silenthill4.toml" "${XBE_GENERATED_SH4}"
    ${REPO}/engine/games/sh4/sh4_ext.cpp
    ${REPO}/engine/games/sh4/game_hooks_sh4.cpp
)
