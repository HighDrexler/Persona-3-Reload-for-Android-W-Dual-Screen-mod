package com.nxnative.p3r;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.os.SystemClock;
import android.view.DisplayCutout;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;

/** Touch, drawn over the game. Every button is a small view of its own, and a stick that moves is moved, not drawn anew: as one view the size of the window all of it was drawn again for each move of a finger
 *  (5.6 million pixels up to 120 times a second on a Fold 8), on the GPU the game needs. */
final class TouchView extends ViewGroup {
    final Touch t = new Touch(); private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path arrow = new Path(); private final int[] at = new int[2]; private boolean shown, later; private long last;
    private static final int[] ARROWS = {Pads.RIGHT, Pads.DOWN, Pads.LEFT, Pads.UP}; private static final int EVERY = 15;   // ms between two looks while a finger only moves; the game gets every move
    private final int pad = t.keys.length, sticks = pad + 1; private final Part[] parts = new Part[sticks + 4];   // the keys, the D-pad, then the left stick's rim and knob and the camera's

    /** One of them, in the middle of its own small square. lit: which of its parts are pressed. */
    private final class Part extends View {
        final int i; int side, lit = -1; float r;
        Part(Context c, int i) { super(c); this.i = i; }
        @Override protected void onDraw(Canvas c) {
            c.translate(side / 2f, side / 2f); disc(c, r, i != pad && lit != 0);
            if (i < pad) { String n = t.keys[i].name; p.setColor(0xc0ffffff); p.setTextSize(r * (n.length() > 1 ? .75f : .95f)); c.drawText(n, 0, -(p.ascent() + p.descent()) / 2, p); }
            if (i == pad) for (int k = 0; k < 4; k++) { arrow.rewind(); arrow.moveTo(r * .86f, 0); arrow.lineTo(r * .5f, -r * .24f); arrow.lineTo(r * .5f, r * .24f); arrow.close(); p.setColor((lit >> k & 1) != 0 ? 0xf063b9ff : 0xa0ffffff); c.drawPath(arrow, p); c.rotate(90); }
        }
    }
    TouchView(Context c) {
        super(c); setWillNotDraw(false);   // the system asks a window but once which parts of it are empty; without this a knob would vanish where none was then
        setVisibility(GONE); p.setTextAlign(Paint.Align.CENTER); p.setTypeface(Typeface.DEFAULT_BOLD); for (int i = 0; i < parts.length; i++) addView(parts[i] = new Part(c, i));
    }
    boolean shown() { return shown; }
    void show(boolean on) { if (on == shown) return; shown = on; t.clear(); setVisibility(on ? VISIBLE : GONE); look(); }
    void clear() { t.clear(); look(); }
    private void place(int w, int h) {
        DisplayCutout c = getRootWindowInsets() == null ? null : getRootWindowInsets().getDisplayCutout(); getLocationInWindow(at); int all = getRootView().getWidth(), l = c == null ? 0 : Math.max(0, c.getSafeInsetLeft() - at[0]), r = c == null ? 0 : Math.max(0, c.getSafeInsetRight() - (all - at[0] - w));
        t.size(w, h, getResources().getDisplayMetrics().density, l, r); setSystemGestureExclusionRects(java.util.Arrays.asList(new Rect(0, h / 2, w / 6, h), new Rect(w - w / 6, h / 2, w, h))); look();
    }
    @Override protected void onLayout(boolean changed, int l, int tp, int r, int b) { if (r > l && b > tp) { if (changed) t.clear(); place(r - l, b - tp); } for (Part q : parts) q.layout(0, 0, q.side, q.side); }
    @Override public android.view.WindowInsets onApplyWindowInsets(android.view.WindowInsets i) { if (getWidth() > 0) post(() -> place(getWidth(), getHeight())); return super.onApplyWindowInsets(i); }

    void touch(MotionEvent m) {
        getLocationInWindow(at); int a = m.getActionMasked(), i = m.getActionIndex();
        if (a == MotionEvent.ACTION_CANCEL) t.clear();
        else if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) { if (a == MotionEvent.ACTION_DOWN) t.clear(); t.down(m.getPointerId(i), m.getX(i) - at[0], m.getY(i) - at[1]); }
        else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_POINTER_UP) t.up(m.getPointerId(i));
        else if (a == MotionEvent.ACTION_MOVE) for (int k = 0; k < m.getPointerCount(); k++) t.move(m.getPointerId(k), m.getX(k) - at[0], m.getY(k) - at[1]);
        long since = SystemClock.uptimeMillis() - last;
        if (a != MotionEvent.ACTION_MOVE || since >= EVERY) look(); else if (!later) { later = true; postDelayed(this::look, EVERY - since); }
    }
    /** Every part to where it is now; one that has not changed costs nothing. */
    private void look() {
        later = false; if (!shown || t.sr == 0) return; last = SystemClock.uptimeMillis(); int n = 0, arrows = 0; for (int k = 0; k < 4; k++) if ((t.buttons & ARROWS[k]) != 0) arrows |= 1 << k;
        for (Touch.Key k : t.keys) put(n++, true, k.x, k.y, k.r, (t.buttons & k.bit) != 0 ? 1 : 0);
        put(n++, true, t.dx, t.dy, t.dr, arrows);
        for (int w = 2; w < 4; w++) { Touch.Finger f = t.stick(w); boolean there = f != null || w == 2; float x = f == null ? t.sx : f.x0, y = f == null ? t.sy : f.y0; put(n++, there, x, y, t.sr, 0); put(n++, there, f == null ? x : f.x, f == null ? y : f.y, t.sr * .45f, f != null ? 1 : 0); }
    }
    private void put(int i, boolean there, float x, float y, float r, int lit) {
        Part q = parts[i]; int v = there ? VISIBLE : INVISIBLE; if (q.getVisibility() != v) q.setVisibility(v);
        if (q.r != r) { q.r = r; q.side = 2 * (int) Math.ceil(r + 2 * t.u) + 2; q.layout(0, 0, q.side, q.side); q.lit = -1; }
        if (q.lit != lit) { q.lit = lit; q.invalidate(); }
        q.setTranslationX(x - q.side / 2f); q.setTranslationY(y - q.side / 2f);
    }
    private void disc(Canvas c, float r, boolean on) {
        p.setStyle(Paint.Style.FILL); p.setColor(on ? 0x9063b9ff : 0x38000820); c.drawCircle(0, 0, r, p); p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(2 * t.u); p.setColor(on ? 0xe0ffffff : 0x80ffffff); c.drawCircle(0, 0, r, p); p.setStyle(Paint.Style.FILL);
    }
}
