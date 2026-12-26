package com.shcollection.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.os.SystemClock;
import android.view.View;

/**
 * Pure minimalist AAA Silent Hill loading screen:
 *  - Clean obsidian atmospheric background with subtle mist & ash motes
 *  - ZERO text clutter — ONLY a sleek animated crimson metallic progress bar
 */
public final class BootLoadingView extends View {
    private static final int PARTICLE_COUNT = 22;

    private final float[] px = new float[PARTICLE_COUNT];
    private final float[] py = new float[PARTICLE_COUNT];
    private final float[] pr = new float[PARTICLE_COUNT];
    private final float[] pSpeed = new float[PARTICLE_COUNT];
    private final float[] pPhase = new float[PARTICLE_COUNT];
    private final float[] pAlpha = new float[PARTICLE_COUNT];

    private final Paint bgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint glowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint particlePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint trackPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint strokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint shimmerPaint = new Paint(Paint.ANTI_ALIAS_FLAG);

    private final RectF barRect = new RectF();
    private final RectF fillRect = new RectF();

    private float targetPct = 10f;
    private float displayPct = 4f;
    private boolean animating = false;
    private long startMs = 0L;
    private long lastMs = 0L;
    private int cachedW = 0, cachedH = 0;

    private final Runnable frameTicker = new Runnable() {
        @Override
        public void run() {
            if (!animating) return;
            invalidate();
            postOnAnimation(this);
        }
    };

    public BootLoadingView(Context ctx) {
        super(ctx);
        strokePaint.setStyle(Paint.Style.STROKE);

        long seed = 0x517E1143L;
        for (int i = 0; i < PARTICLE_COUNT; i++) {
            seed = seed * 1103515245L + 12345L;
            px[i] = ((seed >>> 16) & 0xFFFF) / 65535f;
            seed = seed * 1103515245L + 12345L;
            py[i] = ((seed >>> 16) & 0xFFFF) / 65535f;
            seed = seed * 1103515245L + 12345L;
            pr[i] = 1.0f + (((seed >>> 16) & 0xFF) / 255f) * 2.0f;
            seed = seed * 1103515245L + 12345L;
            pSpeed[i] = 0.020f + (((seed >>> 16) & 0xFF) / 255f) * 0.042f;
            seed = seed * 1103515245L + 12345L;
            pPhase[i] = (((seed >>> 16) & 0xFF) / 255f) * 6.28318f;
            seed = seed * 1103515245L + 12345L;
            pAlpha[i] = 0.08f + (((seed >>> 16) & 0xFF) / 255f) * 0.24f;
        }
    }

    public void configure(String title, String subtitle) {
        // Minimalist bar-only design: intentionally no text clutter
    }

    public void setProgressState(int pct, String stage) {
        this.targetPct = Math.max(0f, Math.min(100f, pct));
    }

    public void start() {
        if (animating) return;
        animating = true;
        startMs = SystemClock.uptimeMillis();
        lastMs = startMs;
        postOnAnimation(frameTicker);
    }

    public void stop() {
        animating = false;
        removeCallbacks(frameTicker);
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        if (getVisibility() == VISIBLE) start();
    }

    @Override
    protected void onDetachedFromWindow() {
        stop();
        super.onDetachedFromWindow();
    }

