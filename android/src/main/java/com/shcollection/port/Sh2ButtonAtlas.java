package com.shcollection.port;

import android.content.Context;
import android.content.res.AssetManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.LightingColorFilter;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;

import java.io.InputStream;

/**
 * Lazy-loaded sprite atlas & zero-allocation renderer for the photorealistic Silent Hill
 * weathered gunmetal + moss + dried-blood mobile touch controls (face buttons & shoulder pills).
 * Assets are bundled under android/src/main/assets/sh2_buttons/.
 */
public final class Sh2ButtonAtlas {
    private static final String ASSET_DIR = "sh2_buttons/";

    private Bitmap btnA;
    private Bitmap btnB;
    private Bitmap btnX;
    private Bitmap btnY;
    private Bitmap btnSh4Cancel;
    private Bitmap btnSh4Equip;

    private Bitmap frameCircleIdle;
    private Bitmap frameCirclePressed;
    private Bitmap framePillIdle;
    private Bitmap framePillPressed;

    private boolean loaded = false;

    private final Paint strokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint bmpPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF dst = new RectF();
    private final ColorFilter pressedIconFilter = new LightingColorFilter(0xFFFFFFFF, 0x00442222);

    public Sh2ButtonAtlas() {
        strokePaint.setStyle(Paint.Style.STROKE);
        textPaint.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
    }

    public void ensureLoaded(Context ctx) {
        if (loaded || ctx == null) return;
        loaded = true;
        AssetManager am = ctx.getAssets();
        btnA = loadBmp(am, "btn_a.png");
        btnB = loadBmp(am, "btn_b.png");
        btnX = loadBmp(am, "btn_x.png");
        btnY = loadBmp(am, "btn_y.png");
        btnSh4Cancel = loadBmp(am, "btn_sh4_cancel.png");
        btnSh4Equip = loadBmp(am, "btn_sh4_equip.png");

        frameCircleIdle = loadBmp(am, "frame_circle_idle.png");
        frameCirclePressed = loadBmp(am, "frame_circle_pressed.png");
        framePillIdle = loadBmp(am, "frame_pill_idle.png");
        framePillPressed = loadBmp(am, "frame_pill_pressed.png");
    }

    private static Bitmap loadBmp(AssetManager am, String name) {
        try (InputStream in = am.open(ASSET_DIR + name)) {
            BitmapFactory.Options opts = new BitmapFactory.Options();
            opts.inPreferredConfig = Bitmap.Config.ARGB_8888;
            return BitmapFactory.decodeStream(in, null, opts);
        } catch (Exception ignored) {
            return null;
        }
    }

