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
# 3. Silent Hill 3 (USA, PS2 SLUS-20622) — Static MIPS R5900 -> ARM64 + Vulkan GS
# =============================================================================
set(PS2_GENERATED_SH3 "${REPO}/generated/sh3" CACHE PATH "Statically recompiled SH3 PS2 ELF output")
set(PS2_SDK "${REPO}/sdk_ps2")

if(EXISTS "${PS2_GENERATED_SH3}" AND EXISTS "${PS2_SDK}/runtime/src/system.cpp")
    file(GLOB PS2_SH3_UNITS CONFIGURE_DEPENDS "${PS2_GENERATED_SH3}/*.cpp")
    if(PS2_SH3_UNITS)
        # --- ps2runtime (MIPS R5900 runtime, VU0/VU1, IOP, SPU2, SIO2, CDVD, MCFS) ---
        set(PS2_RT_SRCS
            ${PS2_SDK}/runtime/src/memory.cpp
            ${PS2_SDK}/runtime/src/os.cpp
            ${PS2_SDK}/runtime/src/dispatch.cpp
            ${PS2_SDK}/runtime/src/interp.cpp
            ${PS2_SDK}/runtime/src/ee_tier1.cpp
            ${PS2_SDK}/recomp/r5900.cpp
            ${PS2_SDK}/runtime/src/system.cpp
            ${PS2_SDK}/runtime/src/snapshot_pages.cpp
            ${PS2_SDK}/runtime/src/snapshot.cpp
            ${PS2_SDK}/runtime/src/kernel.cpp
            ${PS2_SDK}/runtime/src/hw.cpp
            ${PS2_SDK}/runtime/src/cop.cpp
            ${PS2_SDK}/runtime/src/disc.cpp
            ${PS2_SDK}/runtime/src/disc_folder.cpp
            ${PS2_SDK}/runtime/src/disc_bundle.cpp
            ${PS2_SDK}/runtime/src/inflate.cpp
            ${PS2_SDK}/runtime/src/dmac.cpp
            ${PS2_SDK}/runtime/src/vif.cpp
            ${PS2_SDK}/runtime/src/vu_micro.cpp
            ${PS2_SDK}/runtime/src/vu_jit.cpp
            ${PS2_SDK}/runtime/src/vu_jit_web.cpp
            ${PS2_SDK}/runtime/src/live_build.cpp
            ${PS2_SDK}/runtime/src/vu_live.cpp
            ${PS2_SDK}/runtime/src/ee_live.cpp
            ${PS2_SDK}/runtime/src/ipu/idct.cpp
            ${PS2_SDK}/runtime/src/ipu/ipu.cpp
            ${PS2_SDK}/runtime/src/gs/gs.cpp
            ${PS2_SDK}/runtime/src/gs/gif.cpp
            ${PS2_SDK}/runtime/src/gs/queue.cpp
            ${PS2_SDK}/runtime/src/gs/raster.cpp
            ${PS2_SDK}/runtime/src/gs/gpu/pcsx2tex.cpp
            ${PS2_SDK}/runtime/src/iop/cpu.cpp
            ${PS2_SDK}/runtime/src/iop/iop_live.cpp
            ${PS2_SDK}/runtime/src/iop/kernel.cpp
            ${PS2_SDK}/runtime/src/iop/libs.cpp
            ${PS2_SDK}/runtime/src/iop/hw.cpp
            ${PS2_SDK}/runtime/src/iop/spu2.cpp
            ${PS2_SDK}/runtime/src/iop/usb.cpp
            ${PS2_SDK}/runtime/src/iop/sio2.cpp
            ${PS2_SDK}/runtime/src/iop/io.cpp
            ${PS2_SDK}/runtime/src/iop/cdvd.cpp
            ${PS2_SDK}/runtime/src/iop/sif.cpp
            ${PS2_SDK}/runtime/src/iop/romdir.cpp
            ${PS2_SDK}/runtime/src/iop/mcfs.cpp
            ${PS2_SDK}/runtime/src/iop/cdvdfsv.cpp
            ${PS2_SDK}/recomp/vurecomp_gen.cpp
            ${PS2_SDK}/recomp/eerecomp_gen.cpp
            ${PS2_SDK}/recomp/codegen.cpp
            ${PS2_SDK}/recomp/analysis.cpp
            ${PS2_SDK}/recomp/elf.cpp
            ${PS2_SDK}/recomp/snr2.cpp
        )
        set(PS2_LIVE_HDRS "")
        foreach(entry "cpu:Cpu" "fpu:Fpu" "vu:Vu" "vu_ops:VuOps" "memory:Memory" "mmi:Mmi" "generated:Generated" "ee_live_abi:EeLiveAbi")
            string(REPLACE ":" ";" pair "${entry}")
            list(GET pair 0 hdr)
            list(GET pair 1 sym)
            set(live_hdr "${CMAKE_CURRENT_BINARY_DIR}/ps2_live_hdr_${hdr}.cpp")
            add_custom_command(OUTPUT "${live_hdr}"
                COMMAND ${CMAKE_COMMAND} -DSRC=${PS2_SDK}/runtime/include/ps2/${hdr}.hpp -DOUT=${live_hdr} -DNAME=kLiveHdr${sym} -P ${PS2_SDK}/cmake/embed.cmake
                DEPENDS ${PS2_SDK}/runtime/include/ps2/${hdr}.hpp ${PS2_SDK}/cmake/embed.cmake VERBATIM)
            list(APPEND PS2_LIVE_HDRS "${live_hdr}")
        endforeach()

        add_library(ps2runtime STATIC ${PS2_RT_SRCS} ${PS2_LIVE_HDRS})
        target_include_directories(ps2runtime PUBLIC ${PS2_SDK}/runtime/include PRIVATE ${PS2_SDK}/recomp ${PS2_SDK}/runtime/src)
        target_compile_options(ps2runtime PRIVATE -O3 -fomit-frame-pointer -ffunction-sections -fdata-sections -w)
        set_property(SOURCE ${PS2_SDK}/runtime/src/live_build.cpp APPEND PROPERTY COMPILE_DEFINITIONS "PS2_LIVE_DEFAULT_CXX=\"\"")
        apply_shc_pgo(ps2runtime sh3)

        # --- Modular PCSX2 Hardware Vulkan GS renderer (ARM64 NEON + in-process glslang) ---
        set(GSP "${PS2_SDK}/pcsx2-gs")
        set(GSP_SHIM "${PS2_SDK}/runtime/src/gs/pcsx2")
        set(GSP_SOURCES
            ${GSP}/pcsx2/Pcsx2Config.cpp
            ${GSP}/pcsx2/GS/GS.cpp
            ${GSP}/pcsx2/GS/GSBlock.cpp
            ${GSP}/pcsx2/GS/GSClut.cpp
            ${GSP}/pcsx2/GS/GSDrawingContext.cpp
            ${GSP}/pcsx2/GS/GSDrawingEnvironment.cpp
            ${GSP}/pcsx2/GS/GSDump.cpp
            ${GSP}/pcsx2/GS/GSLocalMemory.cpp
            ${GSP}/pcsx2/GS/GSLocalMemoryMultiISA.cpp
            ${GSP}/pcsx2/GS/GSPerfMon.cpp
            ${GSP}/pcsx2/GS/GSRingHeap.cpp
            ${GSP}/pcsx2/GS/GSState.cpp
            ${GSP}/pcsx2/GS/GSTables.cpp
            ${GSP}/pcsx2/GS/GSUtil.cpp
            ${GSP}/pcsx2/GS/GSVector.cpp
            ${GSP}/pcsx2/GS/GSXXH.cpp
            ${GSP}/pcsx2/GS/MultiISA.cpp
            ${GSP}/pcsx2/GS/Renderers/Common/GSDevice.cpp
            ${GSP}/pcsx2/GS/Renderers/Common/GSDirtyRect.cpp
            ${GSP}/pcsx2/GS/Renderers/Common/GSRenderer.cpp
            ${GSP}/pcsx2/GS/Renderers/Common/GSTexture.cpp
            ${GSP}/pcsx2/GS/Renderers/Common/GSVertexTrace.cpp
            ${GSP}/pcsx2/GS/Renderers/Common/GSVertexTraceFMM.cpp
            ${GSP}/pcsx2/GS/Renderers/HW/GSHwHack.cpp
            ${GSP}/pcsx2/GS/Renderers/HW/GSRendererHW.cpp
            ${GSP}/pcsx2/GS/Renderers/HW/GSRendererHWMultiISA.cpp
            ${GSP}/pcsx2/GS/Renderers/HW/GSTextureCache.cpp
            ${GSP}/pcsx2/GS/Renderers/HW/GSTextureReplacementLoaders.cpp
            ${GSP}/pcsx2/GS/Renderers/HW/GSTextureReplacements.cpp
            ${GSP}/pcsx2/GS/Renderers/Null/GSRendererNull.cpp
            ${GSP}/pcsx2/GS/Renderers/SW/GSDrawScanline.cpp
            ${GSP}/pcsx2/GS/Renderers/SW/GSRasterizer.cpp
            ${GSP}/pcsx2/GS/Renderers/SW/GSRendererSW.cpp
            ${GSP}/pcsx2/GS/Renderers/SW/GSTextureCacheSW.cpp
            ${GSP}/pcsx2/GS/Renderers/Vulkan/GSDeviceVK.cpp
            ${GSP}/pcsx2/GS/Renderers/Vulkan/GSTextureVK.cpp
            ${GSP}/pcsx2/GS/Renderers/Vulkan/VKBuilders.cpp
            ${GSP}/pcsx2/GS/Renderers/Vulkan/VKLoader.cpp
            ${GSP}/pcsx2/GS/Renderers/Vulkan/VKShaderCache.cpp
            ${GSP}/pcsx2/GS/Renderers/Vulkan/VKStreamBuffer.cpp
            ${GSP}/pcsx2/GS/Renderers/Vulkan/VKSwapChain.cpp
            ${GSP}/pcsx2/GS/Renderers/Vulkan/vk_mem_alloc.cpp
            ${GSP}/common/AlignedMalloc.cpp
            ${GSP}/common/Assertions.cpp
            ${GSP}/common/Console.cpp
            ${GSP}/common/DynamicLibrary.cpp
            ${GSP}/common/Error.cpp
            ${GSP}/common/FileSystem.cpp
            ${GSP}/common/HostSys.cpp
            ${GSP}/common/MD5Digest.cpp
            ${GSP}/common/ReadbackSpinManager.cpp
            ${GSP}/common/Semaphore.cpp
            ${GSP}/common/SettingsWrapper.cpp
            ${GSP}/common/SmallString.cpp
            ${GSP}/common/StringUtil.cpp
            ${GSP}/common/TextureDecompress.cpp
            ${GSP}/common/Timer.cpp
            ${GSP}/common/WindowInfo.cpp
            ${GSP}/common/Linux/LnxThreads.cpp
            ${GSP}/3rdparty/fmt/src/format.cc
            ${GSP_SHIM}/shim.cpp
            ${GSP_SHIM}/wire.cpp
            ${GSP_SHIM}/game_list.cpp
            ${GSP_SHIM}/panel.cpp
        )
        set(GSP_SHADERS
            shaders/common/ffx_a.h shaders/common/ffx_cas.h
            shaders/vulkan/cas.glsl shaders/vulkan/convert.glsl shaders/vulkan/imgui.glsl
            shaders/vulkan/interlace.glsl shaders/vulkan/merge.glsl shaders/vulkan/present.glsl
            shaders/vulkan/shadeboost.glsl shaders/vulkan/tfx.glsl
        )
        set(GSP_SHADER_CPP "${CMAKE_CURRENT_BINARY_DIR}/ps2_pcsx2_gs_shaders.cpp")
        set(GSP_SHADER_PATHS ${GSP_SHADERS})
        list(TRANSFORM GSP_SHADER_PATHS PREPEND "${GSP}/bin/resources/")
        string(REPLACE ";" "," GSP_SHADER_LIST "${GSP_SHADERS}")
        add_custom_command(OUTPUT "${GSP_SHADER_CPP}"
            COMMAND ${CMAKE_COMMAND} -DROOT=${GSP}/bin/resources -DFILES=${GSP_SHADER_LIST} -DOUT=${GSP_SHADER_CPP} -P ${PS2_SDK}/cmake/pcsx2-gs-shaders.cmake
            DEPENDS ${GSP_SHADER_PATHS} ${PS2_SDK}/cmake/pcsx2-gs-shaders.cmake VERBATIM)

        add_library(ps2pcsx2gs STATIC ${GSP_SOURCES} "${GSP_SHADER_CPP}")
        target_include_directories(ps2pcsx2gs PRIVATE
            ${GSP_SHIM}/include ${GSP} ${GSP}/pcsx2 ${GSP}/3rdparty/include
            ${GSP}/3rdparty/fmt/include ${GSP}/3rdparty/fast_float/include
            ${GSP}/3rdparty/vulkan/include ${GSP}/shaderc/include
            ${PS2_SDK}/runtime/src ${PS2_SDK}/runtime/include
        )
        target_compile_definitions(ps2pcsx2gs PRIVATE
            PCSX2_GS_LIBRARY
            __POSIX__
            ENABLE_VULKAN
        )
        target_compile_options(ps2pcsx2gs PRIVATE
            -O3 -fno-exceptions -fno-strict-aliasing -ffp-contract=fast -fomit-frame-pointer -ffunction-sections -fdata-sections -w
            -include "${GSP}/pcsx2/PrecompiledHeader.h"
        )
        target_link_libraries(ps2pcsx2gs PRIVATE glslang glslang-default-resource-limits SPIRV log dl)
        apply_shc_pgo(ps2pcsx2gs sh3)

        # --- Reusable Native Vulkan 1.1 PS2 GS SDK (0% PCSX2, 0% glslang, precompiled SPIR-V) ---
        add_library(ps2vknativegs STATIC
            ${PS2_SDK}/runtime/src/gs/vk_native/vk_gs_vram.cpp
            ${PS2_SDK}/runtime/src/gs/vk_native/vk_gs_gif.cpp
            ${PS2_SDK}/runtime/src/gs/vk_native/vk_gs_backend.cpp
        )
        target_include_directories(ps2vknativegs PRIVATE
            ${PS2_SDK}/runtime/include
            ${PS2_SDK}/runtime/src
        )
        target_compile_options(ps2vknativegs PRIVATE -O3 -ffp-contract=fast -fomit-frame-pointer -ffunction-sections -fdata-sections)
        target_link_libraries(ps2vknativegs PRIVATE ps2runtime dl)
        apply_shc_pgo(ps2vknativegs sh3)

        # --- Statically recompiled SH3 MIPS R5900 + VU1 + IOP AOT code ---
        file(GLOB PS2_SH3_VU_UNITS "${REPO}/generated/sh3_vu/*.cpp")
        file(GLOB PS2_SH3_IOP_UNITS "${REPO}/generated/sh3_iop/*.cpp")
        add_library(ps2game_sh3 STATIC ${PS2_SH3_UNITS} ${PS2_SH3_VU_UNITS} ${PS2_SH3_IOP_UNITS})
        target_include_directories(ps2game_sh3 PRIVATE "${PS2_GENERATED_SH3}" "${REPO}/generated/sh3_vu" "${REPO}/generated/sh3_iop")
        target_link_libraries(ps2game_sh3 PUBLIC ps2runtime)
        target_compile_options(ps2game_sh3 PRIVATE -O3 -fomit-frame-pointer -ffunction-sections -fdata-sections -w -Wno-unused-label -Wno-unused-variable)
        apply_shc_pgo(ps2game_sh3 sh3)

        # --- Final Android shared library libsh3recomp.so (:sh3 process) ---
        add_library(sh3recomp SHARED ${REPO}/engine/games/sh3/sh3_android.cpp)
        target_include_directories(sh3recomp PRIVATE ${PS2_SDK}/runtime/include ${PS2_SDK}/runtime/src)
        target_compile_definitions(sh3recomp PRIVATE PS2_GS_PCSX2=1 PS2_GS_VK_NATIVE=1)
        if(PS2_SH3_VU_UNITS)
            target_compile_definitions(sh3recomp PRIVATE PS2_HAS_SH3_VU=1)
        endif()
        if(PS2_SH3_IOP_UNITS)
            target_compile_definitions(sh3recomp PRIVATE PS2_HAS_SH3_IOP=1)
        endif()
        target_compile_options(sh3recomp PRIVATE -O3 -fomit-frame-pointer -ffunction-sections -fdata-sections -w)
        target_link_libraries(sh3recomp PRIVATE
            ps2game_sh3
            ps2runtime
            ps2pcsx2gs
            ps2vknativegs
            SDL3::SDL3
            glslang
            glslang-default-resource-limits
            SPIRV
            android
            log
            dl
        )
        target_link_options(sh3recomp PRIVATE -Wl,--gc-sections -Wl,-z,max-page-size=16384)
        apply_shc_pgo(sh3recomp sh3)
    endif()
endif()
