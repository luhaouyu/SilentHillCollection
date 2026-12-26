package com.shcollection.port;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import android.provider.Settings;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Multi-game storage manager for Silent Hill Collection.
 * Automatically discovers SH2 and SH4 Xbox ISOs across:
 *   - /storage/emulated/0/SilentHillCollection/ (and /sh2, /sh4 subfolders)
 *   - /storage/emulated/0/SilentHillCColletion/ (legacy user folder)
 *   - /storage/emulated/0/SilentHill2/ (preserves existing SH2 saves & ISO seamlessly)
 *   - /storage/emulated/0/SilentHill4/
 */
public final class ProjectStorage {
    public static final String GAME_SH2 = "sh2";
    public static final String GAME_SH3 = "sh3";
    public static final String GAME_SH4 = "sh4";

    public static final String COLLECTION_ROOT_DIR = "/storage/emulated/0/SilentHillCollection";
    public static final String LEGACY_COLLECTION_DIR = "/storage/emulated/0/SilentHillCColletion";
    public static final String LEGACY_SH2_DIR = "/storage/emulated/0/SilentHill2";
    public static final String LEGACY_SH4_DIR = "/storage/emulated/0/SilentHill4";

    public static final int REQ_STORAGE_PERM = 7701;

    private static final String PREFS = "shcollection_storage";
    private static volatile String activeGameId = GAME_SH2;

    private ProjectStorage() {}

    public static void setActiveGame(String gameId) {
        if (gameId != null && !gameId.isEmpty()) {
            activeGameId = gameId;
        }
    }

    public static String getActiveGame() {
        return activeGameId;
    }

