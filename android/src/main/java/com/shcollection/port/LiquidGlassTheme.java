package com.shcollection.port;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;

/**
 * Minimalist PS4 Translucent Wireframe + Liquid Glass visual theme engine.
 * Designed for zero per-frame object allocations during touch overlay drawing so low-end
 * devices incur zero GC pressure while the Vulkan game runs underneath.
 */
public final class LiquidGlassTheme {
    private static final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private static final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private static final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private static final Paint badgeFill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private static final Paint badgeText = new Paint(Paint.ANTI_ALIAS_FLAG);
    private static final RectF tmp = new RectF();
    private static final Path path = new Path();

    static {
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeCap(Paint.Cap.ROUND);
        stroke.setStrokeJoin(Paint.Join.ROUND);
        text.setTextAlign(Paint.Align.CENTER);
        badgeText.setTextAlign(Paint.Align.CENTER);
        badgeText.setTypeface(Typeface.DEFAULT_BOLD);
    }

    private LiquidGlassTheme() {}

    public static int withAlpha(int rgb, int alpha) {
        int a = Math.max(0, Math.min(255, alpha));
        return (rgb & 0x00FFFFFF) | (a << 24);
    }

    // Action icons (AAA mobile horror vector icon set — zero allocations per frame)
    public static final int ICON_NONE = 0;
    public static final int ICON_SHIELD = 1;
    public static final int ICON_PUNCH = 2;
    public static final int ICON_KICK = 3;
    public static final int ICON_BEAST = 4;
    // Silent Hill per-game action icons
    public static final int ICON_HAND = 5;       // Action / Interact (SH2/SH3/SH4)
    public static final int ICON_FLASHLIGHT = 6; // Flashlight toggle (SH2/SH3)
    public static final int ICON_SPRINT = 7;     // Run / Dash (SH2/SH3/SH4)
    public static final int ICON_MAP = 8;        // Map (SH2/SH3)
    public static final int ICON_CROSSHAIR = 9;  // Ready / Aim / Charge weapon (R2)
    public static final int ICON_EYE = 10;       // Search / Look camera (L2)
    public static final int ICON_BAG = 11;       // Equip / Inventory (SH4 Y)
    public static final int ICON_CANCEL = 12;    // Cancel / Back / Dodge (SH4 B)
    public static final int ICON_STEP_L = 13;    // Strafe Left (L1)
    public static final int ICON_STEP_R = 14;    // Strafe Right (R1)

    // PS4 geometric face symbols (drawn with crisp vector primitives, zero font variance)
    public static final int PS_NONE = 0;
    public static final int PS_TRIANGLE = 1; // Top (Y)
    public static final int PS_SQUARE = 2;   // Left (X)
    public static final int PS_CIRCLE = 3;   // Right (B)
    public static final int PS_CROSS = 4;    // Bottom (A)

    /**
     * Deterministic zero-allocation Silent Hill organic rim grunge:
     * Subtle dark olive moss patina + dried crimson blood smears & splatter flecks
     * clinging organically along the outer rim of each mobile button.
     */
    public static void drawSilentHillRimGrunge(Canvas c, float cx, float cy, float r,
                                               int seed, boolean pressed, float opacity) {
        // 1. Subtle moss/grime patina cluster hugging one rim arc
        double mossBase = ((seed * 137) % 360) * Math.PI / 180.0;
        for (int i = 0; i < 6; i++) {
            double ang = mossBase + (i - 2.5) * 0.24;
            float dist = r * (0.93f + ((seed + i * 19) % 10) * 0.012f);
            float mx = cx + (float) Math.cos(ang) * dist;
            float my = cy + (float) Math.sin(ang) * dist;
            float mr = r * (0.045f + ((seed + i * 7) % 5) * 0.015f);
            int mossRgb = (i % 2 == 0) ? 0x2F4A37 : 0x46634D;
            fill.setColor(withAlpha(mossRgb, Math.round((pressed ? 0x99 : 0xB8) * opacity)));
            c.drawCircle(mx, my, mr, fill);
        }
        // Thin mossy rim wisp arc
        tmp.set(cx - r * 1.01f, cy - r * 1.01f, cx + r * 1.01f, cy + r * 1.01f);
        stroke.setStrokeWidth(Math.max(1.8f, r * 0.055f));
        stroke.setColor(withAlpha(0x3B5943, Math.round(0xA6 * opacity)));
        c.drawArc(tmp, (float) Math.toDegrees(mossBase) - 24f, 48f, false, stroke);

        // 2. Dried crimson blood smear + organic micro-splatters on opposite rim side
        double bloodBase = mossBase + Math.PI * 0.85;
        stroke.setStrokeWidth(Math.max(2.0f, r * 0.062f));
        stroke.setColor(withAlpha(pressed ? 0xDC2626 : 0x8F181D, Math.round((pressed ? 0xD8 : 0xB8) * opacity)));
        c.drawArc(tmp, (float) Math.toDegrees(bloodBase) - 28f, 56f, false, stroke);

        for (int i = 0; i < 7; i++) {
            double ang = bloodBase + (i - 3.0) * 0.22;
            float dist = r * (0.95f + ((seed * 3 + i * 13) % 12) * 0.016f);
            float bx = cx + (float) Math.cos(ang) * dist;
            float by = cy + (float) Math.sin(ang) * dist;
            float br = r * (0.032f + ((seed + i * 11) % 5) * 0.014f);
            int bloodRgb = (i % 3 == 0) ? 0xB91C1C : 0x701116;
            fill.setColor(withAlpha(bloodRgb, Math.round((pressed ? 0xD4 : 0xB0) * opacity)));
            c.drawCircle(bx, by, br, fill);
        }
        // Tiny downward crimson drip streak clinging to bottom rim edge
        double dripAng = bloodBase + 0.15;
        float dx = cx + (float) Math.cos(dripAng) * r * 0.99f;
        float dy = cy + (float) Math.sin(dripAng) * r * 0.99f;
        stroke.setStrokeWidth(Math.max(1.4f, r * 0.038f));
        stroke.setColor(withAlpha(pressed ? 0xEF4444 : 0x991B1B, Math.round(0xB8 * opacity)));
        c.drawLine(dx, dy, dx, dy + r * 0.14f, stroke);
        fill.setColor(withAlpha(pressed ? 0xEF4444 : 0x991B1B, Math.round(0xC0 * opacity)));
        c.drawCircle(dx, dy + r * 0.15f, r * 0.034f, fill);
    }

