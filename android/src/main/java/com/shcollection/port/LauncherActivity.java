package com.shcollection.port;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.SurfaceTexture;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.media.MediaPlayer;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.TextureView;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.animation.DecelerateInterpolator;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;

/**
 * Silent Hill Collection — Custom Animated 3-Game Showcase Launcher (SH2 · SH3 · SH4).
 * Runs in the lightweight main process (0 MB native engine RAM) and launches each game
 * in its own isolated Android process (:sh2 -> libsh2recomp.so, :sh4 -> libsh4recomp.so).
 */
public final class LauncherActivity extends Activity {

    private static final class GameEntry {
        final String id;
        final String numeral;
        final String title;
        final String subtitle;
        final String metaTag;
        final String posterAsset;
        final int accentColor;
        final int mistColor;
        final boolean playable;
        final Class<? extends Activity> activityClass;
        Bitmap posterBitmap;

        GameEntry(String id, String numeral, String title, String subtitle, String metaTag,
                  String posterAsset, int accentColor, int mistColor, boolean playable,
                  Class<? extends Activity> activityClass) {
            this.id = id;
            this.numeral = numeral;
            this.title = title;
            this.subtitle = subtitle;
            this.metaTag = metaTag;
            this.posterAsset = posterAsset;
            this.accentColor = accentColor;
            this.mistColor = mistColor;
            this.playable = playable;
            this.activityClass = activityClass;
        }
    }

    private final GameEntry[] games = new GameEntry[] {
            new GameEntry(ProjectStorage.GAME_SH2, "II",
                    "SILENT HILL 2", "Restless Dreams", "2001  ·  XBOX NATIVE RECOMP  ·  OTS TPP",
                    "posters/poster_sh2.jpg", 0xFFDC2626, 0xFF214246, true, Sh2GameActivity.class),
            new GameEntry(ProjectStorage.GAME_SH3, "III",
                    "SILENT HILL 3", "Heather's Nightmare", "2003  ·  PS2 NATIVE RECOMP  ·  VULKAN GS",
                    "posters/poster_sh3.jpg", 0xFFB91C1C, 0xFF5A161E, true, Sh3GameActivity.class),
            new GameEntry(ProjectStorage.GAME_SH4, "IV",
                    "SILENT HILL 4", "The Room", "2004  ·  XBOX NATIVE RECOMP  ·  OTS TPP",
                    "posters/poster_sh4.jpg", 0xFFDC2626, 0xFF542218, true, Sh4GameActivity.class),
    };

    private int selectedIndex = 0;

    private static final int REQ_PICK_BG_IMAGE = 7711;
    private static final int REQ_PICK_BG_VIDEO = 7712;
    private static final String BG_PREFS = "shcollection_launcher_bg";

    private CollectionBackdropView backdropView;
    private TextureView videoBgView;
    private MediaPlayer bgPlayer;
    private Surface bgVideoSurface;
    private Bitmap customBgBitmap;
    private String activeVideoPath;
    private FrameLayout carouselHost;
    private final ReflectedPosterCard[] cards = new ReflectedPosterCard[3];
    private final View[] pageDots = new View[3];

    private TextView metaTagView;
    private TextView titleView;
    private TextView subtitleView;
    private TextView isoStatusView;
    private TextView playButton;
    private AlertDialog permissionDialog;
    private boolean waitingForStorage = false;

    private float touchDownX = 0f;
    private float touchDownY = 0f;
    private boolean swipeConsumed = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        loadPosterAssets();
        buildUi();
        hideSystemBars();
        applySavedCustomBackground();
        refreshIsoStatuses();
        selectGame(selectedIndex, false);

        if (!ProjectStorage.hasAllFilesAccess(this)) {
            showStoragePermissionDialog();
        } else {
            ProjectStorage.collectionRootDir(this);
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == ProjectStorage.REQ_STORAGE_PERM && ProjectStorage.hasAllFilesAccess(this)) {
            waitingForStorage = false;
            if (permissionDialog != null && permissionDialog.isShowing()) {
                permissionDialog.dismiss();
            }
            ProjectStorage.collectionRootDir(this);
            loadPosterAssets();
            for (int i = 0; i < games.length; i++) {
                cards[i].configure(games[i].posterBitmap, games[i].numeral, games[i].accentColor,
                        games[i].playable ? ReflectedPosterCard.STATUS_NO_ISO : ReflectedPosterCard.STATUS_COMING_SOON);
            }
            backdropView.setTheme(games[selectedIndex].posterBitmap, games[selectedIndex].mistColor);
            applySavedCustomBackground();
            refreshIsoStatuses();
            updateBottomDock();
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemBars();
    }

