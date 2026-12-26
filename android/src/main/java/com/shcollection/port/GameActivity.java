package com.shcollection.port;

import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.ClipDrawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.widget.ProgressBar;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * Base SDL3 Vulkan GameActivity shared by Sh2GameActivity (:sh2) and Sh4GameActivity (:sh4).
 * Each subclass runs in its own isolated Android process with its own native .so library.
 */
public abstract class GameActivity extends SDLActivity {
    public static final String EXTRA_ISO_PATH = "extra_iso_path";

    private SettingsStore settings;
    private LiquidGlassPadView padView;
    private ConsoleOverlayMenu overlayMenu;
    private TextView fpsHudPill;
    private TextView shaderPill;
    private FrameLayout bootOverlay;
    private ProgressBar bootProgressBar;
    private TextView bootStageText;
    private boolean bootDismissed = false;
    private int fallbackBootPct = 12;
    private LinearLayout editToolbar;
    private TextView editLabelView;
    private AlertDialog permissionDialog;
    private boolean waitingForStoragePermission = false;

    private final Handler uiHandler = new Handler(Looper.getMainLooper());
    private final Handler macroKeyHandler = new Handler(Looper.getMainLooper());
    private static final long MACRO_TAP_DOWN_MS = 55;
    private static final long MACRO_TAP_INTERVAL_MS = 110;
    private boolean hudRunning = false;