    /**
     * Minimalist hollow translucent PS4 circular face button with double-hairline rim,
     * Silent Hill weathered moss & dried-blood rim patina, and crisp vector icons.
     */
    public static void drawMinimalCircle(Canvas c, float cx, float cy, float r,
                                         String mainText, int iconType, int psSymbol,
                                         String subHint, int hintSide,
                                         boolean pressed, boolean selectedForEdit, float opacity) {
        // Subtle outer crimson glow halo when pressed (AAA mobile game feedback)
        if (pressed) {
            fill.setColor(withAlpha(0xEF4444, Math.round(0x2A * opacity)));
            c.drawCircle(cx, cy, r * 1.15f, fill);
            fill.setColor(withAlpha(0xEF4444, Math.round(0x1E * opacity)));
            c.drawCircle(cx, cy, r * 1.07f, fill);
        }

        // Layered weathered obsidian-iron mobile glass disc
        fill.setColor(withAlpha(pressed ? 0x2B0C10 : 0x0B0D12, Math.round((pressed ? 0xD8 : 0xB4) * opacity)));
        c.drawCircle(cx, cy, r, fill);

        // Inner dark metallic bevel shade
        stroke.setStrokeWidth(Math.max(1.6f, r * 0.055f));
        stroke.setColor(withAlpha(0x000000, Math.round(0x55 * opacity)));
        c.drawCircle(cx, cy, r * 0.92f, stroke);

        // Top specular rim arc (tactile 3D mobile button sheen)
        tmp.set(cx - r * 0.86f, cy - r * 0.86f, cx + r * 0.86f, cy + r * 0.86f);
        stroke.setStrokeWidth(Math.max(1.2f, r * 0.044f));
        stroke.setColor(withAlpha(0xFFFFFF, Math.round((pressed ? 0x82 : 0x42) * opacity)));
        c.drawArc(tmp, -155f, 130f, false, stroke);

        // Inner precision ring
        stroke.setStrokeWidth(Math.max(1.0f, r * 0.026f));
        stroke.setColor(withAlpha(pressed ? 0xFCA5A5 : 0xCBD5E1, Math.round((pressed ? 0x88 : 0x38) * opacity)));
        c.drawCircle(cx, cy, r * 0.82f, stroke);

        // Crisp outer border (crimson highlight on press, gold in layout editor)
        stroke.setStrokeWidth(Math.max(1.8f, r * (selectedForEdit ? 0.082f : (pressed ? 0.060f : 0.048f))));
        stroke.setColor(selectedForEdit ? 0xFFFFD43B
                : withAlpha(pressed ? 0xEF4444 : 0xE2E8F0, Math.round((pressed ? 0xFF : 0xC0) * opacity)));
        c.drawCircle(cx, cy, r, stroke);

        // Silent Hill organic moss + dried blood rim accents
        int seed = (mainText != null ? mainText.hashCode() : 17) + iconType * 31;
        drawSilentHillRimGrunge(c, cx, cy, r, Math.abs(seed) + 1, pressed, opacity);

        int fg = withAlpha(pressed ? 0xFFFEE2E2 : 0xFFF8FAFC, Math.round((pressed ? 0xFF : 0xF2) * opacity));
        if (iconType != ICON_NONE) {
            float iconCy = (mainText != null && !mainText.isEmpty()) ? (cy - r * 0.12f) : cy;
            drawActionIcon(c, cx, iconCy, r * 0.42f, iconType, fg);

            if (psSymbol != PS_NONE) {
                int symColor = withAlpha(0xE2E8F0, Math.round((pressed ? 0xFF : 0xB8) * opacity));
                drawPsSymbol(c, cx, cy + r * 0.54f, r * 0.165f, psSymbol, symColor);
            } else if (mainText != null && !mainText.isEmpty()) {
                text.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
                text.setTextAlign(Paint.Align.CENTER);
                float lts = r * 0.24f;
                text.setTextSize(lts);
                text.setColor(withAlpha(pressed ? 0xFCA5A5 : 0xCBD5E1, Math.round((pressed ? 0xFF : 0xB8) * opacity)));
                c.drawText(mainText, cx, cy + r * 0.64f, text);
            }
        } else {
            text.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
            text.setTextAlign(Paint.Align.CENTER);
            float ts = r * (mainText.length() > 2 ? 0.48f : 0.68f);
            text.setTextSize(ts);
            text.setColor(fg);
            c.drawText(mainText, cx, cy + ts * 0.35f, text);
        }

        // Sleek dark pill action caption outside the button (-1 left, 0 top, 1 right, 2 bottom)
        if (subHint != null && !subHint.isEmpty()) {
            drawHintPill(c, cx, cy, r, subHint, hintSide, pressed, opacity);
        }
    }

