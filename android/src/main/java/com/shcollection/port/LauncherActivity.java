package com.shcollection.port;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Outline;
import android.graphics.SurfaceTexture;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.media.MediaPlayer;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.TextureView;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewOutlineProvider;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.animation.DecelerateInterpolator;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.Locale;

/**
 * Silent Hill Collection — Dual-Mode Animated Showcase Launcher (SH2 · SH3 · SH4).
 *  - Mode 0 (Default): 3D Perspective Horizontal Carousel with mirror floor reflections
 *  - Mode 1 (Vertical): Left Cinematic Hero Showcase + Right Vertical Game Banner List
 *  - Rich frosted-glass modal sheets for Custom Background, Storage/ISO Status, and Info
 */
public final class LauncherActivity extends Activity {

    private static final class GameEntry {
        final String id;
        final String numeral;
        final String title;
        final String subtitle;
        final String platformTag;
        final String[] featureChips;
        final String posterAsset;
        final int accentColor;
        final int mistColor;
        final boolean playable;
        final Class<? extends Activity> activityClass;
        Bitmap posterBitmap;

        GameEntry(String id, String numeral, String title, String subtitle, String platformTag,
                  String[] featureChips, String posterAsset, int accentColor, int mistColor,
                  boolean playable, Class<? extends Activity> activityClass) {
            this.id = id;
            this.numeral = numeral;
            this.title = title;
            this.subtitle = subtitle;
            this.platformTag = platformTag;
            this.featureChips = featureChips;
            this.posterAsset = posterAsset;
            this.accentColor = accentColor;
            this.mistColor = mistColor;
            this.playable = playable;
            this.activityClass = activityClass;
        }
    }

    private final GameEntry[] games = new GameEntry[] {
            new GameEntry(ProjectStorage.GAME_SH2, "II",
                    "SILENT HILL 2", "Restless Dreams", "XBOX NATIVE RECOMP · VULKAN 1.1+",
                    new String[] {"60 FPS", "Free OTS TPP", "Native ARM64"},
                    "posters/poster_sh2.jpg", 0xFFDC2626, 0xFF214246, true, Sh2GameActivity.class),
            new GameEntry(ProjectStorage.GAME_SH3, "III",
                    "SILENT HILL 3", "Heather's Nightmare", "PC NATIVE RECOMP · VULKAN 1.1+",
                    new String[] {"PC Native", "D3D8 → Vulkan", "Native ARM64"},
                    "posters/poster_sh3.jpg", 0xFFB91C1C, 0xFF5A161E, true, Sh3GameActivity.class),
            new GameEntry(ProjectStorage.GAME_SH4, "IV",
                    "SILENT HILL 4", "The Room", "XBOX NATIVE RECOMP · VULKAN 1.1+",
                    new String[] {"60 FPS", "Room 302 Look", "Native ARM64"},
                    "posters/poster_sh4.jpg", 0xFFDC2626, 0xFF542218, true, Sh4GameActivity.class),
    };

    private static final int REQ_PICK_BG_IMAGE = 7711;
    private static final int REQ_PICK_BG_VIDEO = 7712;
    private static final String LAUNCHER_PREFS = "shcollection_launcher_bg";
    private static final String KEY_LAYOUT_VERTICAL = "layout_vertical";

    private int selectedIndex = 0;
    private boolean verticalMode = false;

    private FrameLayout rootLayout;
    private CollectionBackdropView backdropView;
    private TextureView videoBgView;
    private MediaPlayer bgPlayer;
    private Surface bgVideoSurface;
    private Bitmap customBgBitmap;
    private String activeVideoPath;

    // Mode 0: Default 3D Carousel views
    private FrameLayout carouselHost;
    private LinearLayout carouselDock;
    private final ReflectedPosterCard[] cards = new ReflectedPosterCard[3];
    private TextView dockTitleView;
    private TextView dockSubtitleView;
    private TextView dockStatusBadge;
    private TextView dockPlayButton;

    // Mode 1: Vertical Split views (Left Hero + Right Vertical List)
    private LinearLayout verticalHost;
    private TextView heroNumeralBadge;
    private TextView heroPlatformTag;
    private TextView heroTitleView;
    private TextView heroSubtitleView;
    private TextView heroIsoPill;
    private LinearLayout heroChipsRow;
    private TextView heroPlayButton;
    private final LinearLayout[] vRowCards = new LinearLayout[3];
    private final View[] vRowAccentBars = new View[3];
    private final ImageView[] vRowThumbs = new ImageView[3];
    private final TextView[] vRowStatusBadges = new TextView[3];

    private TextView layoutTogglePill;
    private FrameLayout modalLayer;
    private AlertDialog permissionDialog;
    private boolean waitingForStorage = false;

