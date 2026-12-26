<div align="center">

# 🌫️ Silent Hill Collection — Native Android Port (ARM64 · Vulkan)

**100% Native AOT x86 → ARM64 Static Recompilation of Silent Hill 2 (Xbox), Silent Hill 3 (PC) & Silent Hill 4 (Xbox) for Android Vulkan**

[![Platform](https://img.shields.io/badge/Platform-Android%2010%2B%20(ARM64--v8a)-3DDC84?logo=android&logoColor=white)](https://github.com/luhaouyu/SilentHillCollection/releases)
[![Graphics](https://img.shields.io/badge/Graphics-Vulkan%201.1%2B-AC162C?logo=vulkan&logoColor=white)](#architecture--tools)
[![PGO](https://img.shields.io/badge/Optimized-Clang%20PGO%20%2B%20ThinLTO-7C3AED?logo=llvm&logoColor=white)](#architecture--tools)
[![License](https://img.shields.io/badge/License-GPL--3.0-blue.svg)](LICENSE)
[![Release](https://img.shields.io/github/v/release/luhaouyu/SilentHillCollection?include_prereleases&label=Latest%20APK&color=crimson)](https://github.com/luhaouyu/SilentHillCollection/releases)
[![Downloads](https://img.shields.io/github/downloads/luhaouyu/SilentHillCollection/total?label=Downloads&color=orange)](https://github.com/luhaouyu/SilentHillCollection/releases)

<br/>

<img src="docs/screenshots/launcher.png" alt="Silent Hill Collection Android Launcher" width="100%" />

*Dual-Mode 3-Game Collection Launcher (3D Mirror Carousel & Vertical List) with custom video/image backdrops, frosted-glass sheets, and instant game discovery.*

</div>

---

> **⚠️ Legal Disclaimer:** This project contains **zero copyrighted game assets, BIOS files, ISOs, or game data**. You must supply your own legally owned Original Xbox disc images (SH2 & SH4) and Windows PC game files (SH3). *Silent Hill* is a registered trademark of Konami Digital Entertainment.

---

## 🎮 Included Games — One Unified x86 → ARM64 Vulkan Architecture

Every title runs as a **100% Ahead-Of-Time (AOT) statically recompiled native ARM64 shared library** built by our **own unified x86 recompiler (`xbe_recomp`) + unified Vulkan 1.1+ renderer (`vk_backend.cpp`)** inside its own isolated Android process — **no emulator, no JIT/dynarec, no BIOS, no third-party emulation core**.

| Game | Source Edition | Native Engine / Process | Status | Highlights |
| :--- | :--- | :--- | :---: | :--- |
| **Silent Hill 2: Restless Dreams** *(USA)* | Original Xbox (`XDK 3925`) | `libsh2recomp.so` (`:sh2`) | ✅ **Playable (60 FPS)** | Free OTS TPP Camera + Wall Collision, Custom FOV, Voiced Subtitle 30 FPS Sync, Clang PGO |
| **Silent Hill 3** *(EN)* | Windows PC (`PE32 sh3.exe`) | `libsh3pcrecomp.so` (`:sh3`) | 🧪 **Early Native Build** | Static x86→ARM64 Recomp (17,735 funcs) + Native Win32/D3D8 (`vs_1_1`/`ps_1_1–1_4`)/DSound8/DInput8 → Vulkan |
| **Silent Hill 4: The Room** *(USA)* | Original Xbox (`XDK 5849`) | `libsh4recomp.so` (`:sh4`) | ✅ **Playable (60 FPS)** | Room 302 First-Person Look + Otherworld, Wide Frustum Culling Fix, Hor+ Fill Screen, XMV FMV, Clang PGO |

---

## 📸 Screenshots

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/sh2_tpp.png" alt="Silent Hill 2 OTS TPP Camera 60 FPS" /><br/>
      <sub><b>Silent Hill 2: Restless Dreams</b> — Free OTS TPP Camera locked at 60 FPS on Mali-G57</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/sh4_room302.png" alt="Silent Hill 4 Room 302 60 FPS" /><br/>
      <sub><b>Silent Hill 4: The Room</b> — Room 302 locked at 60 FPS on UNISOC T7250 / Mali-G57</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/sh4_cutscene.png" alt="Silent Hill 4 Cutscene" /><br/>
      <sub><b>Widescreen Cutscenes & Weathered Touch Pad</b> — Realistic moss & dried-blood steel buttons</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/launcher_custom_bg.png" alt="Custom Background Launcher" /><br/>
      <sub><b>Custom Launcher Background</b> — Pick any Image (JPG/PNG/WEBP) or Looping Video (MP4)</sub>
    </td>
  </tr>
</table>

---

## ✨ Full Feature List

### 🎬 Dual-Mode Collection Launcher
- **Two Switchable Layouts**: Classic **3D Perspective Carousel** with mirror floor reflections, or **Vertical Banner Mode** (hero artwork on the left + vertical game list on the right).
- **Custom Background Picker (`BG`)**: Use any gallery **Image (`JPG`/`PNG`/`WEBP`)** or **looping muted Video (`MP4`)**, or auto-load `/storage/emulated/0/SilentHillCollection/background.{jpg,png,webp}`.
- **Frosted-Glass Action Sheets**: Clean visual modals for background picker, storage paths, and collection info.
- **100% Isolated Multi-Process Architecture (`:sh2`, `:sh3`, `:sh4`)**:
  - Launcher uses 0 MB of native engine RAM.
  - Exiting a game cleanly terminates its isolated process and reclaims 100% of memory.
- **Zero-Friction Auto Discovery**:
  - Auto-scans `/storage/emulated/0/SilentHillCollection/` (and `/sh3_pc/` for Silent Hill 3 PC).
  - Preserves existing **Silent Hill 2** saves & ISOs in `/storage/emulated/0/SilentHill2/`.

### 🎥 Unified Vulkan 1.1+ Graphics & Camera
- **Single Shared Native Vulkan Renderer (`vk_backend.cpp`)** powering all 3 games (Adreno & Mali TBDR optimized):
  - Pre-pass texture upload command buffer (zero mid-pass TBDR stalls), triple-buffered threaded GPU queue, 24 MB staging ring, persistent SPIR-V & pipeline caches.
  - ARM64 NEON-accelerated YUY2/UYVY FMV decoding & hardware blitting.
  - Translates **Xbox NV2A** vertex/pixel combiners AND **PC Direct3D 8 (`vs_1_1`, `ps_1_1`–`ps_1_4`)** bytecode natively into HLSL → SPIR-V via in-process `glslang`.
  - **Clang Profile-Guided Optimization (PGO) + ThinLTO** trained on real Android device profiles.
- **Free Over-The-Shoulder (OTS) TPP Camera *(Silent Hill 2)***:
  - Toggle between **Free OTS TPP** and **Classic Fixed Camera** live in Settings.
  - Native wall collision prevents clipping in tight corridors; right-side touch drag / Right Stick orbits smoothly; L2 re-centers.
  - Adjustable **Custom FOV Slider**.
- **Display & Performance Controls**:
  - **Aspect Ratio**: `4:3` · `16:9 Widescreen` · `Fill` (true Hor+ widescreen with wide CPU frustum culling & edge-to-edge cutout support).
  - **Frame Rate Targets**: `30 FPS` · `60 FPS` · `90 FPS` (with hybrid sleep+spin pacing & automatic 30 FPS voiced-dialogue subtitle sync in SH2) + VSync toggle.
  - **Internal Resolution Scaling**: `75%` · `100% (Native)` · `150%` · `200%` + Anisotropic Filtering (`1x–16x`) + FXAA.

### 🎮 Controls, Audio & Diagnostics
- **Photorealistic Mobile Touch Controls (`LiquidGlassPadView`)**:
  - Custom weathered steel, moss & dried-blood frames with game-specific survival horror icons (`Action`, `Run`, `Light`/`Equip`, `Map`/`Cancel`, `L1/L2/R1/R2`, D-Pad, Analog Stick).
  - Full **Interactive Layout Editor**: drag, resize, adjust opacity, or reset anytime.
- **Full Physical Gamepad Support (Bluetooth & USB)**:
  - Works across the Launcher and all 3 games via SDL3 Gamepad API (mapped to Xbox XAPI for SH2/SH4 and DirectInput8 Keyboard+Gamepad for SH3 PC).
- **Native Low-Latency 48 kHz Audio**:
  - **SH2 / SH4**: Custom Xbox DirectSound HLE + 3D spatial rolloff + Criware ADX / XMV streaming via SDL3 AudioStream.
  - **SH3 PC**: Real-time 48 kHz stereo float DirectSound8 mixer via SDL3 AudioStream.
- **In-Game Console Overlay Menu & Live Log Viewer**:
  - Real-time FPS / frame-time HUD, live settings without restart, minimalist crimson progress-bar boot screen, and log viewer/exporter.

---

## 🛠️ Architecture & Tools

All three games share **one unified static-recompilation & Vulkan engine**:

| Component | Technology / Tool | Role |
| :--- | :--- | :--- |
| **Unified x86 Recompiler** | `xbe_recomp` (`C++20` + Zydis) | AOT translates both **Xbox XBE** (`default.xbe`) and **Windows PE32** (`sh3.exe`) x86 → C++ → ARM64 native code |
| **Xbox Runtime HLE** | `sdk/runtime/` (`XDK 3925` & `5849`) | Native Xbox kernel, XAPI, Direct3D 8 NV2A, DirectSound & XISO mounting for SH2 & SH4 |
| **Win32 / DX8 Bridge** | `engine/win32/` (`C++20`) | Native Win32 (`KERNEL32`, `USER32`, `WINMM`, `GDI32`, `ADVAPI32`, `OLE32`) + `Direct3D8`, `DirectSound8`, `DirectInput8` COM bridge for SH3 PC |
| **Unified GPU Backend** | `engine/video/vk_backend.cpp` (`Vulkan 1.1+`) | Single Vulkan renderer for NV2A & PC D3D8 fixed-function + SM1.1–1.4 shaders |
| **Shader Compiler** | `KhronosGroup/glslang` (in-process) | Runtime HLSL → SPIR-V compilation on Android with disk cache |
| **Window / Input / Audio** | `SDL3` (`release-3.4.16`) | Android `ANativeWindow`, Bluetooth/USB Gamepad, 48 kHz low-latency audio |
| **Build & CI** | Android NDK r28 (`Clang 19` + PGO + ThinLTO) · CMake 3.31 · Gradle 8.7 | Automated GitHub Actions release builds (`arm64-v8a`, 16 KB page-size aligned) |

---

## 📥 Setup & Installation

### Requirements
- **Android 10+** (`API 29+`) — **64-bit (`arm64-v8a`) ONLY**
- **Vulkan 1.1+** capable GPU (Adreno 6xx/7xx, Mali-G57/G68/G77/G78/Immortalis, Xclipse)

### Steps
1. Download the latest APK from **[Releases](https://github.com/luhaouyu/SilentHillCollection/releases)** and install it.
2. Place your legally owned game files:
   - **Silent Hill 2 & Silent Hill 4 (Original Xbox ISOs):**
     ```text
     /storage/emulated/0/SilentHillCollection/
     ├── Silent Hill 2 - Restless Dreams.iso
     └── Silent Hill 4 - The Room.iso
     ```
   - **Silent Hill 3 (Windows PC files — `sh3.exe` + `data/` folder):**
     ```text
     /storage/emulated/0/SilentHillCollection/sh3_pc/
     ├── sh3.exe
     └── data/
     ```
3. Launch **Silent Hill Collection**, grant **All files access**, pick your game, and tap **PLAY**.

### Verified Executables
| Game | Expected File | Verified SHA-1 |
| :--- | :--- | :--- |
| **Silent Hill 2: Restless Dreams** | Original Xbox ISO (`default.xbe`) | `d17c832b5a2ea08ec98360e2e5e16e012793caa2` |
| **Silent Hill 3** | Windows PC (`sh3_pc/sh3.exe` + `data/`) | `aa2aca6dba19bf510c9c2e92eefdc15e98266581` |
| **Silent Hill 4: The Room** | Original Xbox ISO (`default.xbe`) | `b1de953b8a85c99a60442ab9c3e0a5e60c8823f9` |

---

## 📊 Tested Performance

| Device / SoC | GPU | Recommended Settings | Performance |
| :--- | :--- | :--- | :--- |
| **TECNO KN3 (UNISOC T7250)** | Mali-G57 (Vulkan 1.3) | 100% Scale · 60 FPS · Aniso 2x · PGO | **SH2 / SH4:** Locked 60 FPS |
| **MediaTek Helio G99** | Mali-G57 MC2 | 100% Scale · 60 FPS · Aniso 2x | **55–60 FPS** |
| **Snapdragon 680 / 7xx / 8xx** | Adreno 6xx / 7xx | 100–200% Scale · 60/90 FPS · Aniso 4x–8x | **60–90 FPS** |

---

## 🏗️ Building from Source

1. Place your legally extracted game executables in:
   - `assets/sh2/default.xbe`
   - `assets/sh3_pc/sh3.exe`
   - `assets/sh4/default.xbe`
2. Ensure **Android SDK (`platform-34`)**, **NDK `28.2.13676358`**, **CMake `3.31.6`**, **JDK 17**, and a host C++20 compiler (`g++`/`clang++` + `ninja`) are installed.
3. Run:
   ```bash
   chmod +x build.sh gradlew
   ./build.sh
   ```
   The compiled APK will be generated at `android/build/outputs/apk/release/android-release.apk`.

---

## 🙏 Credits & Acknowledgments

- **Konami / Team Silent** — Original creators of *Silent Hill 2*, *Silent Hill 3*, and *Silent Hill 4: The Room*.
- **SDL3**, **KhronosGroup/glslang**, and **Zydis** — Cross-platform Android windowing, input, audio, SPIR-V compilation, and x86 decoding.

---

## 📄 License

This project is licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see the [LICENSE](LICENSE) file for full details.