    public static void drawHintPill(Canvas c, float cx, float cy, float r,
                                    String subHint, int hintSide, boolean pressed, float opacity) {
        if (subHint == null || subHint.isEmpty()) return;
        text.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        text.setTextAlign(Paint.Align.CENTER);
        float hs = Math.max(10f, r * 0.255f);
        text.setTextSize(hs);
        float tw = text.measureText(subHint);
        float padX = hs * 0.55f;
        float padY = hs * 0.28f;
        float pillW = tw + padX * 2f;
        float pillH = hs + padY * 2f;

        float px, py;
        if (hintSide < 0) {
            px = cx - r * 1.14f - pillW * 0.5f;
            py = cy;
        } else if (hintSide == 1) {
            px = cx + r * 1.14f + pillW * 0.5f;
            py = cy;
        } else if (hintSide == 2) {
            px = cx;
            py = cy + r * 1.16f + pillH * 0.5f;
        } else {
            px = cx;
            py = cy - r * 1.14f - pillH * 0.5f;
        }
        // Clamp pill inside screen bounds so edge labels (e.g. Flashlight) never clip offscreen
        float margin = Math.max(8f, hs * 0.5f);
        int cw = c.getWidth();
        int ch = c.getHeight();
        if (cw > 0) {
            px = Math.max(pillW * 0.5f + margin, Math.min(cw - pillW * 0.5f - margin, px));
        }
        if (ch > 0) {
            py = Math.max(pillH * 0.5f + margin, Math.min(ch - pillH * 0.5f - margin, py));
        }
        tmp.set(px - pillW * 0.5f, py - pillH * 0.5f, px + pillW * 0.5f, py + pillH * 0.5f);
        fill.setColor(withAlpha(pressed ? 0x7F1D1D : 0x090C12, Math.round((pressed ? 0xCC : 0x9E) * opacity)));
        c.drawRoundRect(tmp, pillH * 0.5f, pillH * 0.5f, fill);
        stroke.setStrokeWidth(Math.max(1f, hs * 0.09f));
        stroke.setColor(withAlpha(pressed ? 0xFCA5A5 : 0xFFFFFF, Math.round((pressed ? 0xCC : 0x3A) * opacity)));
        c.drawRoundRect(tmp, pillH * 0.5f, pillH * 0.5f, stroke);
        text.setColor(withAlpha(pressed ? 0xFFFFFF : 0xF1F5F9, Math.round((pressed ? 0xFF : 0xDE) * opacity)));
        c.drawText(subHint, px, py + hs * 0.35f, text);
    }

    /**
     * Crisp vector PS4 geometric symbol (Triangle, Square, Circle, Cross).
     */
    private static void drawPsSymbol(Canvas c, float cx, float cy, float r, int psSymbol, int color) {
        stroke.setColor(color);
        stroke.setStrokeWidth(Math.max(1.5f, r * 0.24f));
        if (psSymbol == PS_TRIANGLE) {
            path.reset();
            path.moveTo(cx, cy - r * 0.92f);
            path.lineTo(cx + r * 0.96f, cy + r * 0.78f);
            path.lineTo(cx - r * 0.96f, cy + r * 0.78f);
            path.close();
            c.drawPath(path, stroke);
        } else if (psSymbol == PS_SQUARE) {
            float hs = r * 0.80f;
            c.drawRect(cx - hs, cy - hs, cx + hs, cy + hs, stroke);
        } else if (psSymbol == PS_CIRCLE) {
            c.drawCircle(cx, cy, r * 0.86f, stroke);
        } else if (psSymbol == PS_CROSS) {
            float d = r * 0.76f;
            c.drawLine(cx - d, cy - d, cx + d, cy + d, stroke);
            c.drawLine(cx + d, cy - d, cx - d, cy + d, stroke);
        }
    }

    /**
     * Minimalist vector fighting icons (outlined wireframe aesthetic matching PS4 minimalist overlay):
     *  - ICON_SHIELD: Tameng / Guard
     *  - ICON_PUNCH:  Tinju / Pukul
     *  - ICON_KICK:   Tendangan / Kick
     *  - ICON_BEAST:  Cakar / Beast
     */
    public static void drawPublicActionIcon(Canvas c, float cx, float cy, float s, int iconType, int color) {
        drawActionIcon(c, cx, cy, s, iconType, color);
    }

