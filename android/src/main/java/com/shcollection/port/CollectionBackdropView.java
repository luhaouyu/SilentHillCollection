package com.shcollection.port;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.os.SystemClock;
import android.view.View;

import java.util.Random;

/**
 * 60 FPS atmospheric animated backdrop for the Silent Hill Collection Launcher:
 *  - Smoothly crossfaded darkened key-art with subtle Ken Burns breathing motion
 *  - Dynamic game-specific atmospheric mist & crimson/teal ambient glow
 *  - Randomly drifting & rotating minimalist gamepad button symbols (△ ○ × □ A B X Y D-Pad Analog)
 *    moving in parallax depth layers like a live motion-video background
 *  - Floating Silent Hill ash motes + glossy dark reflective stage floor
 */
public final class CollectionBackdropView extends View {
    private static final int SYMBOL_COUNT = 28;
    private static final int ASH_COUNT = 24;

    private static final int SYM_TRIANGLE = 0;
    private static final int SYM_CIRCLE   = 1;
    private static final int SYM_CROSS    = 2;
    private static final int SYM_SQUARE   = 3;
    private static final int SYM_DPAD     = 4;
    private static final int SYM_ABXY_A   = 5;
    private static final int SYM_ABXY_B   = 6;
    private static final int SYM_ABXY_X   = 7;
    private static final int SYM_ABXY_Y   = 8;
    private static final int SYM_ANALOG   = 9;
    private static final int SYM_BUMPER   = 10;

    private static final class FloatingSymbol {
        int type;
        float x, y;          // normalized 0..1 screen coords
        float vx, vy;        // velocity in normalized units/sec
        float sizeDp;        // base size
        float angleDeg;
        float spinDegPerSec;
        float depth;         // 0.35 (far) .. 1.0 (near)
        float phase;         // sway / pulse phase
        float swayAmp;
        boolean crimsonAccent;
    }

    private static final class AshMote {
        float x, y, vx, vy, radiusDp, alpha, phase;
    }

    private final FloatingSymbol[] symbols = new FloatingSymbol[SYMBOL_COUNT];
    private final AshMote[] ash = new AshMote[ASH_COUNT];
    private final Random rng = new Random(0x514C302L);

    private Bitmap currentArt;
    private Bitmap previousArt;
    private Bitmap customBg;
    private boolean videoBgActive = false;
    private float artBlend = 1.0f;

    private int curAccent = 0xFF284B4E;
    private int targetAccent = 0xFF284B4E;

    private final Paint artPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint overlayPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint floorPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint symStroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint symGlow = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint symText = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint ashPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint scanPaint = new Paint();

    private final Path triPath = new Path();
    private final Rect srcRect = new Rect();
    private final RectF dstRect = new RectF();
    private final RectF tmpRect = new RectF();

    private long lastFrameMs = 0;
    private float elapsedSec = 0f;
    private boolean running = false;

    private Shader vignetteShader;
    private Shader floorShader;
    private int cachedW = 0, cachedH = 0;
    private final float density;

