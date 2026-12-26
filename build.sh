#!/usr/bin/env bash
# Full build script for Silent Hill Collection Android APK (SH2 + SH4 native ARM64 Vulkan engines)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"

SH2_ISO_DEFAULT="/storage/emulated/0/SilentHill2/Silent Hill 2 - Restless Dreams.iso"
SH4_ISO_DEFAULT="/storage/emulated/0/SilentHillCColletion/Silent Hill 4 - The Room.iso"

mkdir -p assets/sh2 assets/sh4

if [ ! -f assets/sh2/default.xbe ]; then
    ISO="${1:-$SH2_ISO_DEFAULT}"
    if [ ! -f "$ISO" ]; then
        echo "ERROR: Missing assets/sh2/default.xbe (or pass SH2 ISO as arg 1)"
        exit 1
    fi
    python3 tools/xiso_extract.py "$ISO" default.xbe assets/sh2/default.xbe
fi

if [ ! -f assets/sh4/default.xbe ]; then
    ISO="${2:-$SH4_ISO_DEFAULT}"
    if [ ! -f "$ISO" ]; then
        echo "ERROR: Missing assets/sh4/default.xbe (or pass SH4 ISO as arg 2)"
        exit 1
    fi
    python3 tools/xiso_extract.py "$ISO" default.xbe assets/sh4/default.xbe
fi

# Build xbe_recomp if not already compiled
TOOLS_BUILD="$ROOT/out/build/linux-tools"
if [ ! -x "$TOOLS_BUILD/xbe_recomp" ]; then
    cmake -S tools -B "$TOOLS_BUILD" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$TOOLS_BUILD" --target xbe_recomp -j"$(nproc)"
fi

if [ ! -f generated/sh2/x86_func_mapping.cpp ]; then
    echo "=== Recompiling Silent Hill 2: Restless Dreams (XDK 3925) ==="
    "$TOOLS_BUILD/xbe_recomp" config/silenthill2.toml --xdk sdk/xdk
fi

if [ ! -f generated/sh4/x86_func_mapping.cpp ]; then
    echo "=== Recompiling Silent Hill 4: The Room (XDK 5849) ==="
    "$TOOLS_BUILD/xbe_recomp" config/silenthill4.toml --xdk sdk/xdk
fi

if [ -f assets/sh3_pc/sh3.exe ] && [ ! -f generated/sh3_pc/x86_func_mapping.cpp ]; then
    echo "=== Recompiling Silent Hill 3 (PC PE32 sh3.exe) x86 -> C++ ==="
    "$TOOLS_BUILD/xbe_recomp" config/silenthill3_pc.toml
fi

# Recompile Silent Hill 3 (PS2 SLUS-20622) via ps2-native-recomp eerecomp if ELF is present
if [ -f assets/sh3/SLUS_206.22 ]; then
    mkdir -p "$TOOLS_BUILD" generated/sh3
    if [ ! -x "$TOOLS_BUILD/eerecomp" ]; then
        echo "=== Building host PS2 eerecomp tool ==="
        CXX_HOST="${CXX:-clang++}"
        command -v "$CXX_HOST" >/dev/null 2>&1 || CXX_HOST="g++"
        "$CXX_HOST" -std=c++20 -O2 -Isdk_ps2/runtime/include \
            sdk_ps2/recomp/main.cpp \
            sdk_ps2/recomp/r5900.cpp \
            sdk_ps2/recomp/elf.cpp \
            sdk_ps2/recomp/analysis.cpp \
            sdk_ps2/recomp/codegen.cpp \
            sdk_ps2/recomp/eerecomp_gen.cpp \
            sdk_ps2/recomp/snr2.cpp \
            -o "$TOOLS_BUILD/eerecomp"
    fi
    if [ -z "$(ls -A generated/sh3/*.cpp 2>/dev/null || true)" ]; then
        EE_ARGS=(assets/sh3/SLUS_206.22 --out generated/sh3 --stats)
        if [ -d assets/sh3/overlays ] && [ -n "$(ls -A assets/sh3/overlays/*.bin 2>/dev/null || true)" ]; then
            EE_ARGS+=(--overlays assets/sh3/overlays)
        fi
        if [ -f assets/sh3/overlay_entries.txt ]; then
            EE_ARGS+=(--entries assets/sh3/overlay_entries.txt)
        fi
        echo "=== Recompiling Silent Hill 3 (PS2 SLUS-20622 + chapter overlays) MIPS R5900 -> C++ ==="
        "$TOOLS_BUILD/eerecomp" "${EE_ARGS[@]}"
    fi
    mkdir -p generated/sh3_vu
    if [ ! -x "$TOOLS_BUILD/vurecomp" ]; then
        echo "=== Building host PS2 vurecomp tool ==="
        CXX_HOST="${CXX:-clang++}"
        command -v "$CXX_HOST" >/dev/null 2>&1 || CXX_HOST="g++"
        "$CXX_HOST" -std=c++20 -O2 -Isdk_ps2/runtime/include \
            sdk_ps2/recomp/vurecomp.cpp \
            sdk_ps2/recomp/vurecomp_gen.cpp \
            -o "$TOOLS_BUILD/vurecomp"
    fi
    if [ -z "$(ls -A generated/sh3_vu/*.cpp 2>/dev/null || true)" ]; then
        VU_SRC="-"
        if [ -d assets/sh3/vu_dump ] && [ -n "$(ls -A assets/sh3/vu_dump/*.bin 2>/dev/null || true)" ]; then
            VU_SRC="assets/sh3/vu_dump"
        fi
        echo "=== Extracting & AOT-recompiling Silent Hill 3 VU1 microprograms ($VU_SRC) ==="
        "$TOOLS_BUILD/vurecomp" "$VU_SRC" generated/sh3_vu --elf assets/sh3/SLUS_206.22
    fi
    if [ -f assets/sh3/iop_blocks.bin ]; then
        mkdir -p generated/sh3_iop
        if [ ! -x "$TOOLS_BUILD/ioprecomp" ]; then
            echo "=== Building host PS2 ioprecomp tool ==="
            CXX_HOST="${CXX:-clang++}"
            command -v "$CXX_HOST" >/dev/null 2>&1 || CXX_HOST="g++"
            "$CXX_HOST" -std=c++20 -O2 -Isdk_ps2/runtime/include \
                sdk_ps2/recomp/ioprecomp.cpp \
                -o "$TOOLS_BUILD/ioprecomp"
        fi
        if [ -z "$(ls -A generated/sh3_iop/*.cpp 2>/dev/null || true)" ]; then
            echo "=== AOT-recompiling Silent Hill 3 IOP MIPS R3000A audio blocks -> C++ ==="
            "$TOOLS_BUILD/ioprecomp" assets/sh3/iop_blocks.bin generated/sh3_iop
        fi
    fi
fi

# Ensure SDL3 sources exist BEFORE Gradle configures sourceSets
if [ ! -f "$ROOT/third_party/SDL/CMakeLists.txt" ]; then
    mkdir -p "$ROOT/third_party"
    git clone --depth 1 --branch release-3.4.16 https://github.com/libsdl-org/SDL.git "$ROOT/third_party/SDL"
fi

./gradlew :android:assembleRelease ${GRADLE_ARGS:-}
echo "APK ready: android/build/outputs/apk/release/android-release.apk"
