package com.shcollection.port;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.view.View;

/**
 * Custom 2:3 game banner view with:
 *  - Rounded poster artwork + top glass rim sheen + bottom title gradient
 *  - Focused crimson halo rim glow
 *  - Top-right status pill (READY / NO ISO / COMING SOON)
 *  - Realistic soft contact shadow AND vertically mirrored floor reflection underneath!
 */
public final class ReflectedPosterCard extends View {
    public static final int STATUS_READY = 0;
    public static final int STATUS_NO_ISO = 1;
    public static final int STATUS_COMING_SOON = 2;

    private Bitmap poster;
    private String badgeText = "";
    private String numeral = "";
    private int status = STATUS_NO_ISO;
    private boolean focusedCard = false;
    private int accentColor = 0xFFDC2626;

    private final float density;
    private final Paint imgPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint borderPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint glowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint shadowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint maskPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint badgeBgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint badgeDotPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint badgeTextPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint numeralPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint sheenPaint = new Paint(Paint.ANTI_ALIAS_FLAG);

    private final Path clipPath = new Path();
    private final Path reflClipPath = new Path();
    private final Rect srcRect = new Rect();
    private final RectF cardRect = new RectF();
    private final RectF reflRect = new RectF();
    private final RectF badgeRect = new RectF();