    private static void drawActionIcon(Canvas c, float cx, float cy, float s, int iconType, int color) {
        fill.setColor(color);
        stroke.setColor(color);
        if (iconType == ICON_SHIELD) {
            // Minimalist Shield (Guard / Tameng)
            path.reset();
            path.moveTo(cx, cy - s * 0.92f);
            path.lineTo(cx + s * 0.80f, cy - s * 0.58f);
            path.lineTo(cx + s * 0.74f, cy + s * 0.08f);
            path.quadTo(cx + s * 0.58f, cy + s * 0.70f, cx, cy + s * 0.96f);
            path.quadTo(cx - s * 0.58f, cy + s * 0.70f, cx - s * 0.74f, cy + s * 0.08f);
            path.lineTo(cx - s * 0.80f, cy - s * 0.58f);
            path.close();
            stroke.setStrokeWidth(Math.max(1.8f, s * 0.16f));
            c.drawPath(path, stroke);
            stroke.setStrokeWidth(Math.max(1.2f, s * 0.10f));
            c.drawLine(cx, cy - s * 0.66f, cx, cy + s * 0.68f, stroke);
        } else if (iconType == ICON_PUNCH) {
            // Minimalist Wireframe Fist (Pukul / Punch)
            stroke.setStrokeWidth(Math.max(1.8f, s * 0.15f));
            // Main fist body outline
            tmp.set(cx - s * 0.72f, cy - s * 0.56f, cx + s * 0.72f, cy + s * 0.62f);
            c.drawRoundRect(tmp, s * 0.28f, s * 0.28f, stroke);
            // Knuckle finger dividers
            stroke.setStrokeWidth(Math.max(1.3f, s * 0.11f));
            c.drawLine(cx - s * 0.26f, cy - s * 0.54f, cx - s * 0.26f, cy - s * 0.04f, stroke);
            c.drawLine(cx + s * 0.04f, cy - s * 0.54f, cx + s * 0.04f, cy - s * 0.04f, stroke);
            c.drawLine(cx + s * 0.34f, cy - s * 0.54f, cx + s * 0.34f, cy - s * 0.04f, stroke);
            // Folded thumb bar across lower knuckles
            c.drawLine(cx - s * 0.54f, cy + s * 0.10f, cx + s * 0.32f, cy + s * 0.10f, stroke);
            c.drawLine(cx + s * 0.32f, cy + s * 0.10f, cx + s * 0.32f, cy + s * 0.36f, stroke);
        } else if (iconType == ICON_KICK) {
            // Minimalist Martial-Arts Kick (Tendang / Kick)
            stroke.setStrokeWidth(Math.max(2.2f, s * 0.22f));
            path.reset();
            // Leg & boot striking diagonally up-right
            path.moveTo(cx - s * 0.74f, cy + s * 0.58f);
            path.lineTo(cx - s * 0.08f, cy + s * 0.06f);
            path.lineTo(cx + s * 0.72f, cy - s * 0.28f);
            path.lineTo(cx + s * 0.54f, cy - s * 0.62f);
            c.drawPath(path, stroke);
            // Sleek motion impact lines
            stroke.setStrokeWidth(Math.max(1.3f, s * 0.11f));
            c.drawLine(cx - s * 0.56f, cy - s * 0.28f, cx - s * 0.14f, cy - s * 0.42f, stroke);
            c.drawLine(cx - s * 0.30f, cy - s * 0.62f, cx + s * 0.06f, cy - s * 0.68f, stroke);
        } else if (iconType == ICON_BEAST) {
            // Minimalist Outlined Beast Paw (Beast Transform / Attack)
            stroke.setStrokeWidth(Math.max(1.6f, s * 0.14f));
            tmp.set(cx - s * 0.44f, cy + s * 0.02f, cx + s * 0.44f, cy + s * 0.74f);
            c.drawOval(tmp, stroke);
            float tr = s * 0.16f;
            c.drawCircle(cx - s * 0.56f, cy - s * 0.14f, tr, stroke);
            c.drawCircle(cx - s * 0.21f, cy - s * 0.48f, tr * 1.05f, stroke);
            c.drawCircle(cx + s * 0.21f, cy - s * 0.48f, tr * 1.05f, stroke);
            c.drawCircle(cx + s * 0.56f, cy - s * 0.14f, tr, stroke);
        } else if (iconType == ICON_HAND) {
            // Open Interact Hand (Action)
            stroke.setStrokeWidth(Math.max(1.6f, s * 0.14f));
            tmp.set(cx - s * 0.44f, cy - s * 0.04f, cx + s * 0.44f, cy + s * 0.72f);
            c.drawRoundRect(tmp, s * 0.22f, s * 0.22f, stroke);
            c.drawLine(cx - s * 0.32f, cy - s * 0.06f, cx - s * 0.32f, cy - s * 0.62f, stroke);
            c.drawLine(cx - s * 0.08f, cy - s * 0.06f, cx - s * 0.08f, cy - s * 0.78f, stroke);
            c.drawLine(cx + s * 0.16f, cy - s * 0.06f, cx + s * 0.16f, cy - s * 0.72f, stroke);
            c.drawLine(cx + s * 0.38f, cy + s * 0.02f, cx + s * 0.42f, cy - s * 0.48f, stroke);
            c.drawLine(cx - s * 0.44f, cy + s * 0.34f, cx - s * 0.72f, cy + s * 0.04f, stroke);
        } else if (iconType == ICON_FLASHLIGHT) {
            // Tactical Flashlight + Beam Rays
            stroke.setStrokeWidth(Math.max(1.6f, s * 0.15f));
            path.reset();
            path.moveTo(cx - s * 0.68f, cy + s * 0.52f);
            path.lineTo(cx - s * 0.05f, cy - s * 0.12f);
            path.lineTo(cx + s * 0.26f, cy - s * 0.26f);
            path.lineTo(cx + s * 0.44f, cy - s * 0.08f);
            path.lineTo(cx + s * 0.22f, cy + s * 0.20f);
            path.lineTo(cx - s * 0.46f, cy + s * 0.74f);
            path.close();
            c.drawPath(path, stroke);
            stroke.setStrokeWidth(Math.max(1.3f, s * 0.11f));
            c.drawLine(cx + s * 0.36f, cy - s * 0.44f, cx + s * 0.64f, cy - s * 0.72f, stroke);
            c.drawLine(cx + s * 0.54f, cy - s * 0.22f, cx + s * 0.86f, cy - s * 0.32f, stroke);
            c.drawLine(cx + s * 0.48f, cy + s * 0.06f, cx + s * 0.78f, cy + s * 0.12f, stroke);
        } else if (iconType == ICON_SPRINT) {
            // Running Figure / Dash Silhouette
            stroke.setStrokeWidth(Math.max(1.8f, s * 0.16f));
            c.drawCircle(cx + s * 0.22f, cy - s * 0.64f, s * 0.18f, stroke);
            path.reset();
            path.moveTo(cx + s * 0.10f, cy - s * 0.40f);
            path.lineTo(cx - s * 0.10f, cy + s * 0.10f);
            path.lineTo(cx + s * 0.36f, cy + s * 0.34f);
            path.lineTo(cx + s * 0.24f, cy + s * 0.76f);
            c.drawPath(path, stroke);
            path.reset();
            path.moveTo(cx - s * 0.10f, cy + s * 0.10f);
            path.lineTo(cx - s * 0.46f, cy + s * 0.42f);
            path.lineTo(cx - s * 0.66f, cy + s * 0.70f);
            c.drawPath(path, stroke);
            c.drawLine(cx - s * 0.40f, cy - s * 0.16f, cx + s * 0.56f, cy - s * 0.18f, stroke);
        } else if (iconType == ICON_MAP) {
            // Folded Survival Map + X Mark
            stroke.setStrokeWidth(Math.max(1.6f, s * 0.14f));
            path.reset();
            path.moveTo(cx - s * 0.72f, cy - s * 0.46f);
            path.lineTo(cx - s * 0.24f, cy - s * 0.64f);
            path.lineTo(cx + s * 0.24f, cy - s * 0.46f);
            path.lineTo(cx + s * 0.72f, cy - s * 0.64f);
            path.lineTo(cx + s * 0.72f, cy + s * 0.48f);
            path.lineTo(cx + s * 0.24f, cy + s * 0.66f);
            path.lineTo(cx - s * 0.24f, cy + s * 0.48f);
            path.lineTo(cx - s * 0.72f, cy + s * 0.66f);
            path.close();
            c.drawPath(path, stroke);
            c.drawLine(cx - s * 0.24f, cy - s * 0.62f, cx - s * 0.24f, cy + s * 0.46f, stroke);
            c.drawLine(cx + s * 0.24f, cy - s * 0.44f, cx + s * 0.24f, cy + s * 0.64f, stroke);
        } else if (iconType == ICON_CROSSHAIR) {
            // Weapon Aim / Ready Reticle (R2)
            stroke.setStrokeWidth(Math.max(1.6f, s * 0.15f));
            c.drawCircle(cx, cy, s * 0.56f, stroke);
            c.drawCircle(cx, cy, s * 0.14f, fill);
            c.drawLine(cx, cy - s * 0.88f, cx, cy - s * 0.34f, stroke);
            c.drawLine(cx, cy + s * 0.34f, cx, cy + s * 0.88f, stroke);
            c.drawLine(cx - s * 0.88f, cy, cx - s * 0.34f, cy, stroke);
            c.drawLine(cx + s * 0.34f, cy, cx + s * 0.88f, cy, stroke);
        } else if (iconType == ICON_EYE) {
            // Search / Camera Look Eye (L2)
            stroke.setStrokeWidth(Math.max(1.6f, s * 0.15f));
            path.reset();
            path.moveTo(cx - s * 0.82f, cy);
            path.quadTo(cx, cy - s * 0.72f, cx + s * 0.82f, cy);
            path.quadTo(cx, cy + s * 0.72f, cx - s * 0.82f, cy);
            path.close();
            c.drawPath(path, stroke);
            c.drawCircle(cx, cy, s * 0.24f, stroke);
            c.drawCircle(cx, cy, s * 0.10f, fill);
        } else if (iconType == ICON_BAG) {
            // SH4 Equip / Inventory Bag (Y)
            stroke.setStrokeWidth(Math.max(1.6f, s * 0.15f));
            tmp.set(cx - s * 0.64f, cy - s * 0.24f, cx + s * 0.64f, cy + s * 0.66f);
            c.drawRoundRect(tmp, s * 0.16f, s * 0.16f, stroke);
            tmp.set(cx - s * 0.32f, cy - s * 0.66f, cx + s * 0.32f, cy - s * 0.04f);
            c.drawArc(tmp, 180f, 180f, false, stroke);
            c.drawLine(cx - s * 0.60f, cy + s * 0.12f, cx + s * 0.60f, cy + s * 0.12f, stroke);
            c.drawCircle(cx, cy + s * 0.12f, s * 0.11f, fill);
        } else if (iconType == ICON_CANCEL) {
            // SH4 Cancel / Evade Back Arrow (B)
            stroke.setStrokeWidth(Math.max(1.8f, s * 0.17f));
            path.reset();
            path.moveTo(cx - s * 0.12f, cy - s * 0.56f);
            path.lineTo(cx - s * 0.64f, cy - s * 0.10f);
            path.lineTo(cx - s * 0.12f, cy + s * 0.36f);
            c.drawPath(path, stroke);
            path.reset();
            path.moveTo(cx - s * 0.58f, cy - s * 0.10f);
            path.lineTo(cx + s * 0.26f, cy - s * 0.10f);
            path.quadTo(cx + s * 0.68f, cy - s * 0.10f, cx + s * 0.68f, cy + s * 0.34f);
            path.quadTo(cx + s * 0.68f, cy + s * 0.64f, cx + s * 0.24f, cy + s * 0.64f);
            c.drawPath(path, stroke);
        } else if (iconType == ICON_STEP_L || iconType == ICON_STEP_R) {
            // Sidestep Chevron (L1 / R1)
            float dir = (iconType == ICON_STEP_L) ? -1f : 1f;
            stroke.setStrokeWidth(Math.max(1.6f, s * 0.17f));
            path.reset();
            path.moveTo(cx - dir * s * 0.20f, cy - s * 0.52f);
            path.lineTo(cx + dir * s * 0.36f, cy);
            path.lineTo(cx - dir * s * 0.20f, cy + s * 0.52f);
            c.drawPath(path, stroke);
            c.drawLine(cx - dir * s * 0.56f, cy, cx + dir * s * 0.26f, cy, stroke);
        }
    }

