#!/usr/bin/env bash
# Full build script for Silent Hill Collection Android APK (SH2 Xbox + SH3 PC + SH4 Xbox native ARM64 Vulkan)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"

SH2_ISO_DEFAULT="/storage/emulated/0/SilentHill2/Silent Hill 2 - Restless Dreams.iso"
SH4_ISO_DEFAULT="/storage/emulated/0/SilentHillCColletion/Silent Hill 4 - The Room.iso"

mkdir -p assets/sh2 assets/sh3_pc assets/sh4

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

# Build unified x86 static recompiler (xbe_recomp: supports Xbox XBE + Windows PE32)
TOOLS_BUILD="$ROOT/out/build/linux-tools"
if [ ! -x "$TOOLS_BUILD/xbe_recomp" ]; then
    cmake -S tools -B "$TOOLS_BUILD" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$TOOLS_BUILD" --target xbe_recomp -j"$(nproc)"
fi

if [ ! -f generated/sh2/x86_func_mapping.cpp ]; then
    echo "=== Recompiling Silent Hill 2: Restless Dreams (Xbox XDK 3925) ==="
    "$TOOLS_BUILD/xbe_recomp" config/silenthill2.toml --xdk sdk/xdk
fi

if [ ! -f generated/sh4/x86_func_mapping.cpp ]; then
    echo "=== Recompiling Silent Hill 4: The Room (Xbox XDK 5849) ==="
    "$TOOLS_BUILD/xbe_recomp" config/silenthill4.toml --xdk sdk/xdk
fi

if [ -f assets/sh3_pc/sh3.exe ] && [ ! -f generated/sh3_pc/x86_func_mapping.cpp ]; then
    echo "=== Recompiling Silent Hill 3 (PC PE32 sh3.exe) x86 -> C++ ==="
    "$TOOLS_BUILD/xbe_recomp" config/silenthill3_pc.toml
fi

# Ensure SDL3 sources exist BEFORE Gradle configures sourceSets
if [ ! -f "$ROOT/third_party/SDL/CMakeLists.txt" ]; then
    mkdir -p "$ROOT/third_party"
    git clone --depth 1 --branch release-3.4.16 https://github.com/libsdl-org/SDL.git "$ROOT/third_party/SDL"
fi

./gradlew :android:assembleRelease ${GRADLE_ARGS:-}
echo "APK ready: android/build/outputs/apk/release/android-release.apk"
