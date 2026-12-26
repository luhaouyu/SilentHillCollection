package com.shcollection.port;

/**
 * Isolated native process (:sh3) hosting libsh3recomp.so (Silent Hill 3, PS2 SLUS-20622).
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
        return "sh3recomp";
    }
}