    @Override
    protected void onResume() {
        super.onResume();
        hideSystemBars();
        if (backdropView != null) backdropView.startAnimation();
        if (bgPlayer != null) {
            try { bgPlayer.start(); } catch (Throwable ignored) {}
        }
        if (waitingForStorage && ProjectStorage.hasAllFilesAccess(this)) {
            waitingForStorage = false;
            if (permissionDialog != null && permissionDialog.isShowing()) {
                permissionDialog.dismiss();
            }
            ProjectStorage.collectionRootDir(this);
            loadPosterAssets();
            for (int i = 0; i < games.length; i++) {
                cards[i].configure(games[i].posterBitmap, games[i].numeral, games[i].accentColor,
                        games[i].playable ? ReflectedPosterCard.STATUS_NO_ISO : ReflectedPosterCard.STATUS_COMING_SOON);
            }
            backdropView.setTheme(games[selectedIndex].posterBitmap, games[selectedIndex].mistColor);
            applySavedCustomBackground();
        }
        refreshIsoStatuses();
        updateBottomDock();
    }

    @Override
    protected void onPause() {
        if (backdropView != null) backdropView.stopAnimation();
        if (bgPlayer != null) {
            try { if (bgPlayer.isPlaying()) bgPlayer.pause(); } catch (Throwable ignored) {}
        }
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        releaseVideoBackground();
        super.onDestroy();
    }

