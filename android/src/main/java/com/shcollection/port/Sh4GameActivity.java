package com.shcollection.port;

/**
 * Isolated native process (:sh4) hosting libsh4recomp.so (Silent Hill 4: The Room, XDK 5849).
 */
public final class Sh4GameActivity extends GameActivity {
    @Override
    protected String getGameId() {
        return ProjectStorage.GAME_SH4;
    }

    @Override
    protected String getGameDisplayName() {
        return "Silent Hill 4: The Room";
    }

    @Override
    protected String getNativeLibName() {
        return "sh4recomp";
    }
}
