# Silent Hill Collection (SH2 Xbox + SH3 PC + SH4 Xbox) — Multi-Game Native Android ARM64 Port
# Builds THREE fully isolated native x86->ARM64 Vulkan engines sharing SDL3 + glslang:
#   - libsh2recomp.so   (SH2 Restless Dreams, Xbox XDK 3925, android:process=":sh2")
#   - libsh3pcrecomp.so (SH3 PC Windows PE32, Win32/D3D8->Vulkan, android:process=":sh3")
#   - libsh4recomp.so   (SH4 The Room, Xbox XDK 5849, android:process=":sh4")
cmake_minimum_required(VERSION 3.22)
project(shcollection_port LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(REPO ${CMAKE_CURRENT_SOURCE_DIR})
set(SDK ${REPO}/sdk)
set(XBE_GENERATED_SH2 ${REPO}/generated/sh2 CACHE PATH "Statically recompiled SH2 default.xbe output")
set(XBE_GENERATED_SH4 ${REPO}/generated/sh4 CACHE PATH "Statically recompiled SH4 default.xbe output")
set(XBE_GENERATED_SH3_PC ${REPO}/generated/sh3_pc CACHE PATH "Statically recompiled SH3 PC sh3.exe output")
set(SHC_PGO_MODE "OFF" CACHE STRING "Clang PGO mode: OFF, GENERATE, or USE")
set(SHC_PGO_DIR "${REPO}/ci/pgo" CACHE PATH "Directory containing merged <game>.profdata files for PGO USE")

function(apply_shc_pgo TARGET_NAME PROFILE_NAME)
    string(TOUPPER "${SHC_PGO_MODE}" _pgo_mode)
    if(_pgo_mode STREQUAL "GENERATE")
        set(_pgo_pattern "/storage/emulated/0/SilentHillCollection/pgo/${PROFILE_NAME}_%p.profraw")
        target_compile_definitions(${TARGET_NAME} PRIVATE SHC_PGO_GENERATE=1)
        target_compile_options(${TARGET_NAME} PRIVATE
            "-fprofile-generate=${_pgo_pattern}"
        )
        get_target_property(_ttype ${TARGET_NAME} TYPE)
        if(_ttype STREQUAL "SHARED_LIBRARY" OR _ttype STREQUAL "EXECUTABLE")
            target_link_options(${TARGET_NAME} PRIVATE "-fprofile-generate=${_pgo_pattern}")
        endif()
        message(STATUS "PGO [GENERATE]: ${TARGET_NAME} -> ${_pgo_pattern}")
    elseif(_pgo_mode STREQUAL "USE")
        set(_profdata "${SHC_PGO_DIR}/${PROFILE_NAME}.profdata")
        if(EXISTS "${_profdata}")
            target_compile_options(${TARGET_NAME} PRIVATE
                "-fprofile-use=${_profdata}"
                -Wno-profile-instr-unprofiled
                -Wno-profile-instr-out-of-date
            )
            get_target_property(_ttype ${TARGET_NAME} TYPE)
            if(_ttype STREQUAL "SHARED_LIBRARY" OR _ttype STREQUAL "EXECUTABLE")
                target_link_options(${TARGET_NAME} PRIVATE "-fprofile-use=${_profdata}")
            endif()
            message(STATUS "PGO [USE]: ${TARGET_NAME} <- ${_profdata}")
        else()
            message(STATUS "PGO [USE]: ${_profdata} not found, building ${TARGET_NAME} without PGO")
        endif()
    endif()
endfunction()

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
        XBE_RENDER_THREAD=1
        ENABLE_HLSL=1
    )

    target_compile_options(${TARGET_NAME} PRIVATE
        -fno-strict-aliasing
        -fsigned-char
    )

    # Host & SDK sources compiled with bionic/memfd shim, -O3, ThinLTO, and dead-code stripping
    set_source_files_properties(${SDK_RUNTIME_SOURCES} ${COMMON_ENGINE_SOURCES} ${EXTRA_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-include;${REPO}/engine/compat/crt_shim.h;-O3;-flto=thin;-fomit-frame-pointer;-ffp-contract=fast;-ffunction-sections;-fdata-sections"
    )
    set_source_files_properties(${RECOMP_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-O3;-w;-fno-strict-aliasing;-fsigned-char;-fomit-frame-pointer;-ffunction-sections;-fdata-sections"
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
apply_shc_pgo(sh2recomp sh2)

# 2. Silent Hill 4: The Room (USA, XDK 5849)
add_sh_recomp_target(sh4recomp SH_GAME_SH4 "${REPO}/config/silenthill4.toml" "${XBE_GENERATED_SH4}"
    ${REPO}/engine/games/sh4/sh4_ext.cpp
    ${REPO}/engine/games/sh4/game_hooks_sh4.cpp
)
apply_shc_pgo(sh4recomp sh4)

# 2b. Silent Hill 3 (PC, Windows PE32 sh3.exe) — Unified x86 Recompiler + Win32/D3D8/DSound8/DInput8 -> Vulkan 1.1+
if(EXISTS "${XBE_GENERATED_SH3_PC}/x86_func_mapping.cpp")
    set(SDK_RUNTIME_NO_XDK_SOURCES ${SDK_RUNTIME_SOURCES})
    list(FILTER SDK_RUNTIME_NO_XDK_SOURCES EXCLUDE REGEX "/runtime/xdk/")

    file(STRINGS "${REPO}/config/silenthill3_pc.toml" SH3PC_PART_LINE REGEX "^partitions *=")
    string(REGEX MATCH "[0-9]+" SH3PC_PART_COUNT "${SH3PC_PART_LINE}")
    math(EXPR SH3PC_LAST_PART "${SH3PC_PART_COUNT} - 1")
    set(SH3PC_RECOMP_SOURCES "${XBE_GENERATED_SH3_PC}/x86_func_mapping.cpp")
    foreach(idx RANGE ${SH3PC_LAST_PART})
        list(APPEND SH3PC_RECOMP_SOURCES "${XBE_GENERATED_SH3_PC}/x86_recomp.${idx}.cpp")
    endforeach()

    set(SH3PC_WIN32_SOURCES
        ${REPO}/engine/win32/win32_kernel.cpp
        ${REPO}/engine/win32/win32_user.cpp
        ${REPO}/engine/win32/win32_dsound_dinput.cpp
        ${REPO}/engine/win32/win32_d3d8.cpp
        ${REPO}/engine/games/sh3_pc/game_hooks_sh3_pc.cpp
    )

    add_library(sh3pcrecomp SHARED
        ${SDK_RUNTIME_NO_XDK_SOURCES}
        ${COMMON_ENGINE_SOURCES}
        ${SH3PC_WIN32_SOURCES}
        ${SH3PC_RECOMP_SOURCES}
    )

    target_include_directories(sh3pcrecomp PRIVATE
        ${REPO}/engine
        ${REPO}/engine/compat
        ${SDK}/runtime
        ${SDK}/harness/compat
        ${XBE_GENERATED_SH3_PC}
    )

    target_compile_definitions(sh3pcrecomp PRIVATE
        SH_GAME_SH3_PC=1
        XBE_RENDER_THREAD=1
        ENABLE_HLSL=1
    )

    target_compile_options(sh3pcrecomp PRIVATE
        -fno-strict-aliasing
        -fsigned-char
    )

    set_source_files_properties(${SDK_RUNTIME_NO_XDK_SOURCES} ${COMMON_ENGINE_SOURCES} ${SH3PC_WIN32_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-include;${REPO}/engine/compat/crt_shim.h;-O3;-flto=thin;-fomit-frame-pointer;-ffp-contract=fast;-ffunction-sections;-fdata-sections"
    )
    set_source_files_properties(${SH3PC_RECOMP_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-O3;-w;-fno-strict-aliasing;-fsigned-char;-fomit-frame-pointer;-ffunction-sections;-fdata-sections"
    )

    target_link_libraries(sh3pcrecomp PRIVATE
        SDL3::SDL3
        glslang
        glslang-default-resource-limits
        SPIRV
        vulkan
        android
        log
        dl
    )

    target_link_options(sh3pcrecomp PRIVATE -flto=thin -Wl,--gc-sections -Wl,-z,max-page-size=16384)
    apply_shc_pgo(sh3pcrecomp sh3pc)
    message(STATUS "SH3 PC native x86->ARM64 Vulkan target enabled: libsh3pcrecomp.so")
endif()

# =============================================================================