    public ReflectedPosterCard(Context ctx) {
        super(ctx);
        this.density = ctx.getResources().getDisplayMetrics().density;

        borderPaint.setStyle(Paint.Style.STROKE);
        glowPaint.setStyle(Paint.Style.STROKE);

        maskPaint.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.DST_IN));

        badgeBgPaint.setStyle(Paint.Style.FILL);
        badgeDotPaint.setStyle(Paint.Style.FILL);

        badgeTextPaint.setTypeface(Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD));
        badgeTextPaint.setTextSize(8.5f * density);
        badgeTextPaint.setColor(0xFFF8FAFC);

        numeralPaint.setTypeface(Typeface.create(Typeface.SERIF, Typeface.BOLD));
        numeralPaint.setTextSize(11f * density);
        numeralPaint.setLetterSpacing(0.14f);
        numeralPaint.setColor(0xD8F8FAFC);

        // Allow reflection/glow outside tight bounds cleanly
        setLayerType(LAYER_TYPE_HARDWARE, null);
    }

    public void configure(Bitmap posterBmp, String romanNumeral, int accent, int statusCode) {
        this.poster = posterBmp;
        this.numeral = romanNumeral;
        this.accentColor = accent;
        setStatus(statusCode);
    }

    public void setStatus(int statusCode) {
        this.status = statusCode;
        if (statusCode == STATUS_READY) badgeText = "READY";
        else if (statusCode == STATUS_COMING_SOON) badgeText = "SOON";
        else badgeText = "NO ISO";
        invalidate();
    }

    public void setFocusedCard(boolean focused) {
        if (this.focusedCard != focused) {
            this.focusedCard = focused;
            invalidate();
        }
    }

    @Override
    protected void onDraw(Canvas canvas) {
        int w = getWidth();
        int h = getHeight();
        if (w <= 0 || h <= 0) return;

        float padX = 7f * density;
        float padTop = 7f * density;
        // Top 73% is the main poster card; bottom 27% is the contact shadow + mirror floor reflection
        float cardW = w - padX * 2f;
        float cardH = (h - padTop) * 0.72f;
        float corner = 13f * density;
        float reflectionGap = 5f * density;
        float reflectionH = Math.max(12f, h - (padTop + cardH + reflectionGap));

        cardRect.set(padX, padTop, padX + cardW, padTop + cardH);
        reflRect.set(padX, cardRect.bottom + reflectionGap, padX + cardW, cardRect.bottom + reflectionGap + reflectionH);

        // 1. Soft floor contact shadow directly beneath the poster banner
        float shadowCy = cardRect.bottom + reflectionGap * 0.75f;
        shadowPaint.setShader(new RadialGradient(
                cardRect.centerX(), shadowCy, cardW * 0.56f,
                new int[] {focusedCard ? 0xD8000000 : 0x99000000, 0x00000000},
                new float[] {0.0f, 1.0f},
                Shader.TileMode.CLAMP));
        canvas.save();
        canvas.scale(1.0f, 0.24f, cardRect.centerX(), shadowCy);
        canvas.drawCircle(cardRect.centerX(), shadowCy, cardW * 0.56f, shadowPaint);
        canvas.restore();

        // 2. Vertically mirrored floor reflection of the poster with smooth gradient alpha fade
        if (poster != null && !poster.isRecycled()) {
            int save = canvas.saveLayer(reflRect, null);

            reflClipPath.reset();
            reflClipPath.addRoundRect(reflRect, corner, corner, Path.Direction.CW);
            canvas.clipPath(reflClipPath);

            // Mirror the poster vertically anchored right below card bottom
            canvas.save();
            canvas.translate(0f, reflRect.top + cardRect.bottom);
            canvas.scale(1.0f, -1.0f);
            drawBitmapCenterCrop(canvas, poster, cardRect, focusedCard ? 235 : 165);
            canvas.restore();

            // Subtle accent tint on floor reflection when focused
            if (focusedCard) {
                sheenPaint.setShader(new LinearGradient(
                        0, reflRect.top, 0, reflRect.bottom,
                        (accentColor & 0x00FFFFFF) | 0x22000000,
                        0x00000000,
                        Shader.TileMode.CLAMP));
                canvas.drawRect(reflRect, sheenPaint);
            }

            // Linear fade mask (glossy mirror -> dissolves cleanly into dark floor)
            maskPaint.setShader(new LinearGradient(
                    0, reflRect.top, 0, reflRect.bottom,
                    new int[] {focusedCard ? 0xB8000000 : 0x72000000, 0x42000000, 0x00000000},
                    new float[] {0.0f, 0.48f, 1.0f},
                    Shader.TileMode.CLAMP));
            canvas.drawRect(reflRect, maskPaint);

            canvas.restoreToCount(save);
        }

        // 3. Outer subtle glow halo around focused banner
        if (focusedCard) {
            glowPaint.setColor((accentColor & 0x00FFFFFF) | 0x45000000);
            glowPaint.setStrokeWidth(7f * density);
            canvas.drawRoundRect(cardRect, corner, corner, glowPaint);

            glowPaint.setColor((accentColor & 0x00FFFFFF) | 0x88000000);
            glowPaint.setStrokeWidth(2.6f * density);
            canvas.drawRoundRect(cardRect, corner, corner, glowPaint);
        }

        // 4. Main Poster Artwork (center-cropped inside rounded rect)
        canvas.save();
        clipPath.reset();
        clipPath.addRoundRect(cardRect, corner, corner, Path.Direction.CW);
        canvas.clipPath(clipPath);

        if (poster != null && !poster.isRecycled()) {
            drawBitmapCenterCrop(canvas, poster, cardRect, focusedCard ? 255 : 210);
        } else {
            sheenPaint.setShader(null);
            sheenPaint.setColor(0xFF14171F);
            canvas.drawRect(cardRect, sheenPaint);
        }

        // Top subtle diagonal glass sheen
        sheenPaint.setShader(new LinearGradient(
                cardRect.left, cardRect.top, cardRect.right, cardRect.top + cardH * 0.45f,
                new int[] {0x26FFFFFF, 0x00FFFFFF},
                new float[] {0.0f, 1.0f},
                Shader.TileMode.CLAMP));
        canvas.drawRect(cardRect.left, cardRect.top, cardRect.right, cardRect.top + cardH * 0.45f, sheenPaint);

        // Bottom dark legibility scrim + roman numeral footer
        sheenPaint.setShader(new LinearGradient(
                0, cardRect.bottom - cardH * 0.30f, 0, cardRect.bottom,
                new int[] {0x00000000, 0xCC06070B},
                new float[] {0.0f, 1.0f},
                Shader.TileMode.CLAMP));
        canvas.drawRect(cardRect.left, cardRect.bottom - cardH * 0.30f, cardRect.right, cardRect.bottom, sheenPaint);

        if (numeral != null && !numeral.isEmpty()) {
            canvas.drawText(numeral, cardRect.left + 11f * density, cardRect.bottom - 10f * density, numeralPaint);
        }

        // Top-right minimalist status pill
        float tw = badgeTextPaint.measureText(badgeText);
        float pillW = tw + 20f * density;
        float pillH = 18f * density;
        badgeRect.set(cardRect.right - pillW - 8f * density, cardRect.top + 8f * density,
                cardRect.right - 8f * density, cardRect.top + 8f * density + pillH);
        badgeBgPaint.setColor(0xC8090B10);
        canvas.drawRoundRect(badgeRect, pillH * 0.5f, pillH * 0.5f, badgeBgPaint);

        int dotColor = (status == STATUS_READY) ? 0xFF22C55E
                : (status == STATUS_COMING_SOON) ? 0xFFEF4444 : 0xFFF59E0B;
        badgeDotPaint.setColor(dotColor);
        canvas.drawCircle(badgeRect.left + 7.5f * density, badgeRect.centerY(), 2.8f * density, badgeDotPaint);

        float textBaseY = badgeRect.centerY() - (badgeTextPaint.descent() + badgeTextPaint.ascent()) * 0.5f;
        canvas.drawText(badgeText, badgeRect.left + 13.5f * density, textBaseY, badgeTextPaint);

        canvas.restore();

        // 5. Crisp inner rim stroke
        borderPaint.setColor(focusedCard ? 0xE6F8FAFC : 0x38FFFFFF);
        borderPaint.setStrokeWidth((focusedCard ? 1.5f : 1.0f) * density);
        canvas.drawRoundRect(cardRect, corner, corner, borderPaint);
    }

    private void drawBitmapCenterCrop(Canvas canvas, Bitmap bmp, RectF dst, int alpha) {
        float bw = bmp.getWidth();
        float bh = bmp.getHeight();
        float dstAspect = dst.width() / dst.height();
        float bmpAspect = bw / bh;
        int sx, sy, sw, sh;
        if (bmpAspect > dstAspect) {
            sh = (int) bh;
            sw = (int) (bh * dstAspect);
            sx = (int) ((bw - sw) * 0.5f);
            sy = 0;
        } else {
            sw = (int) bw;
            sh = (int) (bw / dstAspect);
            sx = 0;
            sy = (int) ((bh - sh) * 0.35f);
        }
        srcRect.set(sx, sy, sx + sw, sy + sh);
        imgPaint.setAlpha(alpha);
        canvas.drawBitmap(bmp, srcRect, dst, imgPaint);
    }
}
