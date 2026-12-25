package com.shcollection.port;

/**
 * Isolated native process (:sh2) hosting libsh2recomp.so (Silent Hill 2: Restless Dreams, XDK 3925).
 */
public final class Sh2GameActivity extends GameActivity {
    @Override
    protected String getGameId() {
        return ProjectStorage.GAME_SH2;
    }

    @Override
    protected String getGameDisplayName() {
        return "Silent Hill 2: Restless Dreams";
    }

    @Override
    protected String getNativeLibName() {
        return "sh2recomp";
    }
}