    protected abstract String getGameId();
    protected abstract String getGameDisplayName();
    protected abstract String getNativeLibName();

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", getNativeLibName()};
    }

    @Override
    protected String getMainSharedObject() {
        return getContext().getApplicationInfo().nativeLibraryDir + "/lib" + getNativeLibName() + ".so";
    }

    private void installJavaCrashLogger() {
        final Thread.UncaughtExceptionHandler prev = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, throwable) -> {
            try {
                File logsDir = new File(ProjectStorage.projectDir(GameActivity.this), "logs");
                if (!logsDir.exists()) logsDir.mkdirs();
                File crashFile = new File(logsDir, "java_crash_latest.log");
                try (PrintWriter pw = new PrintWriter(new FileWriter(crashFile, false))) {
                    String ts = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(new Date());
                    pw.println("=== " + getGameDisplayName() + " Android Java Crash Report ===");
                    pw.println("Time: " + ts);
                    pw.println("Thread: " + thread.getName());
                    pw.println("Device: " + Build.MANUFACTURER + " " + Build.MODEL + " (API " + Build.VERSION.SDK_INT + ")");
                    pw.println();
                    throwable.printStackTrace(pw);
                    pw.flush();
                }
            } catch (Throwable ignored) {
            }
            if (prev != null) prev.uncaughtException(thread, throwable);
        });
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        ProjectStorage.setActiveGame(getGameId());
        installJavaCrashLogger();
        boolean hasStorageAccess = ProjectStorage.hasAllFilesAccess(this);
        if (hasStorageAccess) {
            ProjectStorage.ensureSubfolders(this);
        }
        settings = SettingsStore.load(this);

        String autoIsoPath = getIntent() != null ? getIntent().getStringExtra(EXTRA_ISO_PATH) : null;
        if (autoIsoPath == null) autoIsoPath = "";
        if (autoIsoPath.isEmpty() && hasStorageAccess) {
            File autoIso = ProjectStorage.findIsoForGame(this, getGameId());
            if (autoIso != null) autoIsoPath = autoIso.getAbsolutePath();
        }

        // super.onCreate loads libSDL3.so and libsh2recomp.so / libsh4recomp.so
        super.onCreate(savedInstanceState);

        String projectDir = ProjectStorage.projectDir(this).getAbsolutePath();
        String internalDir = getFilesDir().getAbsolutePath();
        try {
            settings.pushToNative();
            NativeEngine.nativeInitBridge(projectDir, internalDir, autoIsoPath);
            settings.pushToNative();
        } catch (UnsatisfiedLinkError ignored) {
        }

        buildOverlays();
        hideSystemBars();
        wireNativeCallbacks();
        applyDisplayRefreshRate(settings.fpsLimit);
        startHudUpdater();

        if (!hasStorageAccess) {
            uiHandler.post(this::showStoragePermissionDialog);
        } else if (autoIsoPath.isEmpty()) {
            uiHandler.post(this::showIsoMissingDialog);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemBars();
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

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == ProjectStorage.REQ_STORAGE_PERM && ProjectStorage.hasAllFilesAccess(this)) {
            onStorageGranted();
        }
    }

    private void onStorageGranted() {
        waitingForStoragePermission = false;
        if (permissionDialog != null && permissionDialog.isShowing()) {
            permissionDialog.dismiss();
        }
        ProjectStorage.ensureSubfolders(this);
        File autoIso = ProjectStorage.findIsoForGame(this, getGameId());
        String isoPath = autoIso != null ? autoIso.getAbsolutePath() : "";
        try {
            if (settings != null) settings.pushToNative();
            NativeEngine.nativeInitBridge(
                    ProjectStorage.projectDir(this).getAbsolutePath(),
                    getFilesDir().getAbsolutePath(),
                    isoPath);
            if (settings != null) settings.pushToNative();
        } catch (UnsatisfiedLinkError ignored) {
        }
        if (isoPath.isEmpty()) {
            uiHandler.post(this::showIsoMissingDialog);
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        hideSystemBars();
        if (settings != null) applyDisplayRefreshRate(settings.fpsLimit);
        if (waitingForStoragePermission && ProjectStorage.hasAllFilesAccess(this)) {
            onStorageGranted();
        }
    }

    private void showStoragePermissionDialog() {
        if (isFinishing()) return;
        if (permissionDialog != null && permissionDialog.isShowing()) return;
        permissionDialog = new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle("Izin Penyimpanan")
                .setMessage("Aplikasi memerlukan izin akses penyimpanan untuk membaca data game di:\n"
                        + ProjectStorage.COLLECTION_ROOT_DIR)
                .setCancelable(false)
                .setPositiveButton("Izinkan", (dialog, which) -> {
                    waitingForStoragePermission = true;
                    ProjectStorage.requestAllFilesAccess(this);
                })
                .setNegativeButton("Batal", (dialog, which) -> returnToLauncher())
                .show();
    }

    private void showIsoMissingDialog() {
        if (isFinishing()) return;
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(getGameDisplayName())
                .setMessage("File ISO belum ditemukan.\nLetakkan file ISO game di folder:\n"
                        + ProjectStorage.COLLECTION_ROOT_DIR + "/")
                .setCancelable(false)
                .setPositiveButton("OK", null)
                .setNegativeButton("Kembali", (dialog, which) -> returnToLauncher())
                .show();
    }

    private void returnToLauncher() {
        try {
            Intent i = new Intent(this, LauncherActivity.class);
            i.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP);
            startActivity(i);
        } catch (Throwable ignored) {
        }
        finish();
        uiHandler.postDelayed(() -> android.os.Process.killProcess(android.os.Process.myPid()), 120);
    }

    private void buildOverlays() {
        padView = new LiquidGlassPadView(this, settings, new LiquidGlassPadView.HostCallbacks() {
            @Override
            public void onOpenMenu() {
                toggleOverlay(true);
            }

            @Override
            public void onEditModeChanged(boolean editing, String selectedLabel) {
                editToolbar.setVisibility(editing ? View.VISIBLE : View.GONE);
                editLabelView.setText(selectedLabel == null ? "Drag any control" : "Selected: " + selectedLabel);
                updatePadVisibility();
            }
        });
        addContentView(padView, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        updatePadVisibility();

        fpsHudPill = new TextView(this);
        fpsHudPill.setText("60 FPS \u00B7 100%");
        fpsHudPill.setTextSize(10);
        fpsHudPill.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        fpsHudPill.setTextColor(0xE6F8FAFC);
        fpsHudPill.setPadding(dp(10), dp(4), dp(10), dp(4));
        fpsHudPill.setBackground(LiquidGlassTheme.makeGlassPanel(dp(12), false));
        fpsHudPill.setVisibility(settings.showFpsHud ? View.VISIBLE : View.GONE);
        FrameLayout.LayoutParams hudLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.START);
        hudLp.leftMargin = dp(14);
        hudLp.topMargin = dp(10);
        addContentView(fpsHudPill, hudLp);

        // Compact non-intrusive shader compile indicator pill during gameplay
        shaderPill = new TextView(this);
        shaderPill.setText("Compiling shaders...");
        shaderPill.setTextSize(10);
        shaderPill.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        shaderPill.setTextColor(0xFFFDE68A);
        shaderPill.setPadding(dp(10), dp(4), dp(10), dp(4));
        shaderPill.setBackground(LiquidGlassTheme.makeGlassPanel(dp(12), false));
        shaderPill.setVisibility(View.GONE);
        FrameLayout.LayoutParams shLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.END);
        shLp.rightMargin = dp(14);
        shLp.topMargin = dp(10);
        addContentView(shaderPill, shLp);

        // Atmospheric pre-boot & Vulkan shader compilation progress overlay
        bootOverlay = new FrameLayout(this);
        bootOverlay.setBackgroundColor(0xF008090C);
        LinearLayout bootBox = new LinearLayout(this);
        bootBox.setOrientation(LinearLayout.VERTICAL);
        bootBox.setGravity(Gravity.CENTER_HORIZONTAL);
        bootBox.setPadding(dp(28), dp(22), dp(28), dp(22));
        bootBox.setBackground(LiquidGlassTheme.makeGlassPanel(dp(16), false));

        TextView bootTitle = new TextView(this);
        bootTitle.setText(getGameDisplayName().toUpperCase(Locale.US));
        bootTitle.setTextSize(15);
        bootTitle.setLetterSpacing(0.12f);
        bootTitle.setTypeface(Typeface.SERIF, Typeface.BOLD);
        bootTitle.setTextColor(0xFFF8FAFC);
        bootBox.addView(bootTitle);

        bootProgressBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bootProgressBar.setMax(100);
        bootProgressBar.setProgress(12);
        GradientDrawable track = new GradientDrawable();
        track.setColor(0xFF1F2430);
        track.setCornerRadius(dp(4));
        GradientDrawable fill = new GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT, new int[] {0xFF991B1B, 0xFFEF4444});
        fill.setCornerRadius(dp(4));
        ClipDrawable clip = new ClipDrawable(fill, Gravity.START, ClipDrawable.HORIZONTAL);
        LayerDrawable barBg = new LayerDrawable(new android.graphics.drawable.Drawable[] {track, clip});
        barBg.setId(0, android.R.id.background);
        barBg.setId(1, android.R.id.progress);
        bootProgressBar.setProgressDrawable(barBg);
        LinearLayout.LayoutParams pbLp = new LinearLayout.LayoutParams(dp(280), dp(7));
        pbLp.topMargin = dp(14);
        pbLp.bottomMargin = dp(10);
        bootBox.addView(bootProgressBar, pbLp);

        bootStageText = new TextView(this);
        bootStageText.setText("Initializing Vulkan & compiling shaders...");
        bootStageText.setTextSize(11);
        bootStageText.setTypeface(Typeface.MONOSPACE);
        bootStageText.setTextColor(0xB8E2E8F0);
        bootBox.addView(bootStageText);

        FrameLayout.LayoutParams boxLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER);
        bootOverlay.addView(bootBox, boxLp);
        addContentView(bootOverlay, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        editToolbar = new LinearLayout(this);
        editToolbar.setOrientation(LinearLayout.HORIZONTAL);
        editToolbar.setGravity(Gravity.CENTER_VERTICAL);
        editToolbar.setPadding(dp(12), dp(7), dp(12), dp(7));
        editToolbar.setBackground(LiquidGlassTheme.makeGlassPanel(dp(16), false));
        editToolbar.setVisibility(View.GONE);

        editLabelView = new TextView(this);
        editLabelView.setText("Drag any control");
        editLabelView.setTextSize(11);
        editLabelView.setTypeface(Typeface.DEFAULT_BOLD);
        editLabelView.setTextColor(Color.WHITE);
        editLabelView.setPadding(dp(6), 0, dp(10), 0);
        editToolbar.addView(editLabelView);

        editToolbar.addView(makeToolChip("SIZE -", false, v -> padView.adjustSelectedScale(-0.008f)));
        editToolbar.addView(makeToolChip("SIZE +", false, v -> padView.adjustSelectedScale(0.008f)));
        editToolbar.addView(makeToolChip("RESET", false, v -> padView.resetDefaultLayout()));
        editToolbar.addView(makeToolChip("DONE", true, v -> {
            padView.setEditMode(false);
            NativeEngine.nativeSetOverlayOpen(false);
        }));

        FrameLayout.LayoutParams editLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        editLp.topMargin = dp(12);
        addContentView(editToolbar, editLp);

        overlayMenu = new ConsoleOverlayMenu(this, settings, true, false, new ConsoleOverlayMenu.Callbacks() {
            @Override
            public void onSettingsChanged(SettingsStore updated) {
                settings = updated;
                padView.applySettings(updated);
                updatePadVisibility();
                fpsHudPill.setVisibility(updated.showFpsHud ? View.VISIBLE : View.GONE);
                applyDisplayRefreshRate(updated.fpsLimit);
            }

            @Override
            public void onStartLayoutEditor() {
                overlayMenu.setVisibility(View.GONE);
                padView.setEditMode(true);
                updatePadVisibility();
            }

            @Override
            public void onCloseOverlay() {
                toggleOverlay(false);
            }

            @Override
            public void onExitToLauncher() {
                returnToLauncher();
            }
        });
        overlayMenu.setVisibility(View.GONE);
        addContentView(overlayMenu, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
    }

    private TextView makeToolChip(String label, boolean primary, View.OnClickListener listener) {
        TextView tv = new TextView(this);
        tv.setText(label);
        tv.setTextSize(11);
        tv.setTypeface(Typeface.DEFAULT_BOLD);
        tv.setTextColor(Color.WHITE);
        tv.setPadding(dp(10), dp(5), dp(10), dp(5));
        tv.setBackground(primary ? LiquidGlassTheme.makeGlassPanel(dp(10), true)
                                 : LiquidGlassTheme.makeGlassChip(dp(10), false));
        tv.setOnClickListener(listener);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.leftMargin = dp(6);
        tv.setLayoutParams(lp);
        return tv;
    }

    private void applyDisplayRefreshRate(int fpsLimit) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.M) return;
        try {
            android.view.Window win = getWindow();
            if (win == null) return;
            android.view.Display display = (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
                    ? getDisplay()
                    : getWindowManager().getDefaultDisplay();
            if (display == null) return;
            android.view.Display.Mode[] modes = display.getSupportedModes();
            if (modes == null || modes.length == 0) return;
            android.view.Display.Mode cur = display.getMode();
            float wantHz = (fpsLimit == 0) ? 120.0f : (fpsLimit > 60 ? (float) fpsLimit : 60.0f);
            android.view.Display.Mode best = cur;
            float bestDiff = Float.MAX_VALUE;
            for (android.view.Display.Mode m : modes) {
                if (m.getPhysicalWidth() != cur.getPhysicalWidth() || m.getPhysicalHeight() != cur.getPhysicalHeight()) {
                    continue;
                }
                float hz = m.getRefreshRate();
                if (fpsLimit == 0) {
                    if (hz > best.getRefreshRate()) best = m;
                } else {
                    float diff = Math.abs(hz - wantHz);
                    if (fpsLimit > 60 && hz < wantHz - 1.0f) diff += 200.0f;
                    if (diff < bestDiff) {
                        bestDiff = diff;
                        best = m;
                    }
                }
            }
            android.view.WindowManager.LayoutParams lp = win.getAttributes();
            if (lp.preferredDisplayModeId != best.getModeId()) {
                lp.preferredDisplayModeId = best.getModeId();
                win.setAttributes(lp);
            }
        } catch (Throwable ignored) {
        }
    }

    private void updatePadVisibility() {
        if (padView == null) return;
        boolean visible = (settings == null || settings.touchControls) || padView.isEditMode();
        if (!visible) padView.releaseAllInputs();
        padView.setVisibility(visible ? View.VISIBLE : View.GONE);
    }

    private void toggleOverlay(boolean open) {
        macroKeyHandler.removeCallbacksAndMessages(null);
        overlayMenu.setVisibility(open ? View.VISIBLE : View.GONE);
        if (open) padView.releaseAllInputs();
        try {
            NativeEngine.nativeSetOverlayOpen(open);
        } catch (UnsatisfiedLinkError ignored) {
        }
    }

    private void wireNativeCallbacks() {
        NativeEngine.setMenuNavListener(action -> uiHandler.post(() -> {
            if (action == NativeEngine.NAV_TOGGLE_MENU) {
                toggleOverlay(overlayMenu.getVisibility() != View.VISIBLE);
            } else {
                overlayMenu.handleGamepadNav(action);
            }
        }));

        NativeEngine.setRumbleListener((left, right) -> {
            if (!settings.gamepadRumble) return;
            int strength = Math.min(255, Math.max(left, right) >> 8);
            if (strength < 20) return;
            Vibrator vib = (Vibrator) getSystemService(Context.VIBRATOR_SERVICE);
            if (vib != null && vib.hasVibrator()) {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    vib.vibrate(VibrationEffect.createOneShot(45, strength));
                } else {
                    vib.vibrate(45);
                }
            }
        });
    }

    private void startHudUpdater() {
        hudRunning = true;
        uiHandler.postDelayed(new Runnable() {
            @Override
            public void run() {
                if (!hudRunning) return;
                float framesPresented = 0f;
                try {
                    float[] t = NativeEngine.nativeGetTelemetry();
                    if (t != null && t.length >= 3) framesPresented = t[2];
                    if (settings.showFpsHud && fpsHudPill.getVisibility() == View.VISIBLE) {
                        if (t != null && t.length >= 4) {
                            int speedPct = Math.round(t[3] * (100f / 60f));
                            fpsHudPill.setText(String.format(Locale.US, "%.0f FPS \u00B7 %d%%", t[0], speedPct));
                        } else if (t != null && t.length >= 2) {
                            fpsHudPill.setText(String.format(Locale.US, "%.0f FPS \u00B7 %.1f ms", t[0], t[1]));
                        }
                    }
                } catch (UnsatisfiedLinkError ignored) {
                }

                // Update boot & shader compilation progress overlay + live in-game shader pill
                int shadersCompiled = 0;
                boolean compilingNow = false;
                int nativePct = -1;
                String nativeStage = null;
                try {
                    int[] bp = NativeEngine.nativeGetBootProgress();
                    if (bp != null && bp.length >= 3) {
                        nativePct = bp[0];
                        shadersCompiled = bp[1];
                        compilingNow = bp[2] != 0;
                    }
                    nativeStage = NativeEngine.nativeGetBootStage();
                } catch (UnsatisfiedLinkError ignored) {
                }

                if (!bootDismissed && bootOverlay != null) {
                    if (framesPresented >= 2f || nativePct >= 100) {
                        bootDismissed = true;
                        bootProgressBar.setProgress(100);
                        bootOverlay.animate().alpha(0f).setDuration(260).withEndAction(() -> {
                            bootOverlay.setVisibility(View.GONE);
                        }).start();
                    } else {
                        int pct = nativePct >= 0 ? nativePct : Math.min(92, fallbackBootPct);
                        if (nativePct >= 55 && nativePct < 90 && shadersCompiled > 0) {
                            pct = Math.min(89, 55 + Math.min(34, shadersCompiled / 2));
                        } else if (nativePct < 0) {
                            fallbackBootPct = Math.min(92, fallbackBootPct + 7);
                        }
                        bootProgressBar.setProgress(pct);
                        if (nativeStage != null && !nativeStage.isEmpty()) {
                            if (shadersCompiled > 0 && nativePct < 90) {
                                bootStageText.setText(String.format(Locale.US, "%s (%d shaders)  %d%%",
                                        nativeStage, shadersCompiled, pct));
                            } else {
                                bootStageText.setText(String.format(Locale.US, "%s  %d%%", nativeStage, pct));
                            }
                        } else {
                            bootStageText.setText(String.format(Locale.US,
                                    "Initializing Vulkan & warming shaders...  %d%%", pct));
                        }
                    }
                } else if (shaderPill != null) {
                    if (compilingNow) {
                        shaderPill.setText(String.format(Locale.US, "Compiling shaders (%d)...", shadersCompiled));
                        shaderPill.setVisibility(View.VISIBLE);
                    } else if (shaderPill.getVisibility() == View.VISIBLE) {
                        shaderPill.setVisibility(View.GONE);
                    }
                }

                uiHandler.postDelayed(this, bootDismissed ? 350 : 120);
            }
        }, 120);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int code = event.getKeyCode();
        int action = event.getAction();

        if (isMacroFaceKey(code) && overlayMenu != null && overlayMenu.getVisibility() != View.VISIBLE
                && (padView == null || !padView.isEditMode())) {
            int repeats = macroCountForFaceKey(code);
            if (repeats > 1) {
                if (action == KeyEvent.ACTION_DOWN) {
                    for (int i = 0; i < repeats; i++) {
                        final int tapIndex = i;
                        macroKeyHandler.postDelayed(() -> {
                            dispatchKeyToSuper(KeyEvent.changeAction(event, KeyEvent.ACTION_DOWN));
                            macroKeyHandler.postDelayed(() ->
                                    dispatchKeyToSuper(KeyEvent.changeAction(event, KeyEvent.ACTION_UP)),
                                    MACRO_TAP_DOWN_MS);
                        }, tapIndex * MACRO_TAP_INTERVAL_MS);
                    }
                }
                return true;
            }
        }

        if (action == KeyEvent.ACTION_DOWN && code == KeyEvent.KEYCODE_BACK) {
            if (padView.isEditMode()) {
                padView.setEditMode(false);
                NativeEngine.nativeSetOverlayOpen(false);
            } else {
                toggleOverlay(overlayMenu.getVisibility() != View.VISIBLE);
            }
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    private static boolean isMacroFaceKey(int code) {
        return code == KeyEvent.KEYCODE_BUTTON_A || code == KeyEvent.KEYCODE_BUTTON_B
                || code == KeyEvent.KEYCODE_BUTTON_X || code == KeyEvent.KEYCODE_BUTTON_Y;
    }

    private int macroCountForFaceKey(int code) {
        if (settings == null) return 1;
        if (code == KeyEvent.KEYCODE_BUTTON_A) return settings.macroA;
        if (code == KeyEvent.KEYCODE_BUTTON_B) return settings.macroB;
        if (code == KeyEvent.KEYCODE_BUTTON_X) return settings.macroX;
        if (code == KeyEvent.KEYCODE_BUTTON_Y) return settings.macroY;
        return 1;
    }

    private void dispatchKeyToSuper(KeyEvent ev) {
        super.dispatchKeyEvent(ev);
    }

    @Override
    protected void onDestroy() {
        hudRunning = false;
        macroKeyHandler.removeCallbacksAndMessages(null);
        NativeEngine.setMenuNavListener(null);
        NativeEngine.setRumbleListener(null);
        if (permissionDialog != null && permissionDialog.isShowing()) {
            permissionDialog.dismiss();
        }
        super.onDestroy();
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }
}