    private float touchDownX = 0f;
    private float touchDownY = 0f;
    private boolean swipeConsumed = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        verticalMode = getSharedPreferences(LAUNCHER_PREFS, MODE_PRIVATE).getBoolean(KEY_LAYOUT_VERTICAL, false);
        loadPosterAssets();
        buildUi();
        hideSystemBars();
        applySavedCustomBackground();
        applyLayoutMode(false);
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
            onStoragePermissionReady();
        }
    }

    private void onStoragePermissionReady() {
        waitingForStorage = false;
        if (permissionDialog != null && permissionDialog.isShowing()) {
            permissionDialog.dismiss();
        }
        ProjectStorage.collectionRootDir(this);
        loadPosterAssets();
        for (int i = 0; i < games.length; i++) {
            cards[i].configure(games[i].posterBitmap, games[i].numeral, games[i].accentColor,
                    games[i].playable ? ReflectedPosterCard.STATUS_NO_ISO : ReflectedPosterCard.STATUS_COMING_SOON);
            if (vRowThumbs[i] != null && games[i].posterBitmap != null) {
                vRowThumbs[i].setImageBitmap(games[i].posterBitmap);
            }
        }
        backdropView.setTheme(games[selectedIndex].posterBitmap, games[selectedIndex].mistColor);
        applySavedCustomBackground();
        refreshIsoStatuses();
        updateSelectedViews();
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
            onStoragePermissionReady();
        }
        refreshIsoStatuses();
        updateSelectedViews();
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

    // =========================================================================
    // UI Construction (Dual Banner Modes + Top Bar + Visual Modal Layer)
    // =========================================================================

    private void buildUi() {
        rootLayout = new FrameLayout(this);
        rootLayout.setBackgroundColor(0xFF06070A);

        // 0. Optional looping MP4/WebM custom video background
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
        rootLayout.addView(videoBgView, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        // 1. Live 60 FPS animated backdrop
        backdropView = new CollectionBackdropView(this);
        rootLayout.addView(backdropView, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        // 2A. Mode 0: Default 3D Carousel Host + Floating Footer
        buildCarouselMode(rootLayout);

        // 2B. Mode 1: Vertical Split Host (Left Hero Showcase + Right Vertical Banner List)
        buildVerticalMode(rootLayout);

        // 3. Top Header Bar (Brand + Layout Toggle + Visual BG / Storage / Info Buttons)
        buildTopBar(rootLayout);

        // 4. Frosted Glass Visual Modal Layer (for BG / Storage / Info sheets)
        modalLayer = new FrameLayout(this);
        modalLayer.setBackgroundColor(0xC805060A);
        modalLayer.setVisibility(View.GONE);
        modalLayer.setClickable(true);
        modalLayer.setFocusable(true);
        modalLayer.setOnClickListener(v -> dismissModalSheet());
        rootLayout.addView(modalLayer, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        setContentView(rootLayout);
    }

    private void buildCarouselMode(FrameLayout root) {
        carouselHost = new FrameLayout(this);
        carouselHost.setClipChildren(false);
        carouselHost.setClipToPadding(false);
        root.addView(carouselHost, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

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
                if (selectedIndex == idx) launchSelectedGame();
                else selectGame(idx, true);
            });
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(cardW, cardH, Gravity.CENTER);
            lp.topMargin = dp(8);
            carouselHost.addView(card, lp);
            cards[i] = card;
        }

        carouselDock = new LinearLayout(this);
        carouselDock.setOrientation(LinearLayout.HORIZONTAL);
        carouselDock.setGravity(Gravity.BOTTOM);
        carouselDock.setPadding(dp(4), dp(4), dp(4), dp(2));
        carouselDock.setBackgroundColor(Color.TRANSPARENT);

        LinearLayout infoCol = new LinearLayout(this);
        infoCol.setOrientation(LinearLayout.VERTICAL);

        LinearLayout titleRow = new LinearLayout(this);
        titleRow.setOrientation(LinearLayout.HORIZONTAL);
        titleRow.setGravity(Gravity.CENTER_VERTICAL);

        dockTitleView = new TextView(this);
        dockTitleView.setTextSize(20);
        dockTitleView.setLetterSpacing(0.06f);
        dockTitleView.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        dockTitleView.setTextColor(Color.WHITE);
        dockTitleView.setShadowLayer(8f, 0f, 2f, 0xF0000000);
        titleRow.addView(dockTitleView);

        dockSubtitleView = new TextView(this);
        dockSubtitleView.setTextSize(12);
        dockSubtitleView.setTextColor(0xD8CBD5E1);
        dockSubtitleView.setShadowLayer(6f, 0f, 2f, 0xE6000000);
        LinearLayout.LayoutParams subLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        subLp.leftMargin = dp(8);
        titleRow.addView(dockSubtitleView, subLp);

        dockStatusBadge = new TextView(this);
        dockStatusBadge.setTextSize(9);
        dockStatusBadge.setLetterSpacing(0.10f);
        dockStatusBadge.setTypeface(Typeface.DEFAULT_BOLD);
        dockStatusBadge.setPadding(dp(8), dp(3), dp(8), dp(3));
        LinearLayout.LayoutParams badgeLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        badgeLp.leftMargin = dp(10);
        titleRow.addView(dockStatusBadge, badgeLp);

        infoCol.addView(titleRow);
        carouselDock.addView(infoCol, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        dockPlayButton = new TextView(this);
        dockPlayButton.setText("▶   PLAY");
        dockPlayButton.setTextSize(13);
        dockPlayButton.setLetterSpacing(0.14f);
        dockPlayButton.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        dockPlayButton.setTextColor(Color.WHITE);
        dockPlayButton.setGravity(Gravity.CENTER);
        dockPlayButton.setPadding(dp(26), dp(11), dp(26), dp(11));
        dockPlayButton.setOnClickListener(v -> launchSelectedGame());
        carouselDock.addView(dockPlayButton, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        FrameLayout.LayoutParams dockLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM);
        dockLp.leftMargin = dp(24);
        dockLp.rightMargin = dp(24);
        dockLp.bottomMargin = dp(16);
        root.addView(carouselDock, dockLp);
    }

    private void buildVerticalMode(FrameLayout root) {
        verticalHost = new LinearLayout(this);
        verticalHost.setOrientation(LinearLayout.HORIZONTAL);
        verticalHost.setGravity(Gravity.CENTER_VERTICAL);
        verticalHost.setPadding(dp(26), dp(56), dp(22), dp(18));
        verticalHost.setVisibility(View.GONE);

        // LEFT: Cinematic Featured Hero Showcase
        LinearLayout leftHero = new LinearLayout(this);
        leftHero.setOrientation(LinearLayout.VERTICAL);
        leftHero.setGravity(Gravity.BOTTOM | Gravity.START);
        leftHero.setPadding(dp(4), dp(8), dp(24), dp(10));

        // Emblem + Platform tag row
        LinearLayout metaRow = new LinearLayout(this);
        metaRow.setOrientation(LinearLayout.HORIZONTAL);
        metaRow.setGravity(Gravity.CENTER_VERTICAL);

        heroNumeralBadge = new TextView(this);
        heroNumeralBadge.setTextSize(11);
        heroNumeralBadge.setLetterSpacing(0.14f);
        heroNumeralBadge.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        heroNumeralBadge.setTextColor(Color.WHITE);
        heroNumeralBadge.setPadding(dp(10), dp(4), dp(10), dp(4));
        heroNumeralBadge.setBackground(makePillDrawable(0xFFDC2626, 0x80FCA5A5, 8));
        metaRow.addView(heroNumeralBadge);

        heroPlatformTag = new TextView(this);
        heroPlatformTag.setTextSize(10);
        heroPlatformTag.setLetterSpacing(0.14f);
        heroPlatformTag.setTypeface(Typeface.DEFAULT_BOLD);
        heroPlatformTag.setTextColor(0xD8FCA5A5);
        heroPlatformTag.setShadowLayer(6f, 0f, 1f, 0xCC000000);
        LinearLayout.LayoutParams ptLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        ptLp.leftMargin = dp(10);
        metaRow.addView(heroPlatformTag, ptLp);
        leftHero.addView(metaRow);

        heroTitleView = new TextView(this);
        heroTitleView.setTextSize(30);
        heroTitleView.setLetterSpacing(0.06f);
        heroTitleView.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        heroTitleView.setTextColor(Color.WHITE);
        heroTitleView.setShadowLayer(12f, 0f, 3f, 0xEE000000);
        LinearLayout.LayoutParams htLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        htLp.topMargin = dp(8);
        leftHero.addView(heroTitleView, htLp);

        heroSubtitleView = new TextView(this);
        heroSubtitleView.setTextSize(14);
        heroSubtitleView.setTextColor(0xE0E2E8F0);
        heroSubtitleView.setShadowLayer(8f, 0f, 2f, 0xE6000000);
        LinearLayout.LayoutParams hsLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        hsLp.topMargin = dp(2);
        leftHero.addView(heroSubtitleView, hsLp);

        // Feature chips row
        heroChipsRow = new LinearLayout(this);
        heroChipsRow.setOrientation(LinearLayout.HORIZONTAL);
        heroChipsRow.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams chipsLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        chipsLp.topMargin = dp(12);
        leftHero.addView(heroChipsRow, chipsLp);

        // Live ISO status pill
        heroIsoPill = new TextView(this);
        heroIsoPill.setTextSize(10);
        heroIsoPill.setLetterSpacing(0.08f);
        heroIsoPill.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        heroIsoPill.setPadding(dp(11), dp(5), dp(11), dp(5));
        heroIsoPill.setOnClickListener(v -> showStorageSheet());
        LinearLayout.LayoutParams isoLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        isoLp.topMargin = dp(12);
        leftHero.addView(heroIsoPill, isoLp);

        // Primary CTA PLAY button
        heroPlayButton = new TextView(this);
        heroPlayButton.setText("▶   PLAY GAME");
        heroPlayButton.setTextSize(13);
        heroPlayButton.setLetterSpacing(0.15f);
        heroPlayButton.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        heroPlayButton.setTextColor(Color.WHITE);
        heroPlayButton.setGravity(Gravity.CENTER);
        heroPlayButton.setPadding(dp(30), dp(12), dp(30), dp(12));
        heroPlayButton.setOnClickListener(v -> launchSelectedGame());
        LinearLayout.LayoutParams hpLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        hpLp.topMargin = dp(16);
        leftHero.addView(heroPlayButton, hpLp);

        LinearLayout.LayoutParams leftLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 0.56f);
        verticalHost.addView(leftHero, leftLp);

        // RIGHT: Vertical Scrollable Game Banner List (stacked top-to-bottom on the right!)
        ScrollView rightScroll = new ScrollView(this);
        rightScroll.setVerticalScrollBarEnabled(false);
        rightScroll.setOverScrollMode(View.OVER_SCROLL_NEVER);

        rightScroll.setFillViewport(true);
        LinearLayout rightList = new LinearLayout(this);
        rightList.setOrientation(LinearLayout.VERTICAL);
        rightList.setGravity(Gravity.CENTER_VERTICAL);
        rightList.setPadding(dp(4), dp(4), dp(4), dp(4));

        for (int i = 0; i < games.length; i++) {
            final int idx = i;
            GameEntry g = games[i];

            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(dp(8), dp(8), dp(12), dp(8));
            row.setBackground(makeVerticalCardDrawable(false));
            row.setOnClickListener(v -> {
                if (selectedIndex == idx) launchSelectedGame();
                else selectGame(idx, true);
            });

            // Left active crimson accent stripe
            View accentBar = new View(this);
            accentBar.setBackground(makePillDrawable(0xFFEF4444, 0x00000000, 4));
            LinearLayout.LayoutParams abLp = new LinearLayout.LayoutParams(dp(4), dp(54));
            abLp.rightMargin = dp(9);
            row.addView(accentBar, abLp);
            vRowAccentBars[i] = accentBar;

            // Poster thumbnail (rounded crop)
            ImageView thumb = new ImageView(this);
            thumb.setScaleType(ImageView.ScaleType.CENTER_CROP);
            if (g.posterBitmap != null) thumb.setImageBitmap(g.posterBitmap);
            thumb.setClipToOutline(true);
            thumb.setOutlineProvider(new ViewOutlineProvider() {
                @Override
                public void getOutline(View view, Outline outline) {
                    outline.setRoundRect(0, 0, view.getWidth(), view.getHeight(), dp(9));
                }
            });
            LinearLayout.LayoutParams thLp = new LinearLayout.LayoutParams(dp(54), dp(74));
            thLp.rightMargin = dp(12);
            row.addView(thumb, thLp);
            vRowThumbs[i] = thumb;

            // Text stack
            LinearLayout textCol = new LinearLayout(this);
            textCol.setOrientation(LinearLayout.VERTICAL);

            TextView rTitle = new TextView(this);
            rTitle.setText(g.title);
            rTitle.setTextSize(13);
            rTitle.setLetterSpacing(0.05f);
            rTitle.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
            rTitle.setTextColor(Color.WHITE);
            rTitle.setSingleLine(true);
            rTitle.setEllipsize(TextUtils.TruncateAt.END);
            textCol.addView(rTitle);

            TextView rSub = new TextView(this);
            rSub.setText(g.subtitle);
            rSub.setTextSize(10);
            rSub.setTextColor(0xC8CBD5E1);
            rSub.setSingleLine(true);
            textCol.addView(rSub);

            TextView rStatus = new TextView(this);
            rStatus.setTextSize(9);
            rStatus.setLetterSpacing(0.08f);
            rStatus.setTypeface(Typeface.DEFAULT_BOLD);
            rStatus.setPadding(dp(7), dp(2), dp(7), dp(2));
            LinearLayout.LayoutParams stLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            stLp.topMargin = dp(6);
            textCol.addView(rStatus, stLp);
            vRowStatusBadges[i] = rStatus;

            row.addView(textCol, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

            LinearLayout.LayoutParams rowLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            rowLp.bottomMargin = dp(10);
            rightList.addView(row, rowLp);
            vRowCards[i] = row;
        }

        rightScroll.addView(rightList);
        LinearLayout.LayoutParams rightLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 0.44f);
        verticalHost.addView(rightScroll, rightLp);

        root.addView(verticalHost, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
    }

    private void buildTopBar(FrameLayout root) {
        LinearLayout topBar = new LinearLayout(this);
        topBar.setOrientation(LinearLayout.HORIZONTAL);
        topBar.setGravity(Gravity.CENTER_VERTICAL);
        topBar.setPadding(dp(22), dp(14), dp(22), dp(8));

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

        topBar.addView(brand, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        // Layout Mode switcher pill (Default 3D Carousel <-> Vertical Banner List)
        layoutTogglePill = makeTopPill("⊞  VERTICAL", true, v -> {
            verticalMode = !verticalMode;
            getSharedPreferences(LAUNCHER_PREFS, MODE_PRIVATE).edit()
                    .putBoolean(KEY_LAYOUT_VERTICAL, verticalMode).apply();
            applyLayoutMode(true);
            selectGame(selectedIndex, true);
        });
        topBar.addView(layoutTogglePill);
        topBar.addView(makeHSpacer(8));
        topBar.addView(makeTopPill("◐  BG", false, v -> showBackgroundSheet()));
        topBar.addView(makeHSpacer(8));
        topBar.addView(makeTopPill("▣  STORAGE", false, v -> showStorageSheet()));
        topBar.addView(makeHSpacer(8));
        topBar.addView(makeTopPill("ⓘ  INFO", false, v -> showInfoSheet()));

        root.addView(topBar, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP));
    }

    private View makeHSpacer(int widthDp) {
        View v = new View(this);
        v.setLayoutParams(new LinearLayout.LayoutParams(dp(widthDp), 1));
        return v;
    }

    private TextView makeTopPill(String label, boolean highlight, View.OnClickListener listener) {
        TextView tv = new TextView(this);
        tv.setText(label);
        tv.setTextSize(10);
        tv.setLetterSpacing(0.10f);
        tv.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        tv.setTextColor(highlight ? 0xFFFEE2E2 : 0xECE2E8F0);
        tv.setPadding(dp(12), dp(6), dp(12), dp(6));
        tv.setBackground(makePillDrawable(highlight ? 0xAA3A0E14 : 0xAA0D1017,
                highlight ? 0x88EF4444 : 0x38FFFFFF, 14));
        tv.setOnClickListener(listener);
        return tv;
    }

    private GradientDrawable makePillDrawable(int fillColor, int strokeColor, int radiusDp) {
        GradientDrawable bg = new GradientDrawable();
        bg.setCornerRadius(dp(radiusDp));
        bg.setColor(fillColor);
        if (strokeColor != 0) bg.setStroke(dp(1), strokeColor);
        return bg;
    }

    private GradientDrawable makeVerticalCardDrawable(boolean selected) {
        GradientDrawable gd = new GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT,
                selected ? new int[] {0xE6290C12, 0xD811131B} : new int[] {0xB80C0F16, 0xA8090B10});
        gd.setCornerRadius(dp(14));
        gd.setStroke(selected ? dp(2) : dp(1), selected ? 0xFFEF4444 : 0x2BFFFFFF);
        return gd;
    }

    private GradientDrawable makePlayButtonDrawable(boolean playable) {
        GradientDrawable gd = new GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT,
                playable ? new int[] {0xFFDC2626, 0xFF991B1B} : new int[] {0xFF27272A, 0xFF18181B});
        gd.setCornerRadius(dp(12));
        gd.setStroke(dp(1), playable ? 0x99FCA5A5 : 0x38FFFFFF);
        return gd;
    }

    private void applyLayoutMode(boolean animate) {
        if (layoutTogglePill != null) {
            layoutTogglePill.setText(verticalMode ? "▤  CAROUSEL" : "⊞  VERTICAL");
        }
        if (verticalMode) {
            carouselHost.setVisibility(View.GONE);
            carouselDock.setVisibility(View.GONE);
            verticalHost.setVisibility(View.VISIBLE);
            if (animate) {
                verticalHost.setAlpha(0f);
                verticalHost.animate().alpha(1f).setDuration(220L).start();
            } else {
                verticalHost.setAlpha(1f);
            }
        } else {
            verticalHost.setVisibility(View.GONE);
            carouselHost.setVisibility(View.VISIBLE);
            carouselDock.setVisibility(View.VISIBLE);
            if (animate) {
                carouselHost.setAlpha(0f);
                carouselHost.animate().alpha(1f).setDuration(220L).start();
            } else {
                carouselHost.setAlpha(1f);
            }
        }
    }

    // =========================================================================
    // Selection & Live ISO Statuses
    // =========================================================================

    private void refreshIsoStatuses() {
        for (int i = 0; i < games.length; i++) {
            GameEntry g = games[i];
            File iso = g.playable ? ProjectStorage.findIsoForGame(this, g.id) : null;
            if (!g.playable) {
                cards[i].setStatus(ReflectedPosterCard.STATUS_COMING_SOON);
            } else {
                cards[i].setStatus(iso != null ? ReflectedPosterCard.STATUS_READY : ReflectedPosterCard.STATUS_NO_ISO);
            }
            if (vRowStatusBadges[i] != null) {
                if (iso != null) {
                    vRowStatusBadges[i].setText("●  READY · " + formatGb(iso.length()));
                    vRowStatusBadges[i].setTextColor(0xFF86EFAC);
                    vRowStatusBadges[i].setBackground(makePillDrawable(0x3816A34A, 0x6622C55E, 8));
                } else {
                    vRowStatusBadges[i].setText("●  ISO MISSING");
                    vRowStatusBadges[i].setTextColor(0xFFFCA5A5);
                    vRowStatusBadges[i].setBackground(makePillDrawable(0x38DC2626, 0x66EF4444, 8));
                }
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

            // Update Vertical Mode row cards
            if (vRowCards[i] != null) {
                vRowCards[i].setBackground(makeVerticalCardDrawable(center));
                vRowAccentBars[i].setVisibility(center ? View.VISIBLE : View.INVISIBLE);
                float vScale = center ? 1.025f : 0.96f;
                float vAlpha = center ? 1.0f : 0.72f;
                if (animate) {
                    vRowCards[i].animate().scaleX(vScale).scaleY(vScale).alpha(vAlpha).setDuration(200L).start();
                } else {
                    vRowCards[i].setScaleX(vScale);
                    vRowCards[i].setScaleY(vScale);
                    vRowCards[i].setAlpha(vAlpha);
                }
            }
        }

        updateSelectedViews();
    }

    private void updateSelectedViews() {
        GameEntry g = games[selectedIndex];
        File iso = g.playable ? ProjectStorage.findIsoForGame(this, g.id) : null;

        // Carousel footer
        dockTitleView.setText(g.title);
        dockSubtitleView.setText(g.subtitle);
        if (iso != null) {
            dockStatusBadge.setText("● READY · " + formatGb(iso.length()));
            dockStatusBadge.setTextColor(0xFF86EFAC);
            dockStatusBadge.setBackground(makePillDrawable(0x4416A34A, 0x7722C55E, 10));
        } else {
            dockStatusBadge.setText("● NO ISO");
            dockStatusBadge.setTextColor(0xFFFCA5A5);
            dockStatusBadge.setBackground(makePillDrawable(0x44DC2626, 0x77EF4444, 10));
        }
        dockPlayButton.setText(g.playable ? "▶   PLAY" : "COMING SOON");
        dockPlayButton.setBackground(makePlayButtonDrawable(g.playable));

        // Vertical mode left hero
        heroNumeralBadge.setText("SH " + g.numeral);
        heroPlatformTag.setText(g.platformTag);
        heroTitleView.setText(g.title);
        heroSubtitleView.setText(g.subtitle);
        heroPlayButton.setText(g.playable ? "▶   PLAY GAME" : "COMING SOON");
        heroPlayButton.setBackground(makePlayButtonDrawable(g.playable));

        heroChipsRow.removeAllViews();
        for (String chip : g.featureChips) {
            TextView tv = new TextView(this);
            tv.setText(chip);
            tv.setTextSize(9);
            tv.setLetterSpacing(0.08f);
            tv.setTypeface(Typeface.DEFAULT_BOLD);
            tv.setTextColor(0xE8F1F5F9);
            tv.setPadding(dp(9), dp(4), dp(9), dp(4));
            tv.setBackground(makePillDrawable(0xA80E121B, 0x35FFFFFF, 8));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.rightMargin = dp(6);
            heroChipsRow.addView(tv, lp);
        }

        if (iso != null) {
            heroIsoPill.setText("●  ISO READY  ·  " + iso.getName() + " (" + formatGb(iso.length()) + ")");
            heroIsoPill.setTextColor(0xFF86EFAC);
            heroIsoPill.setBackground(makePillDrawable(0x5514532D, 0x8822C55E, 10));
        } else {
            heroIsoPill.setText("●  ISO MISSING  ·  Tap to view /SilentHillCollection/");
            heroIsoPill.setTextColor(0xFFFCA5A5);
            heroIsoPill.setBackground(makePillDrawable(0x557F1D1D, 0x88EF4444, 10));
        }
    }

    // =========================================================================
    // Rich Frosted-Glass Visual Modal Sheets (BG / STORAGE / INFO)
    // =========================================================================

    private LinearLayout openModalCard(String badge, String title, String subtitle) {
        modalLayer.removeAllViews();
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(20), dp(16), dp(20), dp(16));
        card.setBackground(makeModalCardDrawable());
        card.setClickable(true);

        // Header bar
        LinearLayout hdr = new LinearLayout(this);
        hdr.setOrientation(LinearLayout.HORIZONTAL);
        hdr.setGravity(Gravity.CENTER_VERTICAL);

        LinearLayout titleStack = new LinearLayout(this);
        titleStack.setOrientation(LinearLayout.VERTICAL);

        TextView b = new TextView(this);
        b.setText(badge);
        b.setTextSize(9);
        b.setLetterSpacing(0.18f);
        b.setTypeface(Typeface.DEFAULT_BOLD);
        b.setTextColor(0xFFFCA5A5);
        titleStack.addView(b);

        TextView t = new TextView(this);
        t.setText(title);
        t.setTextSize(17);
        t.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        t.setTextColor(Color.WHITE);
        titleStack.addView(t);

        if (subtitle != null && !subtitle.isEmpty()) {
            TextView s = new TextView(this);
            s.setText(subtitle);
            s.setTextSize(10);
            s.setTextColor(0xB894A3B8);
            titleStack.addView(s);
        }
        hdr.addView(titleStack, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        TextView closeBtn = new TextView(this);
        closeBtn.setText("✕");
        closeBtn.setTextSize(13);
        closeBtn.setTypeface(Typeface.DEFAULT_BOLD);
        closeBtn.setTextColor(0xFFE2E8F0);
        closeBtn.setGravity(Gravity.CENTER);
        closeBtn.setBackground(makePillDrawable(0x991E2430, 0x33FFFFFF, 16));
        closeBtn.setOnClickListener(v -> dismissModalSheet());
        hdr.addView(closeBtn, new LinearLayout.LayoutParams(dp(32), dp(32)));

        card.addView(hdr);

        View divider = new View(this);
        divider.setBackgroundColor(0x22FFFFFF);
        LinearLayout.LayoutParams divLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(1));
        divLp.topMargin = dp(10);
        divLp.bottomMargin = dp(12);
        card.addView(divider, divLp);

        ScrollView scroller = new ScrollView(this);
        scroller.setVerticalScrollBarEnabled(false);
        LinearLayout body = new LinearLayout(this);
        body.setOrientation(LinearLayout.VERTICAL);
        scroller.addView(body);
        card.addView(scroller, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        int screenW = getResources().getDisplayMetrics().widthPixels;
        int screenH = getResources().getDisplayMetrics().heightPixels;
        int maxW = Math.min(dp(520), Math.round(screenW * 0.78f));
        int maxH = Math.min(dp(336), Math.round(screenH * 0.88f));
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(maxW, maxH, Gravity.CENTER);
        modalLayer.addView(card, lp);
        modalLayer.setVisibility(View.VISIBLE);
        modalLayer.setAlpha(0f);
        modalLayer.animate().alpha(1f).setDuration(180L).start();
        return body;
    }

    private void dismissModalSheet() {
        if (modalLayer == null || modalLayer.getVisibility() != View.VISIBLE) return;
        modalLayer.animate().alpha(0f).setDuration(140L).withEndAction(() -> {
            modalLayer.setVisibility(View.GONE);
            modalLayer.removeAllViews();
        }).start();
    }

    private GradientDrawable makeModalCardDrawable() {
        GradientDrawable gd = new GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] {0xF511131B, 0xF8090A0F});
        gd.setCornerRadius(dp(18));
        gd.setStroke(dp(1), 0x55EF4444);
        return gd;
    }

    private void showBackgroundSheet() {
        SharedPreferences sp = getSharedPreferences(LAUNCHER_PREFS, MODE_PRIVATE);
        String type = sp.getString("type", "");
        String activeModeLabel = "video".equals(type) ? "VIDEO LOOP"
                : ("image".equals(type) ? "GAMBAR KUSTOM" : "DEFAULT");

        LinearLayout body = openModalCard("TAMPILAN", "Latar Belakang Launcher",
                "Pilih gambar wallpaper atau video MP4 pendek untuk latar menu utama");

        // Top Visual Preview Banner
        FrameLayout previewBox = new FrameLayout(this);
        previewBox.setBackground(makePillDrawable(0xFF0A0C12, 0x44FFFFFF, 12));
        previewBox.setClipToOutline(true);
        previewBox.setOutlineProvider(new ViewOutlineProvider() {
            @Override
            public void getOutline(View view, Outline outline) {
                outline.setRoundRect(0, 0, view.getWidth(), view.getHeight(), dp(12));
            }
        });

        ImageView previewImg = new ImageView(this);
        previewImg.setScaleType(ImageView.ScaleType.CENTER_CROP);
        Bitmap previewBmp = customBgBitmap != null ? customBgBitmap : games[selectedIndex].posterBitmap;
        if (previewBmp != null) previewImg.setImageBitmap(previewBmp);
        previewBox.addView(previewImg, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        View scrim = new View(this);
        scrim.setBackgroundColor(0x55000000);
        previewBox.addView(scrim, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        TextView modeChip = new TextView(this);
        modeChip.setText("●  AKTIF: " + activeModeLabel);
        modeChip.setTextSize(9);
        modeChip.setLetterSpacing(0.10f);
        modeChip.setTypeface(Typeface.DEFAULT_BOLD);
        modeChip.setTextColor(Color.WHITE);
        modeChip.setPadding(dp(10), dp(4), dp(10), dp(4));
        modeChip.setBackground(makePillDrawable(0xCCDC2626, 0x80FCA5A5, 10));
        FrameLayout.LayoutParams mcLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM | Gravity.START);
        mcLp.leftMargin = dp(10);
        mcLp.bottomMargin = dp(10);
        previewBox.addView(modeChip, mcLp);

        LinearLayout.LayoutParams pbLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(108));
        pbLp.bottomMargin = dp(12);
        body.addView(previewBox, pbLp);

        // Visual Action Tiles Row
        LinearLayout actionsRow = new LinearLayout(this);
        actionsRow.setOrientation(LinearLayout.HORIZONTAL);
        actionsRow.addView(makeActionTile("🖼", "Pilih Gambar", "JPG · PNG · WebP", true, v -> {
            dismissModalSheet();
            launchFilePicker("image/*", REQ_PICK_BG_IMAGE);
        }), new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        actionsRow.addView(makeHSpacer(8));
        actionsRow.addView(makeActionTile("▶", "Pilih Video", "MP4 · WebM (≤80 MB)", true, v -> {
            dismissModalSheet();
            launchFilePicker("video/*", REQ_PICK_BG_VIDEO);
        }), new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        actionsRow.addView(makeHSpacer(8));
        actionsRow.addView(makeActionTile("↺", "Reset Default", "Kembali ke bawaan", false, v -> {
            clearCustomBackground();
            dismissModalSheet();
            Toast.makeText(this, "Latar belakang dikembalikan ke default", Toast.LENGTH_SHORT).show();
        }), new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        body.addView(actionsRow);
    }

    private LinearLayout makeActionTile(String icon, String title, String sub, boolean accent, View.OnClickListener click) {
        LinearLayout tile = new LinearLayout(this);
        tile.setOrientation(LinearLayout.VERTICAL);
        tile.setGravity(Gravity.CENTER_HORIZONTAL);
        tile.setPadding(dp(10), dp(12), dp(10), dp(12));
        tile.setBackground(makePillDrawable(accent ? 0xCC1A1219 : 0xCC12151E,
                accent ? 0x66EF4444 : 0x2EFFFFFF, 12));
        tile.setOnClickListener(click);

        TextView ic = new TextView(this);
        ic.setText(icon);
        ic.setTextSize(18);
        ic.setTextColor(accent ? 0xFFFCA5A5 : 0xFFE2E8F0);
        tile.addView(ic);

        TextView t = new TextView(this);
        t.setText(title);
        t.setTextSize(12);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setTextColor(Color.WHITE);
        LinearLayout.LayoutParams tLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        tLp.topMargin = dp(4);
        tile.addView(t, tLp);

        TextView s = new TextView(this);
        s.setText(sub);
        s.setTextSize(9);
        s.setTextColor(0xA894A3B8);
        s.setGravity(Gravity.CENTER);
        tile.addView(s);
        return tile;
    }

    private void showStorageSheet() {
        boolean permOk = ProjectStorage.hasAllFilesAccess(this);
        LinearLayout body = openModalCard("PENYIMPANAN", "Lokasi File Game (ISO)",
                "Letakkan file ISO game di folder utama berikut agar terdeteksi otomatis");

        // Folder Path & Permission Card
        LinearLayout pathCard = new LinearLayout(this);
        pathCard.setOrientation(LinearLayout.HORIZONTAL);
        pathCard.setGravity(Gravity.CENTER_VERTICAL);
        pathCard.setPadding(dp(12), dp(10), dp(12), dp(10));
        pathCard.setBackground(makePillDrawable(0xCC121620, permOk ? 0x5522C55E : 0x77EF4444, 12));

        LinearLayout pCol = new LinearLayout(this);
        pCol.setOrientation(LinearLayout.VERTICAL);

        TextView pLabel = new TextView(this);
        pLabel.setText(permOk ? "●  AKSES PENYIMPANAN AKTIF" : "●  IZIN PENYIMPANAN DIPERLUKAN");
        pLabel.setTextSize(9);
        pLabel.setLetterSpacing(0.10f);
        pLabel.setTypeface(Typeface.DEFAULT_BOLD);
        pLabel.setTextColor(permOk ? 0xFF86EFAC : 0xFFFCA5A5);
        pCol.addView(pLabel);

        TextView pVal = new TextView(this);
        pVal.setText(ProjectStorage.COLLECTION_ROOT_DIR + "/");
        pVal.setTextSize(10);
        pVal.setTypeface(Typeface.MONOSPACE);
        pVal.setTextColor(Color.WHITE);
        pCol.addView(pVal);
        pathCard.addView(pCol, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        if (!permOk) {
            TextView grantBtn = new TextView(this);
            grantBtn.setText("IZINKAN");
            grantBtn.setTextSize(10);
            grantBtn.setTypeface(Typeface.DEFAULT_BOLD);
            grantBtn.setTextColor(Color.WHITE);
            grantBtn.setPadding(dp(12), dp(6), dp(12), dp(6));
            grantBtn.setBackground(makePlayButtonDrawable(true));
            grantBtn.setOnClickListener(v -> {
                waitingForStorage = true;
                ProjectStorage.requestAllFilesAccess(this);
            });
            pathCard.addView(grantBtn);
        }

        LinearLayout.LayoutParams pcLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        pcLp.bottomMargin = dp(10);
        body.addView(pathCard, pcLp);

        // Per-Game Visual Status Cards
        for (GameEntry g : games) {
            File iso = ProjectStorage.findIsoForGame(this, g.id);
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(dp(10), dp(8), dp(12), dp(8));
            row.setBackground(makePillDrawable(0xB80E1118, iso != null ? 0x4422C55E : 0x33FFFFFF, 11));

            ImageView mini = new ImageView(this);
            mini.setScaleType(ImageView.ScaleType.CENTER_CROP);
            if (g.posterBitmap != null) mini.setImageBitmap(g.posterBitmap);
            mini.setClipToOutline(true);
            mini.setOutlineProvider(new ViewOutlineProvider() {
                @Override
                public void getOutline(View view, Outline outline) {
                    outline.setRoundRect(0, 0, view.getWidth(), view.getHeight(), dp(6));
                }
            });
            LinearLayout.LayoutParams mLp = new LinearLayout.LayoutParams(dp(34), dp(44));
            mLp.rightMargin = dp(10);
            row.addView(mini, mLp);

            LinearLayout info = new LinearLayout(this);
            info.setOrientation(LinearLayout.VERTICAL);

            TextView gt = new TextView(this);
            gt.setText(g.title + " — " + g.subtitle);
            gt.setTextSize(11);
            gt.setTypeface(Typeface.DEFAULT_BOLD);
            gt.setTextColor(Color.WHITE);
            info.addView(gt);

            TextView gd = new TextView(this);
            gd.setText(iso != null ? (iso.getName() + "  ·  " + formatGb(iso.length()))
                    : ("Belum ditemukan · Salin ISO ke /SilentHillCollection/"));
            gd.setTextSize(9);
            gd.setTypeface(Typeface.MONOSPACE);
            gd.setTextColor(iso != null ? 0xFF86EFAC : 0xFFA1A1AA);
            gd.setSingleLine(true);
            gd.setEllipsize(TextUtils.TruncateAt.MIDDLE);
            info.addView(gd);

            row.addView(info, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

            TextView pill = new TextView(this);
            pill.setText(iso != null ? "SIAP" : "KOSONG");
            pill.setTextSize(9);
            pill.setTypeface(Typeface.DEFAULT_BOLD);
            pill.setTextColor(iso != null ? 0xFF86EFAC : 0xFFFCA5A5);
            pill.setPadding(dp(8), dp(3), dp(8), dp(3));
            pill.setBackground(makePillDrawable(iso != null ? 0x3816A34A : 0x38DC2626,
                    iso != null ? 0x6622C55E : 0x66EF4444, 8));
            row.addView(pill);

            LinearLayout.LayoutParams rLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            rLp.bottomMargin = dp(7);
            body.addView(row, rLp);
        }

        // Bottom Rescan CTA
        TextView rescan = new TextView(this);
        rescan.setText("↻   PINDAI ULANG PENYIMPANAN");
        rescan.setTextSize(11);
        rescan.setLetterSpacing(0.10f);
        rescan.setTypeface(Typeface.DEFAULT_BOLD);
        rescan.setTextColor(Color.WHITE);
        rescan.setGravity(Gravity.CENTER);
        rescan.setPadding(dp(16), dp(10), dp(16), dp(10));
        rescan.setBackground(makePlayButtonDrawable(true));
        rescan.setOnClickListener(v -> {
            refreshIsoStatuses();
            updateSelectedViews();
            showStorageSheet();
            Toast.makeText(this, "Penyimpanan dipindai ulang", Toast.LENGTH_SHORT).show();
        });
        LinearLayout.LayoutParams rsLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        rsLp.topMargin = dp(4);
        body.addView(rescan, rsLp);
    }

    private void showInfoSheet() {
        LinearLayout body = openModalCard("TENTANG APLIKASI", "Silent Hill Collection",
                "Porting Native ARM64 Android · Vulkan 1.1+ · 3 Game dalam 1 Aplikasi");

        LinearLayout grid = new LinearLayout(this);
        grid.setOrientation(LinearLayout.HORIZONTAL);
        grid.addView(makeInfoTile("SH 2", "Restless Dreams", "60 FPS · Free OTS TPP"),
                new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        grid.addView(makeHSpacer(8));
        grid.addView(makeInfoTile("SH 3", "Heather's Nightmare", "Native Recomp · Vulkan"),
                new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        grid.addView(makeHSpacer(8));
        grid.addView(makeInfoTile("SH 4", "The Room", "60 FPS · Room 302 Look"),
                new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        LinearLayout.LayoutParams gLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        gLp.bottomMargin = dp(10);
        body.addView(grid, gLp);

        LinearLayout featCard = new LinearLayout(this);
        featCard.setOrientation(LinearLayout.VERTICAL);
        featCard.setPadding(dp(14), dp(10), dp(14), dp(10));
        featCard.setBackground(makePillDrawable(0xB80E1118, 0x2EFFFFFF, 12));

        String[] feats = new String[] {
                "✦  2 Mode Launcher: Carousel 3D & Daftar Banner Vertikal",
                "✦  Kontrol Layar Khusus Tiap Game + Dukungan Penuh Gamepad",
                "✦  Mesin Native ARM64 Vulkan + Optimasi PGO & Frame Pacing Halus",
                "✦  Latar Belakang Gambar/Video Kustom & Save Data Terpisah per Game"
        };
        for (String line : feats) {
            TextView tv = new TextView(this);
            tv.setText(line);
            tv.setTextSize(10);
            tv.setTextColor(0xDCE2E8F0);
            tv.setPadding(0, dp(3), 0, dp(3));
            featCard.addView(tv);
        }
        body.addView(featCard);
    }

    private LinearLayout makeInfoTile(String code, String sub, String detail) {
        LinearLayout tile = new LinearLayout(this);
        tile.setOrientation(LinearLayout.VERTICAL);
        tile.setPadding(dp(10), dp(10), dp(10), dp(10));
        tile.setBackground(makePillDrawable(0xCC14111A, 0x55EF4444, 11));

        TextView c = new TextView(this);
        c.setText(code);
        c.setTextSize(15);
        c.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        c.setTextColor(0xFFFCA5A5);
        tile.addView(c);

        TextView s = new TextView(this);
        s.setText(sub);
        s.setTextSize(10);
        s.setTypeface(Typeface.DEFAULT_BOLD);
        s.setTextColor(Color.WHITE);
        tile.addView(s);

        TextView d = new TextView(this);
        d.setText(detail);
        d.setTextSize(9);
        d.setTextColor(0xB094A3B8);
        tile.addView(d);
        return tile;
    }

    // =========================================================================
    // Launch, Permissions & Background Media Handling
    // =========================================================================

    private void launchSelectedGame() {
        GameEntry g = games[selectedIndex];
        if (!g.playable || g.activityClass == null) {
            Toast.makeText(this, g.title + " — Coming Soon", Toast.LENGTH_SHORT).show();
            return;
        }
        if (!ProjectStorage.hasAllFilesAccess(this)) {
            showStoragePermissionDialog();
            return;
        }
        File iso = ProjectStorage.findIsoForGame(this, g.id);
        if (iso == null) {
            showStorageSheet();
            Toast.makeText(this, g.title + " ISO belum ditemukan", Toast.LENGTH_SHORT).show();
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
                SharedPreferences sp = getSharedPreferences(LAUNCHER_PREFS, MODE_PRIVATE);
                sp.edit().putString("type", "image").putString("path", out.getAbsolutePath()).apply();
                applySavedCustomBackground();
                Toast.makeText(this, "Background gambar diterapkan!", Toast.LENGTH_SHORT).show();
            } else {
                Toast.makeText(this, "Gagal memuat gambar background", Toast.LENGTH_SHORT).show();
            }
        } else if (requestCode == REQ_PICK_BG_VIDEO) {
            File out = new File(getFilesDir(), "custom_launcher_bg.mp4");
            if (copyUriToFile(uri, out, 80L * 1024L * 1024L)) {
                SharedPreferences sp = getSharedPreferences(LAUNCHER_PREFS, MODE_PRIVATE);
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
        getSharedPreferences(LAUNCHER_PREFS, MODE_PRIVATE).edit()
                .remove("type").remove("path").apply();
        if (backdropView != null) {
            backdropView.setVideoBackgroundActive(false);
            Bitmap defBg = loadDefaultLauncherBackground();
            customBgBitmap = defBg;
            backdropView.setCustomBackground(defBg);
        }
    }

    private void applySavedCustomBackground() {
        if (backdropView == null) return;
        SharedPreferences sp = getSharedPreferences(LAUNCHER_PREFS, MODE_PRIVATE);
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
        if (videoAspect > viewAspect) scaleX = videoAspect / viewAspect;
        else scaleY = viewAspect / videoAspect;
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

    // =========================================================================
    // Touch Swipe & Physical Gamepad Navigation
    // =========================================================================

    @Override
    public boolean dispatchTouchEvent(MotionEvent ev) {
        if (modalLayer != null && modalLayer.getVisibility() == View.VISIBLE) {
            return super.dispatchTouchEvent(ev);
        }
        if (!verticalMode) {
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
                            if (dx < 0 && selectedIndex < games.length - 1) selectGame(selectedIndex + 1, true);
                            else if (dx > 0 && selectedIndex > 0) selectGame(selectedIndex - 1, true);
                        }
                    }
                    break;
            }
        }
        return super.dispatchTouchEvent(ev);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getAction() == KeyEvent.ACTION_DOWN) {
            int code = event.getKeyCode();
            if (modalLayer != null && modalLayer.getVisibility() == View.VISIBLE) {
                if (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_BUTTON_B) {
                    dismissModalSheet();
                    return true;
                }
                return super.dispatchKeyEvent(event);
            }
            boolean prev = (!verticalMode && (code == KeyEvent.KEYCODE_DPAD_LEFT || code == KeyEvent.KEYCODE_BUTTON_L1))
                    || (verticalMode && (code == KeyEvent.KEYCODE_DPAD_UP || code == KeyEvent.KEYCODE_BUTTON_L1));
            boolean next = (!verticalMode && (code == KeyEvent.KEYCODE_DPAD_RIGHT || code == KeyEvent.KEYCODE_BUTTON_R1))
                    || (verticalMode && (code == KeyEvent.KEYCODE_DPAD_DOWN || code == KeyEvent.KEYCODE_BUTTON_R1));
            if (prev) {
                if (selectedIndex > 0) selectGame(selectedIndex - 1, true);
                return true;
            }
            if (next) {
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

    private static String formatGb(long bytes) {
        return String.format(Locale.US, "%.1f GB", bytes / (1024.0 * 1024.0 * 1024.0));
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }
}