    public CollectionBackdropView(Context ctx) {
        super(ctx);
        this.density = ctx.getResources().getDisplayMetrics().density;

        symStroke.setStyle(Paint.Style.STROKE);
        symStroke.setStrokeCap(Paint.Cap.ROUND);
        symStroke.setStrokeJoin(Paint.Join.ROUND);

        symGlow.setStyle(Paint.Style.STROKE);
        symGlow.setStrokeCap(Paint.Cap.ROUND);
        symGlow.setStrokeJoin(Paint.Join.ROUND);

        symText.setStyle(Paint.Style.FILL);
        symText.setTextAlign(Paint.Align.CENTER);
        symText.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));

        ashPaint.setStyle(Paint.Style.FILL);
        scanPaint.setColor(0x0D000000);

        initParticles();
    }

    private void initParticles() {
        for (int i = 0; i < SYMBOL_COUNT; i++) {
            FloatingSymbol s = new FloatingSymbol();
            randomizeSymbol(s, true);
            symbols[i] = s;
        }
        for (int i = 0; i < ASH_COUNT; i++) {
            AshMote m = new AshMote();
            m.x = rng.nextFloat();
            m.y = rng.nextFloat();
            m.vx = (rng.nextFloat() - 0.35f) * 0.022f;
            m.vy = -(0.008f + rng.nextFloat() * 0.022f);
            m.radiusDp = 1.0f + rng.nextFloat() * 2.2f;
            m.alpha = 0.14f + rng.nextFloat() * 0.30f;
            m.phase = rng.nextFloat() * 6.283f;
            ash[i] = m;
        }
    }

    private void randomizeSymbol(FloatingSymbol s, boolean anywhere) {
        s.type = rng.nextInt(11);
        s.depth = 0.35f + rng.nextFloat() * 0.65f;
        s.sizeDp = 14f + s.depth * 24f;
        s.angleDeg = rng.nextFloat() * 360f;
        s.spinDegPerSec = (rng.nextBoolean() ? 1f : -1f) * (5f + rng.nextFloat() * 22f) * s.depth;
        s.phase = rng.nextFloat() * 6.283f;
        s.swayAmp = 0.008f + rng.nextFloat() * 0.016f;
        s.crimsonAccent = rng.nextFloat() < 0.34f;

        // Random drift direction across all 360 degrees (diagonal drift looks cinematic)
        float dirRad = rng.nextFloat() * 6.2831853f;
        float speed = (0.014f + rng.nextFloat() * 0.032f) * s.depth;
        s.vx = (float) Math.cos(dirRad) * speed;
        s.vy = (float) Math.sin(dirRad) * speed;

        if (anywhere) {
            s.x = rng.nextFloat();
            s.y = rng.nextFloat();
        } else {
            // Respawn gracefully just outside the edge opposite its travel vector
            if (Math.abs(s.vx) > Math.abs(s.vy)) {
                s.x = s.vx > 0 ? -0.06f : 1.06f;
                s.y = rng.nextFloat();
            } else {
                s.x = rng.nextFloat();
                s.y = s.vy > 0 ? -0.08f : 1.08f;
            }
        }
    }

    public void setTheme(Bitmap art, int accentColor) {
        if (art != currentArt) {
            previousArt = currentArt;
            currentArt = art;
            artBlend = (previousArt == null) ? 1.0f : 0.0f;
        }
        targetAccent = accentColor;
        invalidate();
    }

    public void setCustomBackground(Bitmap bmp) {
        this.customBg = bmp;
        this.videoBgActive = false;
        invalidate();
    }

    public void setVideoBackgroundActive(boolean active) {
        this.videoBgActive = active;
        if (active) this.customBg = null;
        invalidate();
    }

    public void startAnimation() {
        if (running) return;
        running = true;
        lastFrameMs = SystemClock.uptimeMillis();
        postInvalidateOnAnimation();
    }

    public void stopAnimation() {
        running = false;
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        cachedW = w;
        cachedH = h;
        if (w <= 0 || h <= 0) return;

        vignetteShader = new RadialGradient(
                w * 0.50f, h * 0.42f, Math.max(w, h) * 0.72f,
                new int[] {0x12000000, 0x8C06070A, 0xF4040507},
                new float[] {0.0f, 0.55f, 1.0f},
                Shader.TileMode.CLAMP);

        // Reflective glossy floor stage at bottom 34%
        floorShader = new LinearGradient(
                0f, h * 0.64f, 0f, h,
                new int[] {0x00050609, 0xCC06070B, 0xFA040507},
                new float[] {0.0f, 0.35f, 1.0f},
                Shader.TileMode.CLAMP);
    }

    private void step(float dt) {
        elapsedSec += dt;
        if (artBlend < 1.0f) {
            artBlend = Math.min(1.0f, artBlend + dt * 3.0f);
        }
        curAccent = blendColor(curAccent, targetAccent, Math.min(1.0f, dt * 4.5f));

        for (FloatingSymbol s : symbols) {
            s.x += s.vx * dt;
            s.y += s.vy * dt;
            s.angleDeg = (s.angleDeg + s.spinDegPerSec * dt) % 360f;
            if (s.x < -0.10f || s.x > 1.10f || s.y < -0.12f || s.y > 1.12f) {
                randomizeSymbol(s, false);
            }
        }
        for (AshMote m : ash) {
            m.x += (m.vx + (float) Math.sin(elapsedSec * 0.9f + m.phase) * 0.005f) * dt;
            m.y += m.vy * dt;
            if (m.y < -0.04f) { m.y = 1.04f; m.x = rng.nextFloat(); }
            if (m.x < -0.04f) m.x = 1.04f;
            if (m.x > 1.04f) m.x = -0.04f;
        }
    }

    @Override
    protected void onDraw(Canvas canvas) {
        int w = getWidth();
        int h = getHeight();
        if (w <= 0 || h <= 0) return;

        long now = SystemClock.uptimeMillis();
        float dt = (lastFrameMs == 0) ? 0.016f : Math.min(0.05f, (now - lastFrameMs) / 1000f);
        lastFrameMs = now;
        step(dt);

        // 1. Background layer (looping custom MP4 video, custom user wallpaper, or default game key-art)
        if (!videoBgActive) {
            canvas.drawColor(0xFF06070A);
            float zoom = 1.05f + 0.035f * (float) Math.sin(elapsedSec * 0.25f);
            float panX = w * 0.018f * (float) Math.cos(elapsedSec * 0.19f);
            if (customBg != null && !customBg.isRecycled()) {
                drawCoverArt(canvas, customBg, w, h, 1.02f + 0.015f * (float) Math.sin(elapsedSec * 0.20f),
                        panX * 0.45f, 220);
            } else {
                if (previousArt != null && artBlend < 1.0f) {
                    drawCoverArt(canvas, previousArt, w, h, zoom, panX, Math.round(92 * (1f - artBlend)));
                }
                if (currentArt != null) {
                    drawCoverArt(canvas, currentArt, w, h, zoom, panX, Math.round(96 * artBlend));
                }
            }
        }

        // 3. Dynamic atmospheric accent mist glow behind carousel center (subtler over custom BG/video)
        int glowAlpha = (videoBgActive || customBg != null) ? 0x28000000 : 0x58000000;
        int glowCenter = (curAccent & 0x00FFFFFF) | glowAlpha;
        int glowEdge = (curAccent & 0x00FFFFFF);
        overlayPaint.setShader(new RadialGradient(
                w * 0.50f, h * 0.44f, w * 0.52f,
                glowCenter, glowEdge, Shader.TileMode.CLAMP));
        canvas.drawRect(0, 0, w, h, overlayPaint);

        // 4. Randomly drifting & rotating gamepad button symbols (far + mid + near parallax)
        drawFloatingSymbols(canvas, w, h);

        // 5. Drifting Silent Hill ash motes
        for (AshMote m : ash) {
            float pulse = 0.65f + 0.35f * (float) Math.sin(elapsedSec * 1.8f + m.phase);
            int a = Math.min(255, Math.max(0, Math.round(m.alpha * pulse * 255f)));
            ashPaint.setColor((a << 24) | 0xDCE3EC);
            canvas.drawCircle(m.x * w, m.y * h, m.radiusDp * density, ashPaint);
        }

        // 6. Subtle vignette + dark obsidian horizon stage floor
        if (vignetteShader != null) {
            overlayPaint.setShader(vignetteShader);
            canvas.drawRect(0, 0, w, h, overlayPaint);
        }
        if (floorShader != null) {
            floorPaint.setShader(floorShader);
            canvas.drawRect(0, h * 0.64f, w, h, floorPaint);
        }

        // 7. Ultra-subtle horizontal film scanlines
        float stepY = 4f * density;
        for (float y = 0; y < h; y += stepY) {
            canvas.drawLine(0, y, w, y, scanPaint);
        }

        if (running) {
            postInvalidateOnAnimation();
        }
    }

    private void drawCoverArt(Canvas canvas, Bitmap bmp, int w, int h, float zoom, float panX, int alpha) {
        if (bmp == null || bmp.isRecycled() || alpha <= 1) return;
        float bw = bmp.getWidth();
        float bh = bmp.getHeight();
        float scale = Math.max(w / bw, h / bh) * zoom;
        float dw = bw * scale;
        float dh = bh * scale;
        float left = (w - dw) * 0.5f + panX;
        float top = (h - dh) * 0.42f;
        srcRect.set(0, 0, bmp.getWidth(), bmp.getHeight());
        dstRect.set(left, top, left + dw, top + dh);
        artPaint.setAlpha(alpha);
        canvas.drawBitmap(bmp, srcRect, dstRect, artPaint);
    }

    private void drawFloatingSymbols(Canvas canvas, int w, int h) {
        for (FloatingSymbol s : symbols) {
            float sway = (float) Math.sin(elapsedSec * 1.15f + s.phase) * s.swayAmp * w;
            float cx = s.x * w + sway;
            float cy = s.y * h;
            float r = (s.sizeDp * 0.5f) * density;

            // Fade softly near center carousel so poster art stays super crisp
            float dx = (cx - w * 0.5f) / (w * 0.42f);
            float dy = (cy - h * 0.45f) / (h * 0.40f);
            float centerDist = (float) Math.sqrt(dx * dx + dy * dy);
            float centerFade = Math.min(1.0f, 0.35f + centerDist * 0.65f);

            float pulse = 0.75f + 0.25f * (float) Math.sin(elapsedSec * 1.5f + s.phase);
            int baseAlpha = Math.round((26 + 52 * s.depth) * pulse * centerFade);
            int rgb = s.crimsonAccent ? 0xEF4444 : 0xE2E8F0;

            symGlow.setColor((Math.max(6, baseAlpha / 3) << 24) | rgb);
            symGlow.setStrokeWidth((4.2f * s.depth) * density);

            symStroke.setColor((baseAlpha << 24) | rgb);
            symStroke.setStrokeWidth((1.55f * s.depth) * density);

            canvas.save();
            canvas.translate(cx, cy);
            canvas.rotate(s.angleDeg);

            drawSingleGamepadSymbol(canvas, s.type, r, baseAlpha, rgb);

            canvas.restore();
        }
    }

    private void drawSingleGamepadSymbol(Canvas canvas, int type, float r, int alpha, int rgb) {
        switch (type) {
            case SYM_TRIANGLE: {
                triPath.reset();
                triPath.moveTo(0f, -r);
                triPath.lineTo(r * 0.88f, r * 0.74f);
                triPath.lineTo(-r * 0.88f, r * 0.74f);
                triPath.close();
                canvas.drawPath(triPath, symGlow);
                canvas.drawPath(triPath, symStroke);
                break;
            }
            case SYM_CIRCLE: {
                canvas.drawCircle(0f, 0f, r * 0.86f, symGlow);
                canvas.drawCircle(0f, 0f, r * 0.86f, symStroke);
                break;
            }
            case SYM_CROSS: {
                float d = r * 0.72f;
                canvas.drawLine(-d, -d, d, d, symGlow);
                canvas.drawLine(d, -d, -d, d, symGlow);
                canvas.drawLine(-d, -d, d, d, symStroke);
                canvas.drawLine(d, -d, -d, d, symStroke);
                break;
            }
            case SYM_SQUARE: {
                float d = r * 0.74f;
                tmpRect.set(-d, -d, d, d);
                canvas.drawRoundRect(tmpRect, r * 0.16f, r * 0.16f, symGlow);
                canvas.drawRoundRect(tmpRect, r * 0.16f, r * 0.16f, symStroke);
                break;
            }
            case SYM_DPAD: {
                float arm = r * 0.92f;
                float halfW = r * 0.30f;
                triPath.reset();
                triPath.moveTo(-halfW, -arm); triPath.lineTo(halfW, -arm);
                triPath.lineTo(halfW, -halfW); triPath.lineTo(arm, -halfW);
                triPath.lineTo(arm, halfW); triPath.lineTo(halfW, halfW);
                triPath.lineTo(halfW, arm); triPath.lineTo(-halfW, arm);
                triPath.lineTo(-halfW, halfW); triPath.lineTo(-arm, halfW);
                triPath.lineTo(-arm, -halfW); triPath.lineTo(-halfW, -halfW);
                triPath.close();
                canvas.drawPath(triPath, symGlow);
                canvas.drawPath(triPath, symStroke);
                break;
            }
            case SYM_ANALOG: {
                canvas.drawCircle(0f, 0f, r * 0.95f, symGlow);
                canvas.drawCircle(0f, 0f, r * 0.95f, symStroke);
                canvas.drawCircle(0f, 0f, r * 0.48f, symStroke);
                break;
            }
            case SYM_BUMPER: {
                tmpRect.set(-r * 1.15f, -r * 0.46f, r * 1.15f, r * 0.46f);
                canvas.drawRoundRect(tmpRect, r * 0.46f, r * 0.46f, symGlow);
                canvas.drawRoundRect(tmpRect, r * 0.46f, r * 0.46f, symStroke);
                break;
            }
            default: {
                // Xbox-style minimalist A / B / X / Y button ring
                canvas.drawCircle(0f, 0f, r * 0.90f, symGlow);
                canvas.drawCircle(0f, 0f, r * 0.90f, symStroke);
                String letter = (type == SYM_ABXY_A) ? "A" : (type == SYM_ABXY_B) ? "B"
                        : (type == SYM_ABXY_X) ? "X" : "Y";
                symText.setColor((Math.min(255, alpha + 18) << 24) | rgb);
                symText.setTextSize(r * 1.05f);
                float baseY = -(symText.descent() + symText.ascent()) * 0.5f;
                canvas.drawText(letter, 0f, baseY, symText);
                break;
            }
        }
    }

    private static int blendColor(int from, int to, float t) {
        int r = Math.round(Color.red(from) + (Color.red(to) - Color.red(from)) * t);
        int g = Math.round(Color.green(from) + (Color.green(to) - Color.green(from)) * t);
        int b = Math.round(Color.blue(from) + (Color.blue(to) - Color.blue(from)) * t);
        return Color.rgb(r, g, b);
    }
}