    @Override
    protected void onDraw(Canvas c) {
        int w = getWidth();
        int h = getHeight();
        if (w <= 0 || h <= 0) return;

        long now = SystemClock.uptimeMillis();
        float dt = Math.min(0.05f, Math.max(0.001f, (now - lastMs) / 1000f));
        lastMs = now;
        float t = (now - startMs) / 1000f;

        float diff = targetPct - displayPct;
        displayPct += diff * Math.min(1f, dt * 7.5f);
        if (Math.abs(diff) < 0.2f) displayPct = targetPct;

        float d = getResources().getDisplayMetrics().density;
        float cx = w * 0.5f;
        float cy = h * 0.5f;

        if (w != cachedW || h != cachedH) {
            cachedW = w;
            cachedH = h;
            bgPaint.setShader(new RadialGradient(
                    cx, cy, Math.max(w, h) * 0.72f,
                    new int[] {0xFF12090B, 0xFF08090C, 0xFF030406},
                    new float[] {0f, 0.52f, 1f},
                    Shader.TileMode.CLAMP));
        }

        // 1. Clean dark obsidian background
        c.drawRect(0, 0, w, h, bgPaint);

        // 2. Subtle floating Silent Hill ash motes
        for (int i = 0; i < PARTICLE_COUNT; i++) {
            py[i] -= pSpeed[i] * dt;
            if (py[i] < -0.05f) {
                py[i] = 1.05f;
                px[i] = (px[i] + 0.37f) % 1.0f;
            }
            float x = (px[i] + (float) Math.sin(t * 0.8f + pPhase[i]) * 0.012f) * w;
            float y = py[i] * h;
            float edgeFade = Math.min(1f, Math.min(py[i] * 5f, (1f - py[i]) * 5f));
            int a = Math.round(255f * pAlpha[i] * Math.max(0f, edgeFade));
            particlePaint.setColor(LiquidGlassTheme.withAlpha((i % 5 == 0) ? 0xB91C1C : 0xCBD5E1, a));
            c.drawCircle(x, y, pr[i] * d * 0.6f, particlePaint);
        }

        // 3. Pure Sleek Glowing Crimson Progress Bar (centered, zero text)
        float barW = Math.min(w * 0.52f, 380f * d);
        float barH = 7.5f * d;
        float barLeft = cx - barW * 0.5f;
        float barRight = cx + barW * 0.5f;
        float barTop = cy - barH * 0.5f;
        barRect.set(barLeft, barTop, barRight, barTop + barH);

        // Recessed dark metallic glass track
        trackPaint.setColor(0xE010131A);
        c.drawRoundRect(barRect, barH * 0.5f, barH * 0.5f, trackPaint);
        strokePaint.setStrokeWidth(1.0f * d);
        strokePaint.setColor(0x36FFFFFF);
        c.drawRoundRect(barRect, barH * 0.5f, barH * 0.5f, strokePaint);

        float frac = Math.max(0.03f, Math.min(1f, displayPct / 100f));
        float fillRight = barLeft + barW * frac;
        fillRect.set(barLeft, barTop, fillRight, barTop + barH);

        // Soft crimson ambient glow under progress head
        glowPaint.setShader(new RadialGradient(
                fillRight, cy, 28f * d,
                new int[] {0x78DC2626, 0x22DC2626, 0x00DC2626},
                new float[] {0f, 0.45f, 1f},
                Shader.TileMode.CLAMP));
        c.drawCircle(fillRight, cy, 28f * d, glowPaint);

        // Deep crimson blood-metallic fill
        fillPaint.setShader(new LinearGradient(
                barLeft, barTop, barRight, barTop,
                new int[] {0xFF4C0A0E, 0xFFB91C1C, 0xFFEF4444},
                new float[] {0f, 0.68f, 1f},
                Shader.TileMode.CLAMP));
        c.drawRoundRect(fillRect, barH * 0.5f, barH * 0.5f, fillPaint);

        // Animated liquid shimmer wave gliding across filled bar
        float sweepPos = ((t * 0.78f) % 1.5f) - 0.25f;
        float sx = barLeft + barW * sweepPos;
        c.save();
        c.clipRect(fillRect);
        shimmerPaint.setShader(new LinearGradient(
                sx - 46f * d, barTop, sx + 46f * d, barTop,
                new int[] {0x00FFFFFF, 0x70FCA5A5, 0x00FFFFFF},
                new float[] {0f, 0.5f, 1f},
                Shader.TileMode.CLAMP));
        c.drawRect(sx - 46f * d, barTop, sx + 46f * d, barTop + barH, shimmerPaint);
        c.restore();

        // Warm glowing leading ember tip
        particlePaint.setColor(0xD8FECACA);
        c.drawCircle(fillRight - 1.5f * d, cy, 2.3f * d, particlePaint);
    }
}
