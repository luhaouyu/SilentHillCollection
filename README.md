<div align="center">

# 🌫️ Silent Hill Collection — Native Android Port (ARM64 · Vulkan)

**100% Native AOT Static Recompilation of Silent Hill 2, Silent Hill 3 & Silent Hill 4 for Android ARM64**

[![Platform](https://img.shields.io/badge/Platform-Android%2010%2B%20(ARM64--v8a)-3DDC84?logo=android&logoColor=white)](https://github.com/luhaouyu/SilentHillCollection/releases)
[![Graphics](https://img.shields.io/badge/Graphics-Vulkan%201.1%2B-AC162C?logo=vulkan&logoColor=white)](#architecture--tools)
[![License](https://img.shields.io/badge/License-GPL--3.0-blue.svg)](LICENSE)
[![Release](https://img.shields.io/github/v/release/luhaouyu/SilentHillCollection?include_prereleases&label=Latest%20APK&color=crimson)](https://github.com/luhaouyu/SilentHillCollection/releases)
[![Downloads](https://img.shields.io/github/downloads/luhaouyu/SilentHillCollection/total?label=Downloads&color=orange)](https://github.com/luhaouyu/SilentHillCollection/releases)

<br/>

<img src="docs/screenshots/launcher.png" alt="Silent Hill Collection Android Launcher" width="100%" />

*Animated 3-Game Collection Launcher with mirror floor reflections, drifting gamepad backdrop, and instant ISO status detection.*

</div>

---

> **⚠️ Legal Disclaimer:** This project contains **zero copyrighted game assets, BIOS files, or ISO images**. You must supply your own legally dumped Original Xbox / PlayStation 2 disc images. *Silent Hill* is a registered trademark of Konami Digital Entertainment.

---

## 🎮 Included Playable Games

Every title runs as a **100% Ahead-Of-Time (AOT) statically recompiled native ARM64 shared library** inside its own isolated Android process — **no CPU emulation, no dynarec, no BIOS required**.

| Game | Original Platform | Native Engine / Process | Status | Highlights |
| :--- | :--- | :--- | :---: | :--- |
| **Silent Hill 2: Restless Dreams** *(USA)* | Original Xbox (`XDK 3925`) | `libsh2recomp.so` (`:sh2`) | ✅ **Playable** | Free OTS TPP Camera + 5-Layer Wall Collision, Custom FOV, 30/60/90 FPS, Native NV2A→Vulkan |
| **Silent Hill 3** *(USA `SLUS-20622`)* | PlayStation 2 (`MIPS R5900`) | `libsh3recomp.so` (`:sh3`) | 🧪 **Early Playable** | 142 AOT ARM64 MIPS Units + Modular `pcsx2-gs` Hardware Vulkan + SPU2 48 kHz Audio |
| **Silent Hill 4: The Room** *(USA)* | Original Xbox (`XDK 5849`) | `libsh4recomp.so` (`:sh4`) | ✅ **Playable** | Authentic Room 302 First-Person + 3rd-Person Otherworld, 30/60/90 FPS, Native NV2A→Vulkan + XMV FMV |

---

## 📸 Screenshots

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/sh2_tpp.png" alt="Silent Hill 2 OTS TPP Camera 60 FPS" /><br/>
      <sub><b>Silent Hill 2: Restless Dreams</b> — Free OTS TPP Camera locked at 60 FPS on Mali-G57</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/sh3_title.png" alt="Silent Hill 3 PS2 Native Recomp 62 FPS" /><br/>
      <sub><b>Silent Hill 3 (PS2 Native Recomp)</b> — Running at 60+ FPS via ARM64 AOT + Vulkan GS</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/sh4_room302.png" alt="Silent Hill 4 Room 302 60 FPS" /><br/>
      <sub><b>Silent Hill 4: The Room</b> — Room 302 locked at 60 FPS on UNISOC T7250 / Mali-G57</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/launcher_custom_bg.png" alt="Custom Background Launcher" /><br/>
      <sub><b>Custom Launcher Background</b> — Pick any Image (JPG/PNG/WEBP) or Looping Video (MP4)</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/sh4_cutscene.png" alt="Silent Hill 4 Cutscene" /><br/>
      <sub><b>Widescreen Cutscenes & Minimalist Touch Pad</b> — Custom hand-drawn survival horror icons</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/launcher.png" alt="3-Game Carousel Launcher" /><br/>
      <sub><b>3-Game Collection Carousel</b> — Mirror reflections, swipe & physical gamepad navigation</sub>
    </td>
  </tr>
</table>

---

## ✨ Full Feature List

### 🎬 Collection Launcher
- **3D Perspective Game Carousel** with real-time **mirror floor reflections & contact shadows** beneath each poster.
- **Custom Background Picker (`BG`)**: Use any gallery **Image (`JPG`/`PNG`/`WEBP`)** or **looping muted Video (`MP4`)** as your launcher backdrop, or auto-load `/storage/emulated/0/SilentHillCollection/background.{jpg,png,webp}`.
- **100% Isolated Multi-Process Architecture (`:sh2`, `:sh3`, `:sh4`)**:
  - Launcher uses 0 MB of native game engine RAM.
  - Exiting a game cleanly destroys its process and reclaims 100% of memory before launching another title.
- **Auto ISO Discovery & Backward Compatibility**:
  - Scans `/storage/emulated/0/SilentHillCollection/` automatically.
  - Preserves existing **Silent Hill 2** saves & ISOs in `/storage/emulated/0/SilentHill2/` without moving anything.

### 🎥 Graphics & Camera
- **Native Android Vulkan 1.1 / 1.3 Backend** (Adreno & Mali TBDR optimized):
  - **Xbox NV2A → Vulkan (`vk_backend.cpp`)**: Pre-pass texture upload command buffer (zero mid-pass TBDR stalls), triple-buffered GPU queue, 24 MB staging ring, persistent pipeline cache, YUY2/UYVY FMV hardware blitting.
  - **PS2 GS → Vulkan (`pcsx2-gs`)**: Modular hardware Vulkan GS renderer with in-process `glslang` SPIR-V compilation, ARM64 NEON SIMD, `VK_EXT_rasterization_order_attachment_access` support, and Mailbox presentation.
- **Free Over-The-Shoulder (OTS) TPP Camera *(Silent Hill 2)***:
  - Toggle between **Free OTS TPP** (default) and **Classic Fixed Camera** live in Settings.
  - Native wall collision prevents wall-clipping in tight hallways; right-side touch drag / Right Stick orbits smoothly; L2 re-centers.
  - Adjustable **Custom FOV Slider**.
- **Display & Performance Controls**:
  - **Aspect Ratio**: `4:3` · `16:9 Widescreen` · `Fill` (edge-to-edge display cutout support on Android 10–16).
  - **Frame Rate Targets**: `30 FPS` · `60 FPS` · `90 FPS` + VSync toggle.
  - **Internal Resolution Scaling**: `75%` · `100% (Native)` · `150%` · `200%` + Anisotropic Filtering (`1x–16x`) + FXAA.

### 🎮 Controls, Audio & Diagnostics
- **Minimalist Hand-Drawn Touch Overlay (`LiquidGlassPadView`)**:
  - Custom survival horror icons (`Action`, `Run`, `Flashlight`, `Map`, `L1/L2/R1/R2`, D-Pad, Analog Stick).
  - Full **Interactive Layout Editor**: drag, resize, adjust opacity (`< >` fine controls), or reset anytime.
- **Full Physical Gamepad Support (Bluetooth & USB)**:
  - Works seamlessly across the Launcher and all 3 games via SDL3 Gamepad API.
- **Native Low-Latency Audio**:
  - **SH2 / SH4**: Custom Xbox DirectSound (`DSound`) HLE + 3D spatial rolloff + Criware ADX / XMV streaming.
  - **SH3**: Native PS2 SPU2 48 kHz Stereo S16 playback via SDL3 AudioStream.
- **In-Game Console Overlay Menu & Live Log Viewer**:
  - Real-time FPS / frame-time HUD, live settings changes without restart, log filter & export (`silenthill2.log`, `silenthill3.log`, `silenthill4.log`).

---

## 🛠️ Architecture & Tools

This project combines two native static-recompilation toolchains into a unified Android Gradle/CMake build:

| Component | Technology / Tool | Role |
| :--- | :--- | :--- |
| **Xbox x86 Recompiler** | `xbe_recomp` (`C++20`) | AOT translates Xbox x86 `default.xbe` (SH2 XDK 3925 & SH4 XDK 5849) → C++ → ARM64 machine code |
| **PS2 MIPS Recompiler** | `eerecomp` (`exoteric33/ps2-native-recomp`) | AOT translates PS2 MIPS R5900 `SLUS_206.22` (SH3) → 142 C++ units → ARM64 machine code |
| **Xbox GPU Backend** | Custom `vk_backend` (`Vulkan 1.1+`) | Translates Xbox NV2A fixed-function + vertex/pixel shaders (HLSL → SPIR-V via `glslang`) to Vulkan |
| **PS2 GPU Backend** | Modular `pcsx2-gs` (`Vulkan 1.1+` · NEON) | Hardware PS2 GS Vulkan renderer with in-process `glslang` GLSL → SPIR-V & `ASharedMemory` VRAM wrap |
| **Shader Compiler** | `KhronosGroup/glslang` (in-process) | Runtime HLSL & GLSL → SPIR-V compilation on Android (no external `libshaderc` needed) |
| **Window / Input / Audio** | `SDL3` (`release-3.4.16`) | Android `ANativeWindow` bridge, Bluetooth/USB Gamepad, 48 kHz low-latency audio |
| **Build & CI** | Android NDK r28 (`Clang 19`) · CMake 3.31 · Gradle 8.7 · `ccache` | Automated GitHub Actions release builds (`arm64-v8a`, 16 KB page-size aligned) |

---

## 📥 Setup & Installation

### Requirements
- **Android 10+** (`API 29+`) — **64-bit (`arm64-v8a`) ONLY** *(32-bit ARMv7 is not supported due to 64-bit CPU/GPU recompiler and virtual memory architecture)*
- **Vulkan 1.1+** capable GPU (Adreno 6xx/7xx, Mali-G57/G68/G77/G78/Immortalis, Xclipse)

### Steps
1. Download the latest APK from **[Releases](https://github.com/luhaouyu/SilentHillCollection/releases)** and install it.
2. Copy your legally dumped ISO image(s) into:
   ```text
   /storage/emulated/0/SilentHillCollection/
   ```
3. Launch **Silent Hill Collection**, grant **All files access** (or Storage permission on Android 10), swipe to your game, and tap **PLAY**.

### Supported Disc Images (USA)
| Game | Expected File / Executable | Verified SHA-1 |
| :--- | :--- | :--- |
| **Silent Hill 2: Restless Dreams** | Original Xbox ISO (`default.xbe`) | `d17c832b5a2ea08ec98360e2e5e16e012793caa2` |
| **Silent Hill 3** | PlayStation 2 ISO (`SLUS_206.22`) | `dbb94538294b21be38035c0ce6b78354bdfdf2a7` |
| **Silent Hill 4: The Room** | Original Xbox ISO (`default.xbe`) | `b1de953b8a85c99a60442ab9c3e0a5e60c8823f9` |

---

## 📊 Tested Performance

| Device / SoC | GPU | Recommended Settings | Performance |
| :--- | :--- | :--- | :--- |
| **TECNO KN3 (UNISOC T7250)** | Mali-G57 (Vulkan 1.3) | 100% Scale · 60 FPS · Aniso 2x | **SH2/SH4:** 50–60 FPS · **SH3:** 60 FPS (boot/menus, ~5 ms GPU) |
| **MediaTek Helio G99** | Mali-G57 MC2 | 100% Scale · 60 FPS · Aniso 2x | **55–60 FPS** |
| **Snapdragon 680 / 7xx / 8xx** | Adreno 6xx / 7xx | 100–200% Scale · 60/90 FPS · Aniso 4x–8x | **60–90 FPS** |

---

## 🏗️ Building from Source

1. Place your legally extracted game executables in:
   - `assets/sh2/default.xbe`
   - `assets/sh3/SLUS_206.22`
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
- **[exoteric33/ps2-native-recomp](https://github.com/exoteric33/ps2-native-recomp)** — MIPS R5900 static recompiler (`eerecomp`) & PS2 runtime foundation for Silent Hill 3.
- **[PCSX2 Team](https://github.com/PCSX2/pcsx2)** — Modular `pcsx2-gs` Hardware Vulkan GS renderer.
- **SDL3** & **KhronosGroup/glslang** — Cross-platform Android windowing, input, audio, and SPIR-V compilation.

---

## 📄 License

This project is licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see the [LICENSE](LICENSE) file for full details.