    public static boolean hasAllFilesAccess(Context ctx) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return Environment.isExternalStorageManager();
        }
        if (ctx == null) return false;
        return ctx.checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED
                && ctx.checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    public static boolean hasAllFilesAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return Environment.isExternalStorageManager();
        }
        File root = new File(COLLECTION_ROOT_DIR);
        return root.exists() && root.canWrite();
    }

    public static void requestAllFilesAccess(Activity act) {
        if (act == null) return;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            if (!Environment.isExternalStorageManager()) {
                try {
                    Intent i = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                            Uri.parse("package:" + act.getPackageName()));
                    act.startActivity(i);
                } catch (Exception e) {
                    act.startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
                }
            }
        } else {
            act.requestPermissions(new String[] {
                    Manifest.permission.READ_EXTERNAL_STORAGE,
                    Manifest.permission.WRITE_EXTERNAL_STORAGE
            }, REQ_STORAGE_PERM);
        }
    }

    public static File collectionRootDir(Context ctx) {
        File primary = new File(COLLECTION_ROOT_DIR);
        if (hasAllFilesAccess(ctx)) {
            if (!primary.exists()) primary.mkdirs();
            if (primary.exists() && primary.canWrite()) return primary;
        }
        File fallback = ctx.getExternalFilesDir("SilentHillCollection");
        if (fallback == null) fallback = new File(ctx.getFilesDir(), "SilentHillCollection");
        if (!fallback.exists()) fallback.mkdirs();
        return fallback;
    }

    public static File projectDirForGame(Context ctx, String gameId) {
        if (hasAllFilesAccess(ctx)) {
            // Preserve existing Silent Hill 2 saves & configs in /storage/emulated/0/SilentHill2 if present
            if (GAME_SH2.equals(gameId)) {
                File legacySh2 = new File(LEGACY_SH2_DIR);
                if (legacySh2.exists() && legacySh2.isDirectory() && legacySh2.canWrite()) {
                    return legacySh2;
                }
            }
            File gameDir = new File(collectionRootDir(ctx), gameId);
            if (!gameDir.exists()) gameDir.mkdirs();
            if (gameDir.exists() && gameDir.canWrite()) return gameDir;
        }
        File fallback = ctx.getExternalFilesDir("SilentHillCollection_" + gameId);
        if (fallback == null) fallback = new File(ctx.getFilesDir(), "SilentHillCollection_" + gameId);
        if (!fallback.exists()) fallback.mkdirs();
        return fallback;
    }

    public static File projectDir(Context ctx) {
        return projectDirForGame(ctx, activeGameId);
    }

    public static void ensureSubfolders(Context ctx) {
        ensureSubfoldersForGame(ctx, activeGameId);
    }

    public static void ensureSubfoldersForGame(Context ctx, String gameId) {
        File base = projectDirForGame(ctx, gameId);
        new File(base, "logs").mkdirs();
        new File(base, "config").mkdirs();
        new File(base, "hdd").mkdirs();
    }

    public static void migrateLegacyFolder(Context ctx) {
        // Backward-compatible folder discovery requires no destructive migration.
    }

    public static File logFile(Context ctx) {
        String fname = GAME_SH4.equals(activeGameId) ? "silenthill4.log"
                : GAME_SH3.equals(activeGameId) ? "silenthill3.log" : "silenthill2.log";
        return new File(projectDir(ctx), fname);
    }

    public static File layoutFile(Context ctx) {
        return new File(new File(collectionRootDir(ctx), "config"), "layout.json");
    }

    private static int scoreIsoFilename(String lowerName, String gameId) {
        if (GAME_SH4.equals(gameId)) {
            if (lowerName.contains("room") || lowerName.contains("sh4")
                    || lowerName.contains("hill 4") || lowerName.contains("hill4")) return 10;
            return 0;
        }
        if (GAME_SH3.equals(gameId)) {
            if (lowerName.contains("sh3") || lowerName.contains("hill 3") || lowerName.contains("hill3")
                    || lowerName.contains("20622") || lowerName.contains("51434")) return 10;
            return 0;
        }
        if (GAME_SH2.equals(gameId)) {
            if (lowerName.contains("restless") || lowerName.contains("sh2")
                    || lowerName.contains("hill 2") || lowerName.contains("hill2")) return 10;
            if (lowerName.contains("silent") && !lowerName.contains("4") && !lowerName.contains("room")
                    && !lowerName.contains("3")) return 4;
            return 0;
        }
        return 0;
    }

    public static File findSh3PcExe(Context ctx) {
        if (!hasAllFilesAccess(ctx)) return null;
        File[] candidates = new File[] {
                new File(COLLECTION_ROOT_DIR, "sh3_pc/sh3.exe"),
                new File(COLLECTION_ROOT_DIR, "sh3_pc/SH3.exe"),
                new File(COLLECTION_ROOT_DIR, "sh3_pc/Silent Hill 3/sh3.exe"),
                new File(COLLECTION_ROOT_DIR, "Silent Hill 3/sh3.exe"),
                new File(COLLECTION_ROOT_DIR, "sh3/sh3.exe"),
                new File(COLLECTION_ROOT_DIR, "sh3.exe"),
        };
        for (File f : candidates) {
            if (f.isFile() && f.length() > 100_000L) return f;
        }
        return null;
    }

    public static File findIsoForGame(Context ctx, String gameId) {
        if (!hasAllFilesAccess(ctx)) return null;
        if (GAME_SH3.equals(gameId)) {
            File pcExe = findSh3PcExe(ctx);
            if (pcExe != null) return pcExe;
        }

        List<File> dirs = new ArrayList<>();
        dirs.add(projectDirForGame(ctx, gameId));
        dirs.add(new File(COLLECTION_ROOT_DIR));
        dirs.add(new File(COLLECTION_ROOT_DIR, gameId));
        dirs.add(new File(LEGACY_COLLECTION_DIR));
        if (GAME_SH2.equals(gameId)) {
            dirs.add(new File(LEGACY_SH2_DIR));
        } else if (GAME_SH4.equals(gameId)) {
            dirs.add(new File(LEGACY_SH4_DIR));
        }

        File best = null;
        int bestScore = 0;
        for (File dir : dirs) {
            if (dir == null || !dir.exists() || !dir.isDirectory()) continue;
            File[] files = dir.listFiles();
            if (files == null) continue;
            for (File f : files) {
                if (!f.isFile()) continue;
                String low = f.getName().toLowerCase(Locale.ROOT);
                if (!low.endsWith(".iso") && !low.endsWith(".xiso")) continue;
                int score = scoreIsoFilename(low, gameId);
                if (score > bestScore) {
                    bestScore = score;
                    best = f;
                }
            }
        }
        return best;
    }

    public static File findIsoInProjectFolder(Context ctx) {
        return findIsoForGame(ctx, activeGameId);
    }

    public static Uri savedCustomUri(Context ctx) {
        String s = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
                .getString("custom_iso_uri_" + activeGameId, null);
        return s == null ? null : Uri.parse(s);
    }

    public static void saveCustomUri(Context ctx, Uri uri) {
        try {
            ctx.getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException ignored) {
        }
        ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
                .putString("custom_iso_uri_" + activeGameId, uri.toString()).apply();
    }

    public static void clearCustomUri(Context ctx) {
        ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
                .remove("custom_iso_uri_" + activeGameId).apply();
    }

    public static boolean hasUsableIso(Context ctx) {
        if (findIsoInProjectFolder(ctx) != null) return true;
        Uri u = savedCustomUri(ctx);
        if (u == null) return false;
        try (ParcelFileDescriptor fd = ctx.getContentResolver().openFileDescriptor(u, "r")) {
            return fd != null;
        } catch (Exception e) {
            return false;
        }
    }

    public static String describeIsoForGame(Context ctx, String gameId) {
        File found = findIsoForGame(ctx, gameId);
        if (found != null) {
            if (found.getName().toLowerCase(Locale.ROOT).endsWith(".exe")) {
                return "PC Native (" + found.getName() + ")";
            }
            double gb = found.length() / (1024.0 * 1024.0 * 1024.0);
            return found.getName() + String.format(Locale.US, " (%.2f GB)", gb);
        }
        if (GAME_SH3.equals(gameId)) {
            return "Extract SH3 PC into " + COLLECTION_ROOT_DIR + "/sh3_pc/";
        }
        return "Place ISO in " + COLLECTION_ROOT_DIR + "/";
    }

    public static String describeActiveIso(Context ctx) {
        Uri u = savedCustomUri(ctx);
        if (u != null) {
            try (Cursor c = ctx.getContentResolver().query(u, null, null, null, null)) {
                if (c != null && c.moveToFirst()) {
                    int idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                    if (idx >= 0) return "Custom ISO: " + c.getString(idx);
                }
            } catch (Exception ignored) {
            }
        }
        return describeIsoForGame(ctx, activeGameId);
    }
}
