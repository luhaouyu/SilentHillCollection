# Silent Hill Collection — Android Native Port (ARM64 · Vulkan)

Native ARM64 static recompilation collection bringing **Silent Hill 2: Restless Dreams** and **Silent Hill 4: The Room** (Original Xbox) together inside a single animated Android Launcher powered by **Vulkan 1.1+**.

> **Important:** This repository hosts official compiled APK releases and documentation only. You must supply your own legally obtained Original Xbox ISO images. No copyrighted game assets are included.

---

## Included Games

| Title | Engine / SDK | Status | Features |
| :--- | :--- | :--- | :--- |
| **Silent Hill 2: Restless Dreams** (USA) | Native ARM64 Recomp (`XDK 3925` · `:sh2`) | **Playable** | Free OTS TPP Camera + 5-Layer Wall Collision, Custom FOV, 30/60/90 FPS, Vulkan Pre-Pass Pipeline |
| **Silent Hill 4: The Room** (USA) | Native ARM64 Recomp (`XDK 5849` · `:sh4`) | **Playable** | Free OTS TPP Camera in Otherworld + Native Wall Collision (Room 302 stays authentic First-Person), Custom FOV, 30/60/90 FPS, Native XMV FMV |
| **Silent Hill 3** | PS2 / PC Architecture | **Coming Soon** | Launcher showcase slot ready for a future Collection update |

---

## Key Features

- **Custom Animated 3-Game Collection Launcher**:
  - 3D perspective carousel with **mirror floor reflections & contact shadows** beneath every game banner.
  - 60 FPS atmospheric canvas backdrop with crossfading key art, per-game mist tint, ash motes, and **randomly drifting minimalist gamepad button symbols**.
  - Full touch swipe, direct card tap, and physical controller navigation (D-Pad / LB / RB / A).
- **100% Isolated Per-Game Processes (`:sh2` & `:sh4`)**:
  - Launcher uses 0 MB of native engine memory.
  - Exiting back to the Launcher cleanly terminates the game process and reclaims 100% of RAM.
- **Free Over-The-Shoulder TPP Camera (SH2 & SH4)**:
  - Enabled by default (switchable back to Classic Fixed Camera anytime in Settings).
  - Native in-game wall-collision checks prevent clipping through hallway walls.
  - Right-side touch swipe & Right Stick orbit camera smoothly; L2 re-centers behind James/Henry.
  - In Silent Hill 4, Room 302 automatically stays authentic First-Person while Otherworld stages use Free OTS TPP.
- **Mobile Vulkan 1.1+ Optimizations (Adreno & Mali)**:
  - Pre-pass `upload_cb` texture uploads eliminate Mali/Adreno TBDR mid-pass stalls.
  - Triple-buffered GPU queue + 24 MB staging ring + async pipeline cache.
  - Xbox scratch partitions (`X:/Y:/Z:`) routed to fast native internal storage while saves stay safely on external storage.
- **Minimalist Touch Controls & Full Physical Gamepad Support**:
  - Clean white minimalist XYBA icon buttons, draggable/resizable Layout Editor, opacity slider, and Bluetooth/USB controller support.

---

## Setup & Installation

1. Download the latest APK from the **[Releases](https://github.com/luhaouyu/SilentHillCollection/releases)** page and install it on your **Android 10+ (ARM64 / Vulkan 1.1+)** device.
2. Place your legally dumped Original Xbox ISO files into:
   ```text
   /storage/emulated/0/SilentHillCollection/
   ```
   - **Backward Compatible:** Existing **Silent Hill 2** ISOs and saves in `/storage/emulated/0/SilentHill2/` are automatically detected and preserved without moving anything!
3. Open **Silent Hill Collection**, grant **All files access** when prompted, select your game, and tap **PLAY**.

### Expected ISO Images (USA Original Xbox)
- **Silent Hill 2: Restless Dreams (USA)** (`default.xbe` SHA-1: `d17c832b5a2ea08ec98360e2e5e16e012793caa2`)
- **Silent Hill 4: The Room (USA)** (`default.xbe` SHA-1: `b1de953b8a85c99a60442ab9c3e0a5e60c8823f9`)

---

## Performance Targets

| Device Class / SoC | GPU | Recommended Settings | Target FPS |
| :--- | :--- | :--- | :--- |
| **Unisoc T7250** / Entry Mali-G57 | Mali-G57 | 100% Scale · 60 FPS · Aniso 2x | **50–60 FPS** (environment-dependent) |
| **MediaTek Helio G99** | Mali-G57 MC2 | 100% Scale · 60 FPS · Aniso 2x | **55–60 FPS** |
| **Snapdragon 680 / 7xx / 8xx** | Adreno 6xx / 7xx | 100–150% Scale · 60/90 FPS · Aniso 4x–8x | **60–90 FPS** |

---

## Troubleshooting & Logs

- Diagnostic logs are saved automatically inside each game's folder (`logs/`), and can be viewed or exported directly from the in-game pause menu (**System → Logs**).
- If an ISO shows `NO ISO`, tap **ISO PATHS → Rescan** in the Launcher after checking that **All files access** is granted.