    /**
     * AAA Mobile tactical shoulder/trigger button (L2 / L1 / R2 / R1) with optional action icon & hint.
     */
    public static void drawMinimalShoulderPill(Canvas c, RectF bounds, String badge, String label,
                                               boolean isTrigger, boolean isRightSide,
                                               boolean pressed, boolean selectedForEdit, float opacity) {
        drawMinimalShoulderPill(c, bounds, badge, label, ICON_NONE, isTrigger, isRightSide, pressed, selectedForEdit, opacity);
    }

    public static void drawMinimalShoulderPill(Canvas c, RectF bounds, String badge, String label, int iconType,
                                               boolean isTrigger, boolean isRightSide,
                                               boolean pressed, boolean selectedForEdit, float opacity) {
        float h = bounds.height();
        float corner = h * 0.5f;

        // Subtle crimson press glow behind tactical shoulder
        if (pressed) {
            tmp.set(bounds.left - h * 0.10f, bounds.top - h * 0.10f, bounds.right + h * 0.10f, bounds.bottom + h * 0.10f);
            fill.setColor(withAlpha(0xEF4444, Math.round(0x3A * opacity)));
            c.drawRoundRect(tmp, corner * 1.15f, corner * 1.15f, fill);
        }

        fill.setColor(withAlpha(pressed ? 0x2B0C10 : 0x0A0D14, Math.round((pressed ? 0xD2 : 0x9A) * opacity)));
        c.drawRoundRect(bounds, corner, corner, fill);

        // Top specular bevel hairline
        stroke.setStrokeWidth(Math.max(1.0f, h * 0.032f));
        stroke.setColor(withAlpha(0xFFFFFF, Math.round((pressed ? 0x7A : 0x36) * opacity)));
        c.drawLine(bounds.left + corner * 0.7f, bounds.top + h * 0.10f,
                   bounds.right - corner * 0.7f, bounds.top + h * 0.10f, stroke);

        stroke.setStrokeWidth(Math.max(1.6f, h * (selectedForEdit ? 0.085f : (pressed ? 0.062f : 0.048f))));
        stroke.setColor(selectedForEdit ? 0xFFFFD43B
                : withAlpha(pressed ? 0xEF4444 : 0xE2E8F0, Math.round((pressed ? 0xFF : 0xB8) * opacity)));
        c.drawRoundRect(bounds, corner, corner, stroke);

        // Subtle Silent Hill moss & dried-blood patina flecks on shoulder capsule ends
        float mossX = isRightSide ? (bounds.left + corner * 0.42f) : (bounds.right - corner * 0.42f);
        fill.setColor(withAlpha(0x3B5943, Math.round(0xA4 * opacity)));
        c.drawCircle(mossX, bounds.top + h * 0.14f, h * 0.085f, fill);
        c.drawCircle(mossX + (isRightSide ? h * 0.10f : -h * 0.10f), bounds.top + h * 0.08f, h * 0.055f, fill);
        float bloodX = isRightSide ? (bounds.right - corner * 0.36f) : (bounds.left + corner * 0.36f);
        fill.setColor(withAlpha(pressed ? 0xDC2626 : 0x8F181D, Math.round(0xB8 * opacity)));
        c.drawCircle(bloodX, bounds.bottom - h * 0.10f, h * 0.075f, fill);
        c.drawCircle(bloodX + (isRightSide ? -h * 0.10f : h * 0.10f), bounds.bottom - h * 0.04f, h * 0.048f, fill);

        int fg = withAlpha(pressed ? 0xFFFEE2E2 : 0xFFF8FAFC, Math.round((pressed ? 0xFF : 0xEE) * opacity));
        if (iconType != ICON_NONE && label != null && !label.isEmpty()) {
            // AAA Mobile pill layout: [Icon] [Action Label] + tiny L2/R2 tag
            float iconR = h * 0.28f;
            float iconX = bounds.left + h * 0.52f;
            drawActionIcon(c, iconX, bounds.centerY(), iconR, iconType, fg);
            text.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
            text.setTextAlign(Paint.Align.LEFT);
            float lts = h * 0.34f;
            text.setTextSize(lts);
            text.setColor(fg);
            c.drawText(label, iconX + iconR * 1.45f, bounds.centerY() + lts * 0.35f, text);
            text.setTextAlign(Paint.Align.CENTER);
            return;
        }

        if (label == null || label.isEmpty()) {
            if (iconType != ICON_NONE) {
                float iconR = h * 0.25f;
                drawActionIcon(c, bounds.left + h * 0.48f, bounds.centerY(), iconR, iconType, fg);
                float ts = h * 0.38f;
                text.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
                text.setTextAlign(Paint.Align.LEFT);
                text.setTextSize(ts);
                text.setColor(fg);
                c.drawText(badge, bounds.left + h * 0.86f, bounds.centerY() + ts * 0.35f, text);
                text.setTextAlign(Paint.Align.CENTER);
            } else {
                float ts = h * 0.44f;
                text.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
                text.setTextAlign(Paint.Align.CENTER);
                text.setTextSize(ts);
                text.setColor(fg);
                c.drawText(badge, bounds.centerX(), bounds.centerY() + ts * 0.35f, text);
            }
            return;
        }

        // Badge + label pill
        float pad = h * 0.16f;
        float bw = Math.max(h * 0.82f, h * 0.38f * badge.length());
        float bh = h - pad * 2f;
        tmp.set(bounds.left + pad, bounds.top + pad, bounds.left + pad + bw, bounds.bottom - pad);
        badgeFill.setColor(withAlpha(pressed ? 0xEF4444 : 0xFFFFFF, Math.round((pressed ? 0xEE : 0xD0) * opacity)));
        c.drawRoundRect(tmp, bh * 0.38f, bh * 0.38f, badgeFill);

        float bts = bh * 0.52f;
        badgeText.setTextSize(bts);
        badgeText.setColor(withAlpha(pressed ? 0xFFFFFF : 0x0D1117, Math.round(0xF5 * opacity)));
        c.drawText(badge, tmp.centerX(), tmp.centerY() + bts * 0.36f, badgeText);

        text.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        text.setTextAlign(Paint.Align.LEFT);
        float lts = h * 0.36f;
        text.setTextSize(lts);
        text.setColor(fg);
        c.drawText(label, tmp.right + h * 0.22f, bounds.centerY() + lts * 0.35f, text);
        text.setTextAlign(Paint.Align.CENTER);
    }

