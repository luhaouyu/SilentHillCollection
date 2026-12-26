package com.shcollection.port;

/**
 * Isolated native process (:sh3) hosting Silent Hill 3.
 * Automatically boots native PC x86->ARM64 Vulkan engine (libsh3pcrecomp.so) when sh3.exe is present,
 * with fallback to PS2 engine (libsh3recomp.so).
 */
public final class Sh3GameActivity extends GameActivity {
    @Override
    protected String getGameId() {
        return ProjectStorage.GAME_SH3;
    }

    @Override
    protected String getGameDisplayName() {
        return "Silent Hill 3";
    }

    @Override
    protected String getNativeLibName() {
        if (ProjectStorage.findSh3PcExe(this) != null) {
            return "sh3pcrecomp";
        }
        return "sh3recomp";
    }
}
