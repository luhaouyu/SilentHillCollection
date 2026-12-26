package com.shcollection.port;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Matrix;
import android.graphics.Outline;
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

/**
 * Silent Hill Collection — Ultra-Minimalist Launcher (Silent Hill 2 · 3 · 4).
 * Pure poster showcase, crisp title only, single small (?) Help button in top-right corner.
 */
public final class LauncherActivity extends Activity {

    private static final class GameEntry {
        final String id;
        final String title;
        final String posterAsset;
        final int accentColor;
        final int mistColor;
        final Class<? extends Activity> activityClass;
        Bitmap posterBitmap;

        GameEntry(String id, String title, String posterAsset, int accentColor, int mistColor,
                  Class<? extends Activity> activityClass) {
            this.id = id;
            this.title = title;
            this.posterAsset = posterAsset;
            this.accentColor = accentColor;
            this.mistColor = mistColor;
            this.activityClass = activityClass;
        }
    }

    private final GameEntry[] games = new GameEntry[] {
            new GameEntry(ProjectStorage.GAME_SH2, "SILENT HILL 2",
                    "posters/poster_sh2.jpg", 0xFFDC2626, 0xFF214246, Sh2GameActivity.class),
            new GameEntry(ProjectStorage.GAME_SH3, "SILENT HILL 3",
                    "posters/poster_sh3.jpg", 0xFFB91C1C, 0xFF5A161E, Sh3GameActivity.class),
            new GameEntry(ProjectStorage.GAME_SH4, "SILENT HILL 4",
                    "posters/poster_sh4.jpg", 0xFFDC2626, 0xFF542218, Sh4GameActivity.class),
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

    // Mode 0: Default 3D Carousel
    private FrameLayout carouselHost;
    private LinearLayout carouselDock;
    private final ReflectedPosterCard[] cards = new ReflectedPosterCard[3];
    private TextView dockTitleView;
    private TextView dockPlayButton;

    // Mode 1: Vertical List (Left Title + Play, Right Vertical Posters)
    private LinearLayout verticalHost;
    private TextView heroTitleView;
    private TextView heroPlayButton;
    private final LinearLayout[] vRowCards = new LinearLayout[3];
    private final View[] vRowAccentBars = new View[3];
    private final ImageView[] vRowThumbs = new ImageView[3];
    private final TextView[] vRowTitles = new TextView[3];

    private AlertDialog permissionDialog;
    private AlertDialog helpDialog;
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
        applyLayoutMode();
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
            cards[i].configure(games[i].posterBitmap, "", games[i].accentColor, ReflectedPosterCard.STATUS_READY);
            if (vRowThumbs[i] != null && games[i].posterBitmap != null) {
                vRowThumbs[i].setImageBitmap(games[i].posterBitmap);
            }
        }
        backdropView.setTheme(games[selectedIndex].posterBitmap, games[selectedIndex].mistColor);
        applySavedCustomBackground();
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
    // Minimalist UI Construction
    // =========================================================================