    /**
     * Minimalist bottom-center trio of translucent circular icon buttons matching reference UI:
     *   [ — (Select/Back) ]   [ ⚙ (Menu/Settings) ]   [ ▸ (Start) ]
     */
    public static void drawMinimalBottomBar(Canvas c, RectF bounds,
                                            boolean backPressed, boolean menuPressed, boolean startPressed,
                                            boolean selectedForEdit, float opacity) {
        float h = bounds.height();
        float r = h * 0.48f;
        float cy = bounds.centerY();
        float cxMenu = bounds.centerX();
        float gap = r * 2.65f;
        float cxBack = cxMenu - gap;
        float cxStart = cxMenu + gap;

        if (selectedForEdit) {
            stroke.setStrokeWidth(Math.max(1.5f, h * 0.055f));
            stroke.setColor(0xFFFFD43B);
            c.drawRoundRect(bounds, h * 0.5f, h * 0.5f, stroke);
        }

        // 1. Left circle: Back / Select (—)
        drawMiniIconButton(c, cxBack, cy, r, backPressed, opacity);
        stroke.setStrokeWidth(Math.max(1.8f, r * 0.14f));
        stroke.setColor(withAlpha(0xFFFFFF, Math.round((backPressed ? 0xFF : 0xDC) * opacity)));
        c.drawLine(cxBack - r * 0.34f, cy, cxBack + r * 0.34f, cy, stroke);

        // 2. Center circle: Settings / Menu (⚙ minimalist gear)
        drawMiniIconButton(c, cxMenu, cy, r, menuPressed, opacity);
        drawGearIcon(c, cxMenu, cy, r * 0.44f, withAlpha(0xFFFFFF, Math.round((menuPressed ? 0xFF : 0xE6) * opacity)));

        // 3. Right circle: Start (▸ minimalist play triangle)
        drawMiniIconButton(c, cxStart, cy, r, startPressed, opacity);
        path.reset();
        path.moveTo(cxStart - r * 0.22f, cy - r * 0.32f);
        path.lineTo(cxStart + r * 0.34f, cy);
        path.lineTo(cxStart - r * 0.22f, cy + r * 0.32f);
        path.close();
        stroke.setStrokeWidth(Math.max(1.6f, r * 0.12f));
        stroke.setColor(withAlpha(0xFFFFFF, Math.round((startPressed ? 0xFF : 0xE6) * opacity)));
        c.drawPath(path, stroke);
    }