    private void hideSystemBars() {
        try {
            if (getWindow() == null) return;
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
                getWindow().setAttributes(lp);
            } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
                getWindow().setAttributes(lp);
            }
            View decor = getWindow().getDecorView();
            if (decor == null) return;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                getWindow().setDecorFitsSystemWindows(false);
                WindowInsetsController ctrl = getWindow().getInsetsController();
                if (ctrl != null) {
                    ctrl.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                    ctrl.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                }
            } else {
                decor.setSystemUiVisibility(
                        View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                                | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
            }
        } catch (Throwable ignored) {
        }
    }

    private void loadPosterAssets() {
        BitmapFactory.Options opts = new BitmapFactory.Options();
        opts.inPreferredConfig = Bitmap.Config.ARGB_8888;
        for (GameEntry g : games) {
            Bitmap external = tryLoadUserBanner(g.id, opts);
            if (external != null) {
                g.posterBitmap = external;
                continue;
            }
            try (InputStream is = getAssets().open(g.posterAsset)) {
                g.posterBitmap = BitmapFactory.decodeStream(is, null, opts);
            } catch (Exception ignored) {
            }
        }
    }

    /** Loads custom banner images directly from /storage/emulated/0/SilentHillCColletion/ or /SilentHillCollection/ if present. */
    private Bitmap tryLoadUserBanner(String gameId, BitmapFactory.Options opts) {
        if (!ProjectStorage.hasAllFilesAccess(this)) return null;
        String[] dirs = new String[] {
                ProjectStorage.LEGACY_COLLECTION_DIR,
                ProjectStorage.COLLECTION_ROOT_DIR,
                ProjectStorage.COLLECTION_ROOT_DIR + "/banners"
        };
        String[] exts = new String[] {".jpeg", ".jpg", ".png", ".webp"};
        for (String dir : dirs) {
            for (String ext : exts) {
                File f = new File(dir, gameId + ext);
                if (f.isFile() && f.canRead()) {
                    try {
                        Bitmap bmp = BitmapFactory.decodeFile(f.getAbsolutePath(), opts);
                        if (bmp != null) return bmp;
                    } catch (Throwable ignored) {
                    }
                }
            }
        }
        return null;
    }

    private void buildUi() {
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(0xFF06070A);

        // 0. Optional looping MP4/WebM custom video background behind animated overlay
        videoBgView = new TextureView(this);
        videoBgView.setVisibility(View.GONE);
        videoBgView.setSurfaceTextureListener(new TextureView.SurfaceTextureListener() {
            @Override
            public void onSurfaceTextureAvailable(SurfaceTexture surface, int width, int height) {
                bgVideoSurface = new Surface(surface);
                if (activeVideoPath != null) startVideoPlayback(activeVideoPath);
            }
            @Override
            public void onSurfaceTextureSizeChanged(SurfaceTexture surface, int width, int height) {
                updateVideoCenterCrop();
            }
            @Override
            public boolean onSurfaceTextureDestroyed(SurfaceTexture surface) {
                releaseVideoBackground();
                if (bgVideoSurface != null) {
                    bgVideoSurface.release();
                    bgVideoSurface = null;
                }
                return true;
            }
            @Override
            public void onSurfaceTextureUpdated(SurfaceTexture surface) {}
        });
        root.addView(videoBgView, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        // 1. Live 60 FPS animated backdrop (key art crossfade + random floating gamepad symbols + ash)
        backdropView = new CollectionBackdropView(this);
        root.addView(backdropView, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        // 2. Center 3-card 3D perspective carousel with mirror floor reflections
        carouselHost = new FrameLayout(this);
        carouselHost.setClipChildren(false);
        carouselHost.setClipToPadding(false);
        FrameLayout.LayoutParams carouselLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
        root.addView(carouselHost, carouselLp);

        int rawW = getResources().getDisplayMetrics().widthPixels;
        int rawH = getResources().getDisplayMetrics().heightPixels;
        int screenW = Math.max(rawW, rawH);
        int screenH = Math.min(rawW, rawH);
        int cardH = Math.round(screenH * 0.72f);
        int cardW = Math.round(cardH * 0.49f);
        int maxCardW = Math.round(screenW * 0.265f);
        if (cardW > maxCardW) {
            cardW = maxCardW;
            cardH = Math.round(cardW / 0.49f);
        }

        for (int i = 0; i < games.length; i++) {
            final int idx = i;
            ReflectedPosterCard card = new ReflectedPosterCard(this);
            card.configure(games[i].posterBitmap, games[i].numeral, games[i].accentColor,
                    games[i].playable ? ReflectedPosterCard.STATUS_NO_ISO : ReflectedPosterCard.STATUS_COMING_SOON);
            card.setCameraDistance(8000f * getResources().getDisplayMetrics().density);
            card.setOnClickListener(v -> {
                if (selectedIndex == idx) {
                    launchSelectedGame();
                } else {
                    selectGame(idx, true);
                }
            });
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(cardW, cardH, Gravity.CENTER);
            lp.topMargin = dp(8);
            carouselHost.addView(card, lp);
            cards[i] = card;
        }

        // 3. Top Header Strip (minimalist collection brand + utility pills)
        LinearLayout topBar = new LinearLayout(this);
        topBar.setOrientation(LinearLayout.HORIZONTAL);
        topBar.setGravity(Gravity.CENTER_VERTICAL);
        topBar.setPadding(dp(22), dp(14), dp(22), dp(8));

        // Left brand lockup
        LinearLayout brand = new LinearLayout(this);
        brand.setOrientation(LinearLayout.HORIZONTAL);
        brand.setGravity(Gravity.CENTER_VERTICAL);

        View redDot = new View(this);
        GradientDrawable dotBg = new GradientDrawable();
        dotBg.setShape(GradientDrawable.OVAL);
        dotBg.setColor(0xFFDC2626);
        redDot.setBackground(dotBg);
        LinearLayout.LayoutParams dotLp = new LinearLayout.LayoutParams(dp(7), dp(7));
        dotLp.rightMargin = dp(9);
        brand.addView(redDot, dotLp);

        TextView brandMain = new TextView(this);
        brandMain.setText("SILENT HILL");
        brandMain.setTextSize(13);
        brandMain.setLetterSpacing(0.18f);
        brandMain.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        brandMain.setTextColor(0xFFF8FAFC);
        brand.addView(brandMain);

        View sep = new View(this);
        sep.setBackgroundColor(0x40FFFFFF);
        LinearLayout.LayoutParams sepLp = new LinearLayout.LayoutParams(dp(1), dp(12));
        sepLp.leftMargin = dp(10);
        sepLp.rightMargin = dp(10);
        brand.addView(sep, sepLp);

        TextView brandSub = new TextView(this);
        brandSub.setText("COLLECTION");
        brandSub.setTextSize(11);
        brandSub.setLetterSpacing(0.24f);
        brandSub.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        brandSub.setTextColor(0xB8FCA5A5);
        brand.addView(brandSub);

        LinearLayout.LayoutParams brandLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        topBar.addView(brand, brandLp);

        // Right utility pills
        topBar.addView(makeTopPill("BG", v -> showCustomBackgroundDialog()));
        View bgSpacer = new View(this);
        topBar.addView(bgSpacer, new LinearLayout.LayoutParams(dp(8), 1));
        topBar.addView(makeTopPill("ISO PATHS", v -> showStorageInfoDialog()));
        View spacer = new View(this);
        topBar.addView(spacer, new LinearLayout.LayoutParams(dp(8), 1));
        topBar.addView(makeTopPill("INFO", v -> showAboutDialog()));

        root.addView(topBar, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP));

        // 4. Clean Bar-Free Floating Footer (no boxed bar — lets banner floor reflections shine cleanly!)
        LinearLayout dock = new LinearLayout(this);
        dock.setOrientation(LinearLayout.HORIZONTAL);
        dock.setGravity(Gravity.BOTTOM);
        dock.setPadding(dp(4), dp(4), dp(4), dp(2));
        dock.setBackgroundColor(Color.TRANSPARENT);

        // Left title block only (minimalist — no cluttered sub-bar or extra status lines)
        LinearLayout infoCol = new LinearLayout(this);
        infoCol.setOrientation(LinearLayout.VERTICAL);

        LinearLayout titleRow = new LinearLayout(this);
        titleRow.setOrientation(LinearLayout.HORIZONTAL);
        titleRow.setGravity(Gravity.BOTTOM);

        titleView = new TextView(this);
        titleView.setTextSize(20);
        titleView.setLetterSpacing(0.06f);
        titleView.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        titleView.setTextColor(Color.WHITE);
        titleView.setShadowLayer(8f, 0f, 2f, 0xF0000000);
        titleRow.addView(titleView);

        subtitleView = new TextView(this);
        subtitleView.setTextSize(12);
        subtitleView.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.NORMAL));
        subtitleView.setTextColor(0xD8CBD5E1);
        subtitleView.setShadowLayer(6f, 0f, 2f, 0xE6000000);
        LinearLayout.LayoutParams subLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        subLp.leftMargin = dp(8);
        subLp.bottomMargin = dp(2);
        titleRow.addView(subtitleView, subLp);

        infoCol.addView(titleRow);
        dock.addView(infoCol, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        // Right primary PLAY button (floating cleanly on the right without any bar or indicator dots)
        playButton = new TextView(this);
        playButton.setText("▶   PLAY");
        playButton.setTextSize(13);
        playButton.setLetterSpacing(0.14f);
        playButton.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        playButton.setTextColor(Color.WHITE);
        playButton.setGravity(Gravity.CENTER);
        playButton.setPadding(dp(26), dp(11), dp(26), dp(11));
        playButton.setOnClickListener(v -> launchSelectedGame());
        dock.addView(playButton, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        FrameLayout.LayoutParams dockLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM);
        dockLp.leftMargin = dp(24);
        dockLp.rightMargin = dp(24);
        dockLp.bottomMargin = dp(16);
        root.addView(dock, dockLp);

        setContentView(root);
    }

    private TextView makeTopPill(String label, View.OnClickListener listener) {
        TextView tv = new TextView(this);
        tv.setText(label);
        tv.setTextSize(10);
        tv.setLetterSpacing(0.12f);
        tv.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        tv.setTextColor(0xE6E2E8F0);
        tv.setPadding(dp(12), dp(6), dp(12), dp(6));
        GradientDrawable bg = new GradientDrawable();
        bg.setCornerRadius(dp(14));
        bg.setColor(0x990D1017);
        bg.setStroke(dp(1), 0x33FFFFFF);
        tv.setBackground(bg);
        tv.setOnClickListener(listener);
        return tv;
    }

    private GradientDrawable makeDockDrawable() {
        GradientDrawable gd = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] {0xD20B0D13, 0xEC07080C});
        gd.setCornerRadius(dp(16));
        gd.setStroke(dp(1), 0x2EFFFFFF);
        return gd;
    }

    private GradientDrawable makePlayButtonDrawable(boolean playable) {
        GradientDrawable gd = new GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT,
                playable ? new int[] {0xFFDC2626, 0xFF991B1B} : new int[] {0xFF27272A, 0xFF18181B});
        gd.setCornerRadius(dp(12));
        gd.setStroke(dp(1), playable ? 0x80FCA5A5 : 0x38FFFFFF);
        return gd;
    }

    private void refreshIsoStatuses() {
        for (int i = 0; i < games.length; i++) {
            GameEntry g = games[i];
            if (!g.playable) {
                cards[i].setStatus(ReflectedPosterCard.STATUS_COMING_SOON);
            } else {
                File iso = ProjectStorage.findIsoForGame(this, g.id);
                cards[i].setStatus(iso != null ? ReflectedPosterCard.STATUS_READY : ReflectedPosterCard.STATUS_NO_ISO);
            }
        }
    }

    private void selectGame(int index, boolean animate) {
        if (index < 0) index = 0;
        if (index >= games.length) index = games.length - 1;
        selectedIndex = index;

        GameEntry active = games[selectedIndex];
        backdropView.setTheme(active.posterBitmap, active.mistColor);

        int rawW = getResources().getDisplayMetrics().widthPixels;
        int rawH = getResources().getDisplayMetrics().heightPixels;
        int screenW = Math.max(rawW, rawH);
        float spread = Math.max(dp(170), screenW * 0.275f);
        long dur = animate ? 260L : 0L;
        DecelerateInterpolator interp = new DecelerateInterpolator(2.0f);

        for (int i = 0; i < games.length; i++) {
            int rel = i - selectedIndex;
            boolean center = (rel == 0);
            ReflectedPosterCard card = cards[i];
            card.setFocusedCard(center);

            float tx = rel * spread;
            float ty = center ? -dp(12) : dp(8);
            float scale = center ? 1.07f : 0.82f;
            float rotY = (rel == 0) ? 0f : (rel < 0 ? 18f : -18f);
            float alpha = center ? 1.0f : 0.68f;
            card.setElevation(center ? dp(14) : dp(2));
            if (center) card.bringToFront();

            if (animate) {
                card.animate().translationX(tx).translationY(ty).scaleX(scale).scaleY(scale)
                        .rotationY(rotY).alpha(alpha).setDuration(dur).setInterpolator(interp).start();
            } else {
                card.setTranslationX(tx);
                card.setTranslationY(ty);
                card.setScaleX(scale);
                card.setScaleY(scale);
                card.setRotationY(rotY);
                card.setAlpha(alpha);
            }
        }

        updateBottomDock();
    }

    private void updateBottomDock() {
        GameEntry g = games[selectedIndex];
        titleView.setText(g.title);
        subtitleView.setText(g.subtitle);

        if (!g.playable) {
            playButton.setText("COMING SOON");
            playButton.setBackground(makePlayButtonDrawable(false));
        } else {
            playButton.setText("▶   PLAY");
            playButton.setBackground(makePlayButtonDrawable(true));
        }
    }

    private void launchSelectedGame() {
        GameEntry g = games[selectedIndex];
        if (!g.playable || g.activityClass == null) {
            new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                    .setTitle("Silent Hill 3 — Coming Soon")
                    .setMessage("Silent Hill 3 was never released on Original Xbox (PS2 / PC only).\n\n"
                            + "Silent Hill 2: Restless Dreams and Silent Hill 4: The Room are natively playable right now on Vulkan 1.1+ with Free OTS TPP camera & 60/90 FPS!")
                    .setPositiveButton("OK", null)
                    .show();
            return;
        }
        if (!ProjectStorage.hasAllFilesAccess(this)) {
            showStoragePermissionDialog();
            return;
        }
        File iso = ProjectStorage.findIsoForGame(this, g.id);
        if (iso == null) {
            new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                    .setTitle(g.title + " — ISO Belum Ditemukan")
                    .setMessage("Letakkan file ISO Original Xbox untuk " + g.title + " di salah satu folder berikut:\n\n"
                            + "• " + ProjectStorage.COLLECTION_ROOT_DIR + "/\n"
                            + "• " + ProjectStorage.LEGACY_SH2_DIR + "/ (untuk SH2)\n\n"
                            + "Setelah file ISO diletakkan, tekan PLAY lagi.")
                    .setPositiveButton("Refresh", (d, w) -> {
                        refreshIsoStatuses();
                        updateBottomDock();
                    })
                    .setNegativeButton("Tutup", null)
                    .show();
            return;
        }

        Intent intent = new Intent(this, g.activityClass);
        intent.putExtra(GameActivity.EXTRA_ISO_PATH, iso.getAbsolutePath());
        startActivity(intent);
        overridePendingTransition(android.R.anim.fade_in, android.R.anim.fade_out);
    }

    private void showStoragePermissionDialog() {
        if (isFinishing()) return;
        if (permissionDialog != null && permissionDialog.isShowing()) return;
        permissionDialog = new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Izin Penyimpanan")
                .setMessage("Silent Hill Collection memerlukan izin akses penyimpanan untuk mendeteksi file ISO dan save data di:\n"
                        + ProjectStorage.COLLECTION_ROOT_DIR)
                .setCancelable(false)
                .setPositiveButton("Izinkan", (d, w) -> {
                    waitingForStorage = true;
                    ProjectStorage.requestAllFilesAccess(this);
                })
                .setNegativeButton("Batal", null)
                .show();
    }

    private void showCustomBackgroundDialog() {
        String[] items = new String[] {
                "Pilih Gambar Background (JPG / PNG)",
                "Pilih Video Background (MP4 Looping)",
                "Reset ke Default"
        };
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Custom Background Launcher")
                .setItems(items, (d, which) -> {
                    if (which == 0) {
                        launchFilePicker("image/*", REQ_PICK_BG_IMAGE);
                    } else if (which == 1) {
                        launchFilePicker("video/*", REQ_PICK_BG_VIDEO);
                    } else {
                        clearCustomBackground();
                        Toast.makeText(this, "Background dikembalikan ke default", Toast.LENGTH_SHORT).show();
                    }
                })
                .setNegativeButton("Batal", null)
                .show();
    }

    private void launchFilePicker(String mime, int reqCode) {
        try {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            i.addCategory(Intent.CATEGORY_OPENABLE);
            i.setType(mime);
            i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            startActivityForResult(i, reqCode);
        } catch (Throwable t) {
            Toast.makeText(this, "Tidak bisa membuka pemilih file", Toast.LENGTH_SHORT).show();
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        if (requestCode == REQ_PICK_BG_IMAGE) {
            File out = new File(getFilesDir(), "custom_launcher_bg.img");
            if (copyUriToFile(uri, out, 25L * 1024L * 1024L)) {
                SharedPreferences sp = getSharedPreferences(BG_PREFS, MODE_PRIVATE);
                sp.edit().putString("type", "image").putString("path", out.getAbsolutePath()).apply();
                applySavedCustomBackground();
                Toast.makeText(this, "Background gambar diterapkan!", Toast.LENGTH_SHORT).show();
            } else {
                Toast.makeText(this, "Gagal memuat gambar background", Toast.LENGTH_SHORT).show();
            }
        } else if (requestCode == REQ_PICK_BG_VIDEO) {
            File out = new File(getFilesDir(), "custom_launcher_bg.mp4");
            if (copyUriToFile(uri, out, 80L * 1024L * 1024L)) {
                SharedPreferences sp = getSharedPreferences(BG_PREFS, MODE_PRIVATE);
                sp.edit().putString("type", "video").putString("path", out.getAbsolutePath()).apply();
                applySavedCustomBackground();
                Toast.makeText(this, "Background video diterapkan!", Toast.LENGTH_SHORT).show();
            } else {
                Toast.makeText(this, "Video gagal dimuat (maks 80 MB)", Toast.LENGTH_SHORT).show();
            }
        }
    }

    private boolean copyUriToFile(Uri uri, File dst, long maxBytes) {
        try (InputStream is = getContentResolver().openInputStream(uri);
             FileOutputStream os = new FileOutputStream(dst)) {
            if (is == null) return false;
            byte[] buf = new byte[32768];
            long total = 0;
            int n;
            while ((n = is.read(buf)) > 0) {
                total += n;
                if (total > maxBytes) {
                    dst.delete();
                    return false;
                }
                os.write(buf, 0, n);
            }
            return total > 0;
        } catch (Throwable t) {
            return false;
        }
    }

    private void clearCustomBackground() {
        releaseVideoBackground();
        activeVideoPath = null;
        if (videoBgView != null) videoBgView.setVisibility(View.GONE);
        if (customBgBitmap != null) {
            customBgBitmap.recycle();
            customBgBitmap = null;
        }
        new File(getFilesDir(), "custom_launcher_bg.img").delete();
        new File(getFilesDir(), "custom_launcher_bg.mp4").delete();
        getSharedPreferences(BG_PREFS, MODE_PRIVATE).edit().clear().apply();
        if (backdropView != null) {
            backdropView.setVideoBackgroundActive(false);
            Bitmap defBg = loadDefaultLauncherBackground();
            customBgBitmap = defBg;
            backdropView.setCustomBackground(defBg);
        }
    }

    private void applySavedCustomBackground() {
        if (backdropView == null) return;
        SharedPreferences sp = getSharedPreferences(BG_PREFS, MODE_PRIVATE);
        String type = sp.getString("type", "");
        String path = sp.getString("path", "");

        if ("video".equals(type) && path != null && new File(path).isFile()) {
            activeVideoPath = path;
            if (customBgBitmap != null) { customBgBitmap.recycle(); customBgBitmap = null; }
            backdropView.setVideoBackgroundActive(true);
            videoBgView.setVisibility(View.VISIBLE);
            if (videoBgView.isAvailable() && bgVideoSurface != null) {
                startVideoPlayback(path);
            }
            return;
        }

        releaseVideoBackground();
        activeVideoPath = null;
        if (videoBgView != null) videoBgView.setVisibility(View.GONE);

        File imgFile = ("image".equals(type) && path != null && new File(path).isFile())
                ? new File(path) : findAutoBackgroundImage();
        if (imgFile != null && imgFile.isFile()) {
            Bitmap bmp = decodeScaledBitmap(imgFile.getAbsolutePath(), 1600, 900);
            if (bmp != null) {
                if (customBgBitmap != null && customBgBitmap != bmp) customBgBitmap.recycle();
                customBgBitmap = bmp;
                backdropView.setCustomBackground(bmp);
                return;
            }
        }
        backdropView.setVideoBackgroundActive(false);
        Bitmap defBg = loadDefaultLauncherBackground();
        if (customBgBitmap != null && customBgBitmap != defBg) customBgBitmap.recycle();
        customBgBitmap = defBg;
        backdropView.setCustomBackground(defBg);
    }

    private Bitmap loadDefaultLauncherBackground() {
        try (InputStream is = getAssets().open("default_launcher_bg.jpg")) {
            BitmapFactory.Options opts = new BitmapFactory.Options();
            opts.inPreferredConfig = Bitmap.Config.RGB_565;
            return BitmapFactory.decodeStream(is, null, opts);
        } catch (Throwable t) {
            return null;
        }
    }

    private File findAutoBackgroundImage() {
        if (!ProjectStorage.hasAllFilesAccess(this)) return null;
        String[] exts = new String[] {".jpg", ".jpeg", ".png", ".webp"};
        for (String ext : exts) {
            File f = new File(ProjectStorage.COLLECTION_ROOT_DIR, "background" + ext);
            if (f.isFile() && f.canRead()) return f;
        }
        return null;
    }

    private Bitmap decodeScaledBitmap(String path, int reqW, int reqH) {
        try {
            BitmapFactory.Options opts = new BitmapFactory.Options();
            opts.inJustDecodeBounds = true;
            BitmapFactory.decodeFile(path, opts);
            int sample = 1;
            while (opts.outWidth / sample > reqW * 2 || opts.outHeight / sample > reqH * 2) {
                sample *= 2;
            }
            opts.inJustDecodeBounds = false;
            opts.inSampleSize = sample;
            opts.inPreferredConfig = Bitmap.Config.RGB_565;
            return BitmapFactory.decodeFile(path, opts);
        } catch (Throwable t) {
            return null;
        }
    }

    private void startVideoPlayback(String path) {
        releaseVideoBackground();
        if (bgVideoSurface == null || !bgVideoSurface.isValid()) return;
        try {
            MediaPlayer mp = new MediaPlayer();
            mp.setDataSource(path);
            mp.setSurface(bgVideoSurface);
            mp.setLooping(true);
            mp.setVolume(0f, 0f);
            mp.setOnVideoSizeChangedListener((p, vw, vh) -> updateVideoCenterCrop());
            mp.setOnPreparedListener(p -> {
                updateVideoCenterCrop();
                p.start();
            });
            mp.setOnErrorListener((p, what, extra) -> {
                runOnUiThread(this::clearCustomBackground);
                return true;
            });
            mp.prepareAsync();
            bgPlayer = mp;
        } catch (Throwable t) {
            releaseVideoBackground();
        }
    }

    private void updateVideoCenterCrop() {
        if (bgPlayer == null || videoBgView == null) return;
        int vw = bgPlayer.getVideoWidth();
        int vh = bgPlayer.getVideoHeight();
        int sw = videoBgView.getWidth();
        int sh = videoBgView.getHeight();
        if (vw <= 0 || vh <= 0 || sw <= 0 || sh <= 0) return;
        float videoAspect = (float) vw / vh;
        float viewAspect = (float) sw / sh;
        float scaleX = 1f, scaleY = 1f;
        if (videoAspect > viewAspect) {
            scaleX = videoAspect / viewAspect;
        } else {
            scaleY = viewAspect / videoAspect;
        }
        Matrix m = new Matrix();
        m.setScale(scaleX, scaleY, sw * 0.5f, sh * 0.5f);
        videoBgView.setTransform(m);
    }

    private void releaseVideoBackground() {
        if (bgPlayer != null) {
            try { bgPlayer.stop(); } catch (Throwable ignored) {}
            try { bgPlayer.release(); } catch (Throwable ignored) {}
            bgPlayer = null;
        }
    }

    private void showStorageInfoDialog() {
        StringBuilder sb = new StringBuilder();
        sb.append("Auto-Scan Folders:\n")
                .append("• ").append(ProjectStorage.COLLECTION_ROOT_DIR).append("/\n")
                .append("• ").append(ProjectStorage.LEGACY_SH2_DIR).append("/ (existing SH2 saves preserved)\n\n")
                .append("Silent Hill 2:\n  ").append(ProjectStorage.describeIsoForGame(this, ProjectStorage.GAME_SH2)).append("\n\n")
                .append("Silent Hill 3 (PS2):\n  ").append(ProjectStorage.describeIsoForGame(this, ProjectStorage.GAME_SH3)).append("\n\n")
                .append("Silent Hill 4:\n  ").append(ProjectStorage.describeIsoForGame(this, ProjectStorage.GAME_SH4));

        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Storage & ISO Status")
                .setMessage(sb.toString())
                .setPositiveButton("Rescan", (d, w) -> {
                    refreshIsoStatuses();
                    updateBottomDock();
                })
                .setNeutralButton("Storage Permission", (d, w) -> {
                    waitingForStorage = true;
                    ProjectStorage.requestAllFilesAccess(this);
                })
                .setNegativeButton("Close", null)
                .show();
    }

    private void showAboutDialog() {
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Silent Hill Collection")
                .setMessage("Native ARM64 Static Recompilation Engine (Vulkan 1.1+)\n\n"
                        + "• Silent Hill 2: Restless Dreams (Xbox XDK 3925)\n"
                        + "• Silent Hill 4: The Room (Xbox XDK 5849)\n"
                        + "• Silent Hill 3 (Planned Future Update)\n\n"
                        + "Features:\n"
                        + "• Free Over-The-Shoulder TPP Camera + Native Wall Collision\n"
                        + "• 30 / 60 / 90 FPS + Custom FOV Slider\n"
                        + "• Isolated Per-Game Processes (:sh2 & :sh4)\n"
                        + "• Minimalist Touch Controls & Full Physical Gamepad Support")
                .setPositiveButton("OK", null)
                .show();
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent ev) {
        switch (ev.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                touchDownX = ev.getX();
                touchDownY = ev.getY();
                swipeConsumed = false;
                break;
            case MotionEvent.ACTION_MOVE:
                if (!swipeConsumed) {
                    float dx = ev.getX() - touchDownX;
                    float dy = ev.getY() - touchDownY;
                    if (Math.abs(dx) > dp(42) && Math.abs(dx) > Math.abs(dy) * 1.4f) {
                        swipeConsumed = true;
                        if (dx < 0 && selectedIndex < games.length - 1) {
                            selectGame(selectedIndex + 1, true);
                        } else if (dx > 0 && selectedIndex > 0) {
                            selectGame(selectedIndex - 1, true);
                        }
                    }
                }
                break;
        }
        return super.dispatchTouchEvent(ev);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getAction() == KeyEvent.ACTION_DOWN) {
            int code = event.getKeyCode();
            if (code == KeyEvent.KEYCODE_DPAD_LEFT || code == KeyEvent.KEYCODE_BUTTON_L1) {
                if (selectedIndex > 0) selectGame(selectedIndex - 1, true);
                return true;
            }
            if (code == KeyEvent.KEYCODE_DPAD_RIGHT || code == KeyEvent.KEYCODE_BUTTON_R1) {
                if (selectedIndex < games.length - 1) selectGame(selectedIndex + 1, true);
                return true;
            }
            if (code == KeyEvent.KEYCODE_BUTTON_A || code == KeyEvent.KEYCODE_ENTER
                    || code == KeyEvent.KEYCODE_DPAD_CENTER || code == KeyEvent.KEYCODE_BUTTON_START) {
                launchSelectedGame();
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }
}
