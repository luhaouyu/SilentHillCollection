package com.shcollection.port;

/**
 * Isolated native process (:sh3) hosting libsh3pcrecomp.so (Silent Hill 3 PC Native x86->ARM64 Vulkan).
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
        return "sh3pcrecomp";
    }
}