    private static void drawMiniIconButton(Canvas c, float cx, float cy, float r, boolean pressed, float opacity) {
        fill.setColor(withAlpha(pressed ? 0xFFFFFF : 0x090C12, Math.round((pressed ? 0x3C : 0x26) * opacity)));
        c.drawCircle(cx, cy, r, fill);
        stroke.setStrokeWidth(Math.max(1.3f, r * 0.08f));
        stroke.setColor(withAlpha(0xFFFFFF, Math.round((pressed ? 0xFF : 0x8E) * opacity)));
        c.drawCircle(cx, cy, r, stroke);
    }

    private static void drawGearIcon(Canvas c, float cx, float cy, float r, int color) {
        stroke.setColor(color);
        stroke.setStrokeWidth(Math.max(1.5f, r * 0.24f));
        c.drawCircle(cx, cy, r * 0.56f, stroke);
        // 6 crisp minimalist radial gear teeth
        for (int i = 0; i < 6; i++) {
            double ang = i * Math.PI / 3.0;
            float cos = (float) Math.cos(ang), sin = (float) Math.sin(ang);
            c.drawLine(cx + cos * r * 0.66f, cy + sin * r * 0.66f,
                       cx + cos * r * 1.04f, cy + sin * r * 1.04f, stroke);
        }
    }

    /**
     * Minimalist PS4 Split-Petal D-Pad matching reference screenshot:
     * 4 clean translucent outlined rounded directional petals around an open center gap.
     */
    public static void drawMinimalDpad(Canvas c, float cx, float cy, float r, int dirMask,
                                       boolean selectedForEdit, float opacity) {
        if (selectedForEdit) {
            stroke.setStrokeWidth(Math.max(1.6f, r * 0.045f));
            stroke.setColor(0xFFFFD43B);
            c.drawCircle(cx, cy, r * 1.05f, stroke);
        }
        float sw = Math.max(1.5f, r * 0.036f);
        drawDpadPetal(c, cx, cy, r, 0, (dirMask & 1) != 0, sw, opacity); // UP
        drawDpadPetal(c, cx, cy, r, 1, (dirMask & 2) != 0, sw, opacity); // DOWN
        drawDpadPetal(c, cx, cy, r, 2, (dirMask & 4) != 0, sw, opacity); // LEFT
        drawDpadPetal(c, cx, cy, r, 3, (dirMask & 8) != 0, sw, opacity); // RIGHT
    }

    private static void drawDpadPetal(Canvas c, float cx, float cy, float r, int dir,
                                      boolean active, float sw, float opacity) {
        // Classic PS4/Dolphin rounded-tapered directional petal pointing toward center
        float gap = r * 0.22f;     // inner open gap from center
        float tip = r * 0.34f;     // inner tapered shoulder
        float outer = r * 0.98f;   // outer edge
        float halfW = r * 0.26f;   // petal half-width
        float cr = r * 0.14f;      // outer corner roundness

        path.reset();
        if (dir == 0) { // UP
            path.moveTo(cx, cy - gap);
            path.lineTo(cx + halfW, cy - tip);
            path.lineTo(cx + halfW, cy - outer + cr);
            path.quadTo(cx + halfW, cy - outer, cx + halfW - cr, cy - outer);
            path.lineTo(cx - halfW + cr, cy - outer);
            path.quadTo(cx - halfW, cy - outer, cx - halfW, cy - outer + cr);
            path.lineTo(cx - halfW, cy - tip);
        } else if (dir == 1) { // DOWN
            path.moveTo(cx, cy + gap);
            path.lineTo(cx + halfW, cy + tip);
            path.lineTo(cx + halfW, cy + outer - cr);
            path.quadTo(cx + halfW, cy + outer, cx + halfW - cr, cy + outer);
            path.lineTo(cx - halfW + cr, cy + outer);
            path.quadTo(cx - halfW, cy + outer, cx - halfW, cy + outer - cr);
            path.lineTo(cx - halfW, cy + tip);
        } else if (dir == 2) { // LEFT
            path.moveTo(cx - gap, cy);
            path.lineTo(cx - tip, cy - halfW);
            path.lineTo(cx - outer + cr, cy - halfW);
            path.quadTo(cx - outer, cy - halfW, cx - outer, cy - halfW + cr);
            path.lineTo(cx - outer, cy + halfW - cr);
            path.quadTo(cx - outer, cy + halfW, cx - outer + cr, cy + halfW);
            path.lineTo(cx - tip, cy + halfW);
        } else { // RIGHT
            path.moveTo(cx + gap, cy);
            path.lineTo(cx + tip, cy - halfW);
            path.lineTo(cx + outer - cr, cy - halfW);
            path.quadTo(cx + outer, cy - halfW, cx + outer, cy - halfW + cr);
            path.lineTo(cx + outer, cy + halfW - cr);
            path.quadTo(cx + outer, cy + halfW, cx + outer - cr, cy + halfW);
            path.lineTo(cx + tip, cy + halfW);
        }
        path.close();

        fill.setColor(withAlpha(active ? 0xFFFFFF : 0x090C12, Math.round((active ? 0x42 : 0x22) * opacity)));
        c.drawPath(path, fill);

        stroke.setStrokeWidth(sw);
        stroke.setColor(withAlpha(0xFFFFFF, Math.round((active ? 0xFF : 0xA6) * opacity)));
        c.drawPath(path, stroke);
    }