    public boolean drawFaceButton(Canvas c, float cx, float cy, float r,
                                  String id, String subHint, int hintSide,
                                  boolean isSh4, boolean pressed, boolean selectedForEdit, float opacity) {
        Bitmap iconBmp = null;
        float frameRot = 0f;
        if ("A".equals(id)) {
            iconBmp = btnA;
            frameRot = 0f;
        } else if ("B".equals(id)) {
            iconBmp = (isSh4 && btnSh4Cancel != null) ? btnSh4Cancel : btnB;
            frameRot = 78f;
        } else if ("X".equals(id)) {
            iconBmp = btnX;
            frameRot = -58f;
        } else if ("Y".equals(id)) {
            iconBmp = (isSh4 && btnSh4Equip != null) ? btnSh4Equip : btnY;
            frameRot = 142f;
        }
        if (iconBmp == null || iconBmp.isRecycled()) return false;

        float drawR = r * (pressed ? 0.92f : 1.0f);
        int baseAlpha = Math.max(24, Math.min(255, Math.round(255f * opacity)));

        // 1. Photorealistic weathered steel + moss + dried blood frame PNG
        Bitmap frameBmp = pressed ? frameCirclePressed : frameCircleIdle;
        if (frameBmp != null && !frameBmp.isRecycled()) {
            // Pressed PNG includes outer crimson glow margin (1.36x); idle ring fits ~1.08x
            float frameHalf = drawR * (pressed ? 1.38f : 1.08f);
            dst.set(cx - frameHalf, cy - frameHalf, cx + frameHalf, cy + frameHalf);
            bmpPaint.setAlpha(baseAlpha);
            bmpPaint.setColorFilter(null);
            c.save();
            c.rotate(frameRot, cx, cy);
            c.drawBitmap(frameBmp, null, dst, bmpPaint);
            c.restore();
        }

        if (selectedForEdit) {
            strokePaint.setStrokeWidth(Math.max(2f, drawR * 0.08f));
            strokePaint.setColor(0xFFFFD43B);
            c.drawCircle(cx, cy, drawR * 1.03f, strokePaint);
        }

        // 2. Crisp white-ink survival horror icon centered inside the weathered ring
        float iconHalf = drawR * 0.56f;
        dst.set(cx - iconHalf, cy - iconHalf, cx + iconHalf, cy + iconHalf);
        bmpPaint.setAlpha(Math.max(24, Math.min(255, Math.round((pressed ? 255f : 242f) * opacity))));
        bmpPaint.setColorFilter(pressed ? pressedIconFilter : null);
        c.drawBitmap(iconBmp, null, dst, bmpPaint);
        bmpPaint.setColorFilter(null);

        // 3. Sleek dark pill caption outside the button
        if (subHint != null && !subHint.isEmpty()) {
            LiquidGlassTheme.drawHintPill(c, cx, cy, r, subHint, hintSide, pressed, opacity);
        }
        return true;
    }

    public boolean drawShoulderPill(Canvas c, RectF bounds, String badge, String label, int iconType,
                                    boolean isRightSide, boolean pressed, boolean selectedForEdit, float opacity) {
        Bitmap pillBmp = pressed ? framePillPressed : framePillIdle;
        if (pillBmp == null || pillBmp.isRecycled()) return false;

        float h = bounds.height();
        float scale = pressed ? 0.95f : 1.0f;
        float cx = bounds.centerX();
        float cy = bounds.centerY();
        float hw = bounds.width() * 0.5f * scale;
        float hh = h * 0.5f * scale;

        dst.set(cx - hw, cy - hh, cx + hw, cy + hh);
        bmpPaint.setAlpha(Math.max(24, Math.min(255, Math.round(255f * opacity))));
        bmpPaint.setColorFilter(null);

        c.save();
        if (isRightSide) {
            c.scale(-1f, 1f, cx, cy);
        }
        c.drawBitmap(pillBmp, null, dst, bmpPaint);
        c.restore();

        if (selectedForEdit) {
            strokePaint.setStrokeWidth(Math.max(2f, h * 0.08f));
            strokePaint.setColor(0xFFFFD43B);
            c.drawRoundRect(dst, hh, hh, strokePaint);
        }

        // Draw crisp white vector icon + action label centered inside the weathered steel pill
        int fg = LiquidGlassTheme.withAlpha(pressed ? 0xFFFEE2E2 : 0xFFF8FAFC,
                Math.round((pressed ? 0xFF : 0xEE) * opacity));
        String display = (label != null && !label.isEmpty()) ? label : badge;
        if (iconType != LiquidGlassTheme.ICON_NONE) {
            float iconR = hh * 0.50f;
            float iconX = dst.left + hh * 0.98f;
            LiquidGlassTheme.drawPublicActionIcon(c, iconX, cy, iconR, iconType, fg);
            textPaint.setTextAlign(Paint.Align.LEFT);
            float lts = hh * 0.64f;
            textPaint.setTextSize(lts);
            textPaint.setColor(fg);
            c.drawText(display, iconX + iconR * 1.45f, cy + lts * 0.35f, textPaint);
        } else {
            textPaint.setTextAlign(Paint.Align.CENTER);
            float lts = hh * 0.72f;
            textPaint.setTextSize(lts);
            textPaint.setColor(fg);
            c.drawText(display, cx, cy + lts * 0.35f, textPaint);
        }
        return true;
    }
}