    private void buildUi() {
        rootLayout = new FrameLayout(this);
        rootLayout.setBackgroundColor(0xFF06070A);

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
                return true;
            }
            @Override
            public void onSurfaceTextureUpdated(SurfaceTexture surface) {}
        });
        rootLayout.addView(videoBgView, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        backdropView = new CollectionBackdropView(this);
        rootLayout.addView(backdropView, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        // 1. Default 3D Carousel Mode
        buildCarouselMode();

        // 2. Minimal Vertical List Mode
        buildVerticalMode();

        // 3. Minimal top-right corner controls: small BG + (?) Help circles (zero bar clutter)
        LinearLayout cornerRow = new LinearLayout(this);
        cornerRow.setOrientation(LinearLayout.HORIZONTAL);
        cornerRow.setGravity(Gravity.CENTER_VERTICAL);

        TextView bgBtn = new TextView(this);
        bgBtn.setText("BG");
        bgBtn.setTextSize(10.5f);
        bgBtn.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        bgBtn.setTextColor(0xD8F8FAFC);
        bgBtn.setGravity(Gravity.CENTER);
        GradientDrawable bgCircle = new GradientDrawable();
        bgCircle.setShape(GradientDrawable.OVAL);
        bgCircle.setColor(0x800B0E14);
        bgCircle.setStroke(dp(1), 0x40FFFFFF);
        bgBtn.setBackground(bgCircle);
        bgBtn.setOnClickListener(v -> showBackgroundPickerMenu());
        LinearLayout.LayoutParams bgLp = new LinearLayout.LayoutParams(dp(34), dp(34));
        bgLp.rightMargin = dp(8);
        cornerRow.addView(bgBtn, bgLp);

        TextView helpBtn = new TextView(this);
        helpBtn.setText("?");
        helpBtn.setTextSize(14f);
        helpBtn.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        helpBtn.setTextColor(0xD8F8FAFC);
        helpBtn.setGravity(Gravity.CENTER);
        GradientDrawable circle = new GradientDrawable();
        circle.setShape(GradientDrawable.OVAL);
        circle.setColor(0x800B0E14);
        circle.setStroke(dp(1), 0x40FFFFFF);
        helpBtn.setBackground(circle);
        helpBtn.setOnClickListener(v -> showHelpDialog());
        cornerRow.addView(helpBtn, new LinearLayout.LayoutParams(dp(34), dp(34)));

        FrameLayout.LayoutParams helpLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.END);
        helpLp.topMargin = dp(14);
        helpLp.rightMargin = dp(16);
        rootLayout.addView(cornerRow, helpLp);

        setContentView(rootLayout);
    }

    private void buildCarouselMode() {
        carouselHost = new FrameLayout(this);
        FrameLayout.LayoutParams hostLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
        hostLp.topMargin = dp(16);
        hostLp.bottomMargin = dp(78);
        rootLayout.addView(carouselHost, hostLp);

        int cardW = dp(146);
        int cardH = dp(246);
        for (int i = 0; i < games.length; i++) {
            final int idx = i;
            ReflectedPosterCard card = new ReflectedPosterCard(this);
            card.configure(games[i].posterBitmap, "", games[i].accentColor, ReflectedPosterCard.STATUS_READY);
            card.setOnClickListener(v -> {
                if (selectedIndex == idx) launchSelectedGame();
                else selectGame(idx, true);
            });
            FrameLayout.LayoutParams clp = new FrameLayout.LayoutParams(cardW, cardH, Gravity.CENTER);
            carouselHost.addView(card, clp);
            cards[i] = card;
        }

        carouselHost.setOnTouchListener((v, ev) -> {
            switch (ev.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    touchDownX = ev.getX();
                    touchDownY = ev.getY();
                    swipeConsumed = false;
                    return false;
                case MotionEvent.ACTION_MOVE:
                    float dx = ev.getX() - touchDownX;
                    float dy = ev.getY() - touchDownY;
                    if (!swipeConsumed && Math.abs(dx) > dp(42) && Math.abs(dx) > Math.abs(dy) * 1.2f) {
                        swipeConsumed = true;
                        int next = selectedIndex + (dx < 0 ? 1 : -1);
                        if (next >= 0 && next < games.length) selectGame(next, true);
                        return true;
                    }
                    return false;
                default:
                    return false;
            }
        });

        // Ultra-clean bottom dock: ONLY "SILENT HILL X" + PLAY button
        carouselDock = new LinearLayout(this);
        carouselDock.setOrientation(LinearLayout.VERTICAL);
        carouselDock.setGravity(Gravity.CENTER_HORIZONTAL);

        dockTitleView = new TextView(this);
        dockTitleView.setTextSize(17f);
        dockTitleView.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        dockTitleView.setTextColor(0xFFF8FAFC);
        dockTitleView.setLetterSpacing(0.16f);
        dockTitleView.setGravity(Gravity.CENTER);
        dockTitleView.setShadowLayer(8f, 0f, 2f, 0xCC000000);
        carouselDock.addView(dockTitleView);

        dockPlayButton = makePlayButton();
        dockPlayButton.setOnClickListener(v -> launchSelectedGame());
        LinearLayout.LayoutParams playLp = new LinearLayout.LayoutParams(dp(140), dp(36));
        playLp.topMargin = dp(8);
        carouselDock.addView(dockPlayButton, playLp);

        FrameLayout.LayoutParams dockLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        dockLp.bottomMargin = dp(18);
        rootLayout.addView(carouselDock, dockLp);
    }

    private void buildVerticalMode() {
        verticalHost = new LinearLayout(this);
        verticalHost.setOrientation(LinearLayout.HORIZONTAL);
        verticalHost.setGravity(Gravity.CENTER_VERTICAL);
        verticalHost.setPadding(dp(28), dp(28), dp(58), dp(22));
        rootLayout.addView(verticalHost, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        // Left: Minimal title + PLAY button
        LinearLayout leftHero = new LinearLayout(this);
        leftHero.setOrientation(LinearLayout.VERTICAL);
        leftHero.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        leftHero.setPadding(dp(8), 0, dp(24), 0);
        verticalHost.addView(leftHero, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1.15f));

        heroTitleView = new TextView(this);
        heroTitleView.setTextSize(28f);
        heroTitleView.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        heroTitleView.setTextColor(0xFFF8FAFC);
        heroTitleView.setLetterSpacing(0.12f);
        heroTitleView.setShadowLayer(10f, 0f, 3f, 0xCC000000);
        leftHero.addView(heroTitleView);

        heroPlayButton = makePlayButton();
        heroPlayButton.setOnClickListener(v -> launchSelectedGame());
        LinearLayout.LayoutParams hPlayLp = new LinearLayout.LayoutParams(dp(148), dp(38));
        hPlayLp.topMargin = dp(16);
        leftHero.addView(heroPlayButton, hPlayLp);

        // Right: Clean vertical game list (thumbnail + "SILENT HILL X" only)
        LinearLayout rightList = new LinearLayout(this);
        rightList.setOrientation(LinearLayout.VERTICAL);
        rightList.setGravity(Gravity.CENTER_VERTICAL);
        verticalHost.addView(rightList, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 0.95f));

        for (int i = 0; i < games.length; i++) {
            final int idx = i;
            GameEntry g = games[i];

            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(dp(8), dp(8), dp(14), dp(8));
            row.setOnClickListener(v -> {
                if (selectedIndex == idx) launchSelectedGame();
                else selectGame(idx, true);
            });

            View accentBar = new View(this);
            GradientDrawable barBg = new GradientDrawable();
            barBg.setCornerRadius(dp(2));
            barBg.setColor(g.accentColor);
            accentBar.setBackground(barBg);
            LinearLayout.LayoutParams barLp = new LinearLayout.LayoutParams(dp(3), dp(52));
            barLp.rightMargin = dp(10);
            row.addView(accentBar, barLp);
            vRowAccentBars[i] = accentBar;

            ImageView thumb = new ImageView(this);
            thumb.setScaleType(ImageView.ScaleType.CENTER_CROP);
            if (g.posterBitmap != null) thumb.setImageBitmap(g.posterBitmap);
            thumb.setOutlineProvider(new ViewOutlineProvider() {
                @Override
                public void getOutline(View view, Outline outline) {
                    outline.setRoundRect(0, 0, view.getWidth(), view.getHeight(), dp(7));
                }
            });
            thumb.setClipToOutline(true);
            LinearLayout.LayoutParams thumbLp = new LinearLayout.LayoutParams(dp(44), dp(62));
            thumbLp.rightMargin = dp(14);
            row.addView(thumb, thumbLp);
            vRowThumbs[i] = thumb;

            TextView title = new TextView(this);
            title.setText(g.title);
            title.setTextSize(14f);
            title.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
            title.setTextColor(0xFFF8FAFC);
            title.setLetterSpacing(0.10f);
            row.addView(title, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            vRowTitles[i] = title;

            LinearLayout.LayoutParams rowLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            rowLp.topMargin = dp(5);
            rowLp.bottomMargin = dp(5);
            rightList.addView(row, rowLp);
            vRowCards[i] = row;
        }
    }

    private TextView makePlayButton() {
        TextView btn = new TextView(this);
        btn.setText("PLAY");
        btn.setTextSize(12.5f);
        btn.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        btn.setTextColor(0xFFF8FAFC);
        btn.setLetterSpacing(0.18f);
        btn.setGravity(Gravity.CENTER);
        GradientDrawable bg = new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT,
                new int[] {0xE0991B1B, 0xE0DC2626});
        bg.setCornerRadius(dp(19));
        bg.setStroke(dp(1), 0x55FCA5A5);
        btn.setBackground(bg);
        return btn;
    }

    private void applyLayoutMode() {
        carouselHost.setVisibility(verticalMode ? View.GONE : View.VISIBLE);
        carouselDock.setVisibility(verticalMode ? View.GONE : View.VISIBLE);
        verticalHost.setVisibility(verticalMode ? View.VISIBLE : View.GONE);
        updateSelectedViews();
    }

    private void selectGame(int index, boolean animate) {
        selectedIndex = Math.max(0, Math.min(games.length - 1, index));
        GameEntry g = games[selectedIndex];
        backdropView.setTheme(g.posterBitmap, g.mistColor);
        updateCarouselPositions(animate);
        updateSelectedViews();
    }

    private void updateCarouselPositions(boolean animate) {
        float spacing = dp(172);
        DecelerateInterpolator interp = new DecelerateInterpolator(1.7f);
        for (int i = 0; i < cards.length; i++) {
            int rel = i - selectedIndex;
            boolean focused = (rel == 0);
            ReflectedPosterCard c = cards[i];
            c.setFocusedCard(focused);

            float tx = rel * spacing;
            float ty = focused ? -dp(4) : dp(10);
            float scale = focused ? 1.06f : 0.84f;
            float alpha = focused ? 1.0f : 0.62f;
            float rotY = -rel * 16f;
            c.setElevation(focused ? dp(12) : dp(2));

            if (animate) {
                c.animate().translationX(tx).translationY(ty).scaleX(scale).scaleY(scale)
                        .alpha(alpha).rotationY(rotY).setDuration(240).setInterpolator(interp).start();
            } else {
                c.setTranslationX(tx);
                c.setTranslationY(ty);
                c.setScaleX(scale);
                c.setScaleY(scale);
                c.setAlpha(alpha);
                c.setRotationY(rotY);
            }
        }
    }

    private void updateSelectedViews() {
        GameEntry g = games[selectedIndex];
        dockTitleView.setText(g.title);
        heroTitleView.setText(g.title);

        for (int i = 0; i < games.length; i++) {
            boolean active = (i == selectedIndex);
            GradientDrawable rowBg = new GradientDrawable();
            rowBg.setCornerRadius(dp(11));
            rowBg.setColor(active ? 0xB812161E : 0x58090B10);
            rowBg.setStroke(dp(1), active ? ((games[i].accentColor & 0x00FFFFFF) | 0xB0000000) : 0x22FFFFFF);
            vRowCards[i].setBackground(rowBg);
            vRowCards[i].setAlpha(active ? 1.0f : 0.72f);
            vRowAccentBars[i].setVisibility(active ? View.VISIBLE : View.INVISIBLE);
            vRowTitles[i].setTextColor(active ? 0xFFF8FAFC : 0xB0CBD5E1);
        }
    }

    // =========================================================================
    // Minimalist (?) Help Dialog (File Placement Guide + Optional BG / Layout)
    // =========================================================================

    private void showHelpDialog() {
        if (helpDialog != null && helpDialog.isShowing()) return;

        ScrollView scroll = new ScrollView(this);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(18), dp(14), dp(18), dp(14));
        GradientDrawable boxBg = new GradientDrawable();
        boxBg.setColor(0xF20D1017);
        boxBg.setCornerRadius(dp(14));
        boxBg.setStroke(dp(1), 0x38FFFFFF);
        scroll.setBackground(boxBg);
        scroll.addView(box);

        TextView head = new TextView(this);
        head.setText("Cara Menaruh File Game");
        head.setTextSize(14f);
        head.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        head.setTextColor(0xFFF8FAFC);
        box.addView(head);

        TextView body = new TextView(this);
        body.setText(
                "\n• SH2 & SH4 (Xbox ISO):\n"
                + "  /storage/emulated/0/SilentHillCollection/\n\n"
                + "• SH3 (PC — sh3.exe + data/):\n"
                + "  /storage/emulated/0/SilentHillCollection/sh3_pc/"
        );
        body.setTextSize(11.5f);
        body.setTextColor(0xFFD1D5DB);
        body.setLineSpacing(dp(1), 1.0f);
        box.addView(body);

        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        actions.setGravity(Gravity.END);
        LinearLayout.LayoutParams actLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        actLp.topMargin = dp(12);
        box.addView(actions, actLp);

        actions.addView(makeSmallActionBtn(verticalMode ? "Carousel" : "List", 0xFF1F2937, v -> {
            verticalMode = !verticalMode;
            getSharedPreferences(LAUNCHER_PREFS, MODE_PRIVATE).edit()
                    .putBoolean(KEY_LAYOUT_VERTICAL, verticalMode).apply();
            applyLayoutMode();
            if (helpDialog != null) helpDialog.dismiss();
        }));

        View sp1 = new View(this);
        actions.addView(sp1, new LinearLayout.LayoutParams(dp(8), 1));

        actions.addView(makeSmallActionBtn("Pilih PNG/MP4", 0xFF1F2937, v -> {
            if (helpDialog != null) helpDialog.dismiss();
            showBackgroundPickerMenu();
        }));

        View sp2 = new View(this);
        actions.addView(sp2, new LinearLayout.LayoutParams(dp(8), 1));

        actions.addView(makeSmallActionBtn("Tutup", 0xFF991B1B, v -> {
            if (helpDialog != null) helpDialog.dismiss();
        }));

        AlertDialog dlg = new AlertDialog.Builder(this).setView(scroll).create();
        if (dlg.getWindow() != null) {
            dlg.getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        }
        dlg.show();
        helpDialog = dlg;
    }

    private void showBackgroundPickerMenu() {
        String[] items = new String[] {"Pilih Gambar (JPG/PNG)", "Pilih Video (MP4)", "Reset Default"};
        new AlertDialog.Builder(this)
                .setTitle("Background Launcher")
                .setItems(items, (d, which) -> {
                    if (which == 0) {
                        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                        i.addCategory(Intent.CATEGORY_OPENABLE);
                        i.setType("image/*");
                        startActivityForResult(i, REQ_PICK_BG_IMAGE);
                    } else if (which == 1) {
                        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                        i.addCategory(Intent.CATEGORY_OPENABLE);
                        i.setType("video/*");
                        startActivityForResult(i, REQ_PICK_BG_VIDEO);
                    } else {
                        clearCustomBackground();
                    }
                })
                .show();
    }

    private TextView makeSmallActionBtn(String label, int fillColor, View.OnClickListener onClick) {
        TextView tv = new TextView(this);
        tv.setText(label);
        tv.setTextSize(11.5f);
        tv.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        tv.setTextColor(0xFFF8FAFC);
        tv.setPadding(dp(12), dp(7), dp(12), dp(7));
        GradientDrawable bg = new GradientDrawable();
        bg.setCornerRadius(dp(8));
        bg.setColor(fillColor);
        bg.setStroke(dp(1), 0x33FFFFFF);
        tv.setBackground(bg);
        tv.setOnClickListener(onClick);
        return tv;
    }

    // =========================================================================
    // Game Launch & Gamepad / Key Navigation
    // =========================================================================

    private void launchSelectedGame() {
        if (!ProjectStorage.hasAllFilesAccess(this)) {
            showStoragePermissionDialog();
            return;
        }
        GameEntry g = games[selectedIndex];
        ProjectStorage.setActiveGame(g.id);
        if (!ProjectStorage.hasUsableIso(this)) {
            Toast.makeText(this, "File " + g.title + " belum ditemukan", Toast.LENGTH_SHORT).show();
            showHelpDialog();
            return;
        }
        Intent intent = new Intent(this, g.activityClass);
        startActivity(intent);
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (keyCode == KeyEvent.KEYCODE_DPAD_LEFT || (!verticalMode && keyCode == KeyEvent.KEYCODE_DPAD_UP)) {
            if (selectedIndex > 0) selectGame(selectedIndex - 1, true);
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_DPAD_RIGHT || (!verticalMode && keyCode == KeyEvent.KEYCODE_DPAD_DOWN)) {
            if (selectedIndex < games.length - 1) selectGame(selectedIndex + 1, true);
            return true;
        }
        if (verticalMode && keyCode == KeyEvent.KEYCODE_DPAD_UP) {
            if (selectedIndex > 0) selectGame(selectedIndex - 1, true);
            return true;
        }
        if (verticalMode && keyCode == KeyEvent.KEYCODE_DPAD_DOWN) {
            if (selectedIndex < games.length - 1) selectGame(selectedIndex + 1, true);
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_BUTTON_A || keyCode == KeyEvent.KEYCODE_ENTER
                || keyCode == KeyEvent.KEYCODE_DPAD_CENTER) {
            launchSelectedGame();
            return true;
        }
        return super.onKeyDown(keyCode, event);
    }

    // =========================================================================
    // Storage Permission & Custom Background Support
    // =========================================================================

    private void showStoragePermissionDialog() {
        if (permissionDialog != null && permissionDialog.isShowing()) return;
        waitingForStorage = true;
        permissionDialog = new AlertDialog.Builder(this)
                .setTitle("Izin Akses Penyimpanan")
                .setMessage("Izinkan akses semua file untuk membaca game di /storage/emulated/0/SilentHillCollection/.")
                .setCancelable(false)
                .setPositiveButton("Izinkan", (d, w) -> ProjectStorage.requestAllFilesAccess(this))
                .show();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        if (requestCode == REQ_PICK_BG_IMAGE) {
            copyCustomBackground(uri, "custom_bg.img", false);
        } else if (requestCode == REQ_PICK_BG_VIDEO) {
            copyCustomBackground(uri, "custom_bg.mp4", true);
        }
    }

    private void copyCustomBackground(Uri uri, String filename, boolean isVideo) {
        try {
            File out = new File(getFilesDir(), filename);
            try (InputStream is = getContentResolver().openInputStream(uri);
                 FileOutputStream os = new FileOutputStream(out)) {
                if (is == null) return;
                byte[] buf = new byte[65536];
                int n;
                while ((n = is.read(buf)) > 0) os.write(buf, 0, n);
            }
            SharedPreferences.Editor ed = getSharedPreferences(LAUNCHER_PREFS, MODE_PRIVATE).edit();
            ed.putString("bg_type", isVideo ? "video" : "image");
            ed.putString("bg_path", out.getAbsolutePath());
            ed.apply();
            applySavedCustomBackground();
        } catch (Throwable e) {
            Toast.makeText(this, "Gagal memuat background", Toast.LENGTH_SHORT).show();
        }
    }

    private void clearCustomBackground() {
        getSharedPreferences(LAUNCHER_PREFS, MODE_PRIVATE).edit()
                .remove("bg_type").remove("bg_path").apply();
        releaseVideoBackground();
        activeVideoPath = null;
        customBgBitmap = null;
        videoBgView.setVisibility(View.GONE);
        backdropView.setCustomBackground(null);
        backdropView.setVideoBackgroundActive(false);
    }

    private void applySavedCustomBackground() {
        SharedPreferences prefs = getSharedPreferences(LAUNCHER_PREFS, MODE_PRIVATE);
        String type = prefs.getString("bg_type", null);
        String path = prefs.getString("bg_path", null);
        if ("video".equals(type) && path != null && new File(path).isFile()) {
            activeVideoPath = path;
            videoBgView.setVisibility(View.VISIBLE);
            backdropView.setCustomBackground(null);
            backdropView.setVideoBackgroundActive(true);
            if (bgVideoSurface != null) startVideoPlayback(path);
            return;
        }
        if ("image".equals(type) && path != null && new File(path).isFile()) {
            loadCustomImageBg(path);
            return;
        }
        // Auto-detect optional background.{jpg,jpeg,png,webp} in SilentHillCollection
        if (ProjectStorage.hasAllFilesAccess(this)) {
            String[] dirs = new String[] {ProjectStorage.COLLECTION_ROOT_DIR, ProjectStorage.LEGACY_COLLECTION_DIR};
            String[] names = new String[] {"background.jpg", "background.jpeg", "background.png", "background.webp"};
            for (String d : dirs) {
                for (String n : names) {
                    File f = new File(d, n);
                    if (f.isFile() && f.canRead()) {
                        loadCustomImageBg(f.getAbsolutePath());
                        return;
                    }
                }
            }
        }
    }

    private void loadCustomImageBg(String path) {
        releaseVideoBackground();
        activeVideoPath = null;
        videoBgView.setVisibility(View.GONE);
        backdropView.setVideoBackgroundActive(false);
        try {
            BitmapFactory.Options opts = new BitmapFactory.Options();
            opts.inPreferredConfig = Bitmap.Config.ARGB_8888;
            customBgBitmap = BitmapFactory.decodeFile(path, opts);
            backdropView.setCustomBackground(customBgBitmap);
        } catch (Throwable ignored) {
        }
    }

    private void startVideoPlayback(String path) {
        releaseVideoBackground();
        if (bgVideoSurface == null) return;
        try {
            bgPlayer = new MediaPlayer();
            bgPlayer.setDataSource(path);
            bgPlayer.setSurface(bgVideoSurface);
            bgPlayer.setLooping(true);
            bgPlayer.setVolume(0f, 0f);
            bgPlayer.setOnPreparedListener(mp -> {
                updateVideoCenterCrop();
                mp.start();
            });
            bgPlayer.prepareAsync();
        } catch (Throwable ignored) {
        }
    }

    private void updateVideoCenterCrop() {
        if (bgPlayer == null || videoBgView == null) return;
        int vw = bgPlayer.getVideoWidth();
        int vh = bgPlayer.getVideoHeight();
        int tw = videoBgView.getWidth();
        int th = videoBgView.getHeight();
        if (vw <= 0 || vh <= 0 || tw <= 0 || th <= 0) return;
        float sx = (float) tw / vw;
        float sy = (float) th / vh;
        float s = Math.max(sx, sy);
        Matrix m = new Matrix();
        m.setScale((vw * s) / tw, (vh * s) / th, tw * 0.5f, th * 0.5f);
        videoBgView.setTransform(m);
    }

    private void releaseVideoBackground() {
        if (bgPlayer != null) {
            try { bgPlayer.stop(); } catch (Throwable ignored) {}
            try { bgPlayer.release(); } catch (Throwable ignored) {}
            bgPlayer = null;
        }
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }
}