    /**
     * Minimalist hollow translucent analog stick matching reference screenshot:
     * Clean thin outer boundary ring + simple soft translucent white thumb circle.
     */
    public static void drawMinimalStick(Canvas c, float cx, float cy, float wellR,
                                        float tiltX, float tiltY, String badge, String hint,
                                        boolean active, boolean selectedForEdit, float opacity) {
        // AAA Mobile floating analog stick with crimson active rim + directional indicator
        fill.setColor(withAlpha(0x090C12, Math.round((active ? 0x4C : 0x26) * opacity)));
        c.drawCircle(cx, cy, wellR, fill);

        // Subtle inner cross guide ticks
        stroke.setStrokeWidth(Math.max(1.0f, wellR * 0.018f));
        stroke.setColor(withAlpha(0xFFFFFF, Math.round((active ? 0x42 : 0x22) * opacity)));
        c.drawCircle(cx, cy, wellR * 0.56f, stroke);

        // Outer ring (crimson glow when active)
        stroke.setStrokeWidth(Math.max(1.6f, wellR * (selectedForEdit ? 0.055f : (active ? 0.038f : 0.028f))));
        stroke.setColor(selectedForEdit ? 0xFFFFD43B
                : withAlpha(active ? 0xEF4444 : 0xFFFFFF, Math.round((active ? 0xEE : 0x8A) * opacity)));
        c.drawCircle(cx, cy, wellR, stroke);

        // Tactile mobile thumbstick cap with specular highlight ring
        float capR = wellR * 0.32f;
        float capX = cx + tiltX * wellR * 0.62f;
        float capY = cy + tiltY * wellR * 0.62f;

        if (active) {
            fill.setColor(withAlpha(0xEF4444, Math.round(0x36 * opacity)));
            c.drawCircle(capX, capY, capR * 1.24f, fill);
        }
        fill.setColor(withAlpha(active ? 0xFEE2E2 : 0xE2E8F0, Math.round((active ? 0xCC : 0x80) * opacity)));
        c.drawCircle(capX, capY, capR, fill);

        stroke.setStrokeWidth(Math.max(1.4f, capR * 0.10f));
        stroke.setColor(withAlpha(active ? 0xEF4444 : 0xFFFFFF, Math.round((active ? 0xFF : 0xB8) * opacity)));
        c.drawCircle(capX, capY, capR, stroke);
        stroke.setStrokeWidth(Math.max(1.0f, capR * 0.06f));
        stroke.setColor(withAlpha(0xFFFFFF, Math.round((active ? 0xB0 : 0x60) * opacity)));
        c.drawCircle(capX, capY, capR * 0.52f, stroke);
    }

    // ---- Minimalist Black & Red Android View Drawables (Settings, HUD, Layout Editor)

    public static GradientDrawable makeGlassPanel(float cornerPx, boolean accent) {
        GradientDrawable gd = new GradientDrawable();
        gd.setColor(accent ? 0xFFDC2626 : 0xF20A0A0D);
        gd.setCornerRadius(cornerPx);
        gd.setStroke(accent ? 0 : 2, accent ? Color.TRANSPARENT : 0x44DC2626);
        return gd;
    }

    public static GradientDrawable makeGlassChip(float cornerPx, boolean selected) {
        GradientDrawable gd = new GradientDrawable();
        gd.setColor(selected ? 0x29DC2626 : 0xE6121216);
        gd.setCornerRadius(cornerPx);
        gd.setStroke(selected ? 2 : 1, selected ? 0xE6EF4444 : 0x1AFFFFFF);
        return gd;
    }

    public static GradientDrawable makeTabPill(float cornerPx, boolean active) {
        GradientDrawable gd = new GradientDrawable();
        gd.setColor(active ? 0xFFDC2626 : 0xCC121216);
        gd.setCornerRadius(cornerPx);
        if (!active) gd.setStroke(1, 0x22FFFFFF);
        return gd;
    }

    public static GradientDrawable makeValueBadge(float cornerPx, boolean activeOn) {
        GradientDrawable gd = new GradientDrawable();
        gd.setColor(activeOn ? 0x2ADC2626 : 0x14FFFFFF);
        gd.setCornerRadius(cornerPx);
        gd.setStroke(1, activeOn ? 0x88EF4444 : 0x1EFFFFFF);
        return gd;
    }

    public static GradientDrawable makeCoverFrame(float cornerPx, boolean focused) {
        GradientDrawable gd = new GradientDrawable();
        gd.setColor(0xFF0E0E12);
        gd.setCornerRadius(cornerPx);
        gd.setStroke(focused ? 4 : 2, focused ? 0xFFEF4444 : 0x2EFFFFFF);
        return gd;
    }

    public static GradientDrawable makeBadgeChip(float cornerPx) {
        GradientDrawable gd = new GradientDrawable();
        gd.setColor(0xFFDC2626);
        gd.setCornerRadius(cornerPx);
        return gd;
    }
}
