package com.nxnative.p3r;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/** What the first screen looks like: the name, the state and the large buttons on one side, the settings on the other, one below the other where it is narrow. What the buttons do is Start's.
 *  No resources and few classes of Android, so that tests/look draws it on a PC; its shapes and colours are the game's, drawn here, none of its pictures. */
final class Screen {
    private static final int WHITE = 0xffffffff, SOFT = 0xffc4dcff, CYAN = 0xff5cf6ff, NIGHT = 0xff000a50, CARD = 0xc000083c, BLUE = 0xff1ea0ff, RED = 0xffff143c, WARN = 0xffffe100, GOOD = 0xff5cf6ff, NONE = 0;
    static final int BUSY = 0, READY = 1, NEEDS = 2, WRONG = 3;

    /** One setting: its name, and below it what is chosen. */
    static final class Row { final LinearLayout view; final TextView value; Row(LinearLayout v, TextView t) { view = v; value = t; } }

    final FrameLayout root; final LinearLayout body; final TextView play, pick, update; final Row rate, picture, effects, pad, touch, second, gpu, safe, auto, report;
    private final Context c; private final float dp; private final View dot; private final TextView head, text; private final Bar bar; private final LinearLayout left;

    Screen(Context c, boolean wide) {
        this.c = c; dp = c.getResources().getDisplayMetrics().density; root = new FrameLayout(c); body = new LinearLayout(c); root.addView(new Backdrop(c, wide ? body : null, dp), new FrameLayout.LayoutParams(-1, -1));

        left = column(); left.setGravity(wide ? Gravity.CENTER_VERTICAL : Gravity.TOP); left.setPadding(px(28), px(20), px(wide ? 36 : 28), px(20));
        TextView name = label("P3R", 76, WHITE); name.setTypeface(Typeface.create("sans-serif-black", Typeface.ITALIC)); name.setIncludeFontPadding(false); left.addView(name);
        LinearLayout tag = new LinearLayout(c); TextView sub = label("FOR ANDROID", 14, WHITE); sub.setTypeface(Typeface.create("sans-serif-black", Typeface.ITALIC)); sub.setPadding(px(18), px(3), px(22), px(3)); sub.setBackground(new Slab(RED, NONE, NONE, dp)); tag.addView(sub, new LinearLayout.LayoutParams(-2, -2)); left.addView(tag, below(0));
        LinearLayout state = new LinearLayout(c); state.setGravity(Gravity.CENTER_VERTICAL); dot = new View(c); LinearLayout.LayoutParams d = new LinearLayout.LayoutParams(px(20), px(12)); d.rightMargin = px(10); state.addView(dot, d); head = label("", 19, WHITE); head.setTypeface(Typeface.create("sans-serif-black", Typeface.ITALIC)); state.addView(head); left.addView(state, below(18));
        text = label("", 14, SOFT); left.addView(text, below(4)); bar = new Bar(c); left.addView(bar, new LinearLayout.LayoutParams(-1, px(10))); ((LinearLayout.LayoutParams) bar.getLayoutParams()).topMargin = px(12);
        play = button("PLAY", 28); left.addView(play, below(18)); pick = button("Choose game file", 15); left.addView(pick, below(10)); update = button("", 13); left.addView(update, below(10));

        LinearLayout right = column(); right.setPadding(px(wide ? 32 : 28), px(20), px(28), px(20));
        LinearLayout g = group(right, "Picture and speed", true); rate = row(g, "Frame rate"); picture = row(g, "Picture"); effects = row(g, "Effects");
        g = group(right, "Controls", false); pad = row(g, "Controller"); touch = row(g, "Touch buttons"); second = row(g, "Second screen");
        g = group(right, "System", false); gpu = row(g, "GPU driver"); safe = row(g, "Compatibility mode"); auto = row(g, "Updates"); report = row(g, "Report a problem");

        if (wide) { body.setOrientation(LinearLayout.HORIZONTAL); body.addView(scroll(left), new LinearLayout.LayoutParams(0, -1, 0.42f)); body.addView(scroll(right), new LinearLayout.LayoutParams(0, -1, 0.58f)); }
        else { LinearLayout all = column(); all.addView(left); all.addView(right); body.addView(scroll(all), new LinearLayout.LayoutParams(-1, -1)); }
        root.addView(body, new FrameLayout.LayoutParams(-1, -1)); important(play, true); important(pick, false); news(false);
    }

    /** The line with the dot, what is said below it, and how far something is: 0 to 1, less than 0 without a bar. */
    void state(int kind, String h, String t, float done) {
        dot.setBackground(new Slab(kind == READY ? GOOD : kind == BUSY ? BLUE : WARN, NONE, NONE, dp));
        head.setText(h); text.setText(t); text.setVisibility(t.isEmpty() ? View.GONE : View.VISIBLE); bar.set(done); bar.setVisibility(done < 0 ? View.GONE : View.VISIBLE);
    }
    /** A button filled, the one to press now, or only outlined. */
    void important(TextView b, boolean yes) { b.setTextColor(yes ? tint(NIGHT, WHITE) : tint(WHITE, NIGHT)); b.setBackground(yes ? look(new Slab(WHITE, NONE, RED, dp), new Slab(RED, NONE, WHITE, dp)) : look(new Slab(CARD, BLUE, NONE, dp), new Slab(WHITE, NONE, RED, dp))); }
    /** The update button once there is one: marked, but Play stays the one that is filled. */
    void news(boolean yes) { update.setTextColor(tint(yes ? WARN : SOFT, NIGHT)); update.setBackground(look(new Slab(yes ? CARD : 0x6000083c, yes ? WARN : NONE, NONE, dp), new Slab(WHITE, NONE, RED, dp))); }
    static void enabled(View v, boolean on) { v.setEnabled(on); v.setAlpha(on ? 1 : 0.45f); }

    private int px(float v) { return Math.round(v * dp); }
    private LinearLayout column() { LinearLayout l = new LinearLayout(c); l.setOrientation(LinearLayout.VERTICAL); return l; }
    private LinearLayout.LayoutParams below(int gap) { LinearLayout.LayoutParams l = new LinearLayout.LayoutParams(-1, -2); l.topMargin = px(gap); return l; }
    private TextView label(String s, float size, int colour) { TextView t = new TextView(c); t.setText(s); t.setTextSize(size); t.setTextColor(colour); return t; }
    private ScrollView scroll(View v) { ScrollView s = new ScrollView(c); s.setFillViewport(true); s.setVerticalScrollBarEnabled(false); s.addView(v, new FrameLayout.LayoutParams(-1, -2)); return s; }
    private TextView button(String s, float size) {
        TextView b = label(s, size, WHITE); b.setTypeface(Typeface.create(size > 20 ? "sans-serif-black" : "sans-serif-medium", Typeface.ITALIC)); b.setGravity(Gravity.CENTER); b.setMinHeight(px(48)); b.setPadding(px(16), px(10), px(16), px(10)); press(b); return b;
    }
    private static void press(View v) { v.setClickable(true); v.setFocusable(true); v.setDefaultFocusHighlightEnabled(false); }
    private LinearLayout group(LinearLayout to, String name, boolean first) {
        LinearLayout h = new LinearLayout(c); TextView t = label(name.toUpperCase(java.util.Locale.ROOT), 14, NIGHT); t.setTypeface(Typeface.create("sans-serif-black", Typeface.ITALIC)); t.setPadding(px(18), px(3), px(24), px(3)); t.setBackground(new Slab(CYAN, NONE, NONE, dp)); h.addView(t, new LinearLayout.LayoutParams(-2, -2)); to.addView(h, below(first ? 0 : 16)); return to;
    }
    private Row row(LinearLayout to, String name) {
        LinearLayout r = column(); r.setGravity(Gravity.CENTER_VERTICAL); r.setMinimumHeight(px(56)); r.setPadding(px(24), px(7), px(20), px(7)); r.setBackground(look(new Slab(CARD, BLUE, NONE, dp), new Slab(WHITE, NONE, RED, dp))); press(r);
        TextView n = label(name, 16, WHITE), v = label("", 13, CYAN); n.setTypeface(Typeface.create("sans-serif-medium", Typeface.ITALIC)); n.setTextColor(tint(WHITE, NIGHT)); v.setTextColor(tint(CYAN, 0xff0a3cc8)); n.setDuplicateParentStateEnabled(true); v.setDuplicateParentStateEnabled(true);
        r.addView(n); r.addView(v, below(1)); to.addView(r, below(5)); return new Row(r, v);
    }
    /** At rest, and under a finger or a controller's focus: the game's cursor, white with red behind it. */
    private static final int[][] HELD = {{android.R.attr.state_pressed}, {android.R.attr.state_focused}, {}};
    private static StateListDrawable look(Drawable rest, Drawable held) { StateListDrawable s = new StateListDrawable(); s.addState(HELD[0], held); s.addState(HELD[1], held); s.addState(HELD[2], rest); return s; }
    private static ColorStateList tint(int rest, int held) { return new ColorStateList(HELD, new int[]{held, held, rest}); }
    private static void quad(Canvas c, Path q, Paint p, int colour, float a, float b, float d, float e, float f, float g, float h, float i) { q.reset(); q.moveTo(a, b); q.lineTo(d, e); q.lineTo(f, g); q.lineTo(h, i); q.close(); p.setColor(colour); c.drawPath(q, p); }

    /** The game's leaning plate: filled, an edge at its left, another colour showing behind it; 0 for none. */
    private static final class Slab extends Drawable {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path q = new Path(); private final int fill, edge, under; private final float dp;
        Slab(int fill, int edge, int under, float dp) { this.fill = fill; this.edge = edge; this.under = under; this.dp = dp; }
        @Override public void draw(Canvas c) {
            android.graphics.Rect r = getBounds(); float x = r.left, y = r.top, w = r.right, h = r.bottom, l = Math.min(12 * dp, (h - y) * .3f), u = under == NONE ? 0 : 5 * dp;
            if (u > 0) quad(c, q, p, under, x + l + u, y + u, w, y, w - l * .5f, h, x, h);
            quad(c, q, p, fill, x + l, y, w - u, y + u * .4f, w - l - u, h - u, x + u * .6f, h - u); if (edge != NONE) quad(c, q, p, edge, x + l, y, x + l + 4 * dp, y, x + 4 * dp, h, x, h);
        }
        @Override public void setAlpha(int a) {}
        @Override public void setColorFilter(android.graphics.ColorFilter f) {}
        @Override public int getOpacity() { return android.graphics.PixelFormat.TRANSLUCENT; }
    }

    /** Blue water under a pale moon; where it is wide a slash parts the settings from the rest. */
    private static final class Backdrop extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path q = new Path(); private final View body; private final float dp;
        Backdrop(Context c, View body, float dp) { super(c); this.body = body; this.dp = dp; setBackground(new GradientDrawable(GradientDrawable.Orientation.TL_BR, new int[]{0xff1e78ff, 0xff0a32c8, 0xff000a50})); }
        private void moon(Canvas c, float x, float y, float r, int colour) { p.setColor(colour); c.drawRoundRect(x - r, y - r, x + r, y + r, r, r, p); }
        /** A sheet of water from its uneven top down. */
        private void water(Canvas c, float w, float h, float y, float high, float at, int colour) { q.reset(); q.moveTo(0, h); for (int i = 0; i <= 64; i++) { double a = i / 64. * 9 + at; q.lineTo(w * i / 64, y - w * i / 64 * .06f + high * (float) (Math.sin(a) + .5 * Math.sin(a * 2.7 + 1) + .25 * Math.sin(a * 6.1))); } q.lineTo(w, h); q.close(); p.setColor(colour); c.drawPath(q, p); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), m = Math.min(w, h), r = Math.min(m * .21f, 96 * dp), x = w * (body != null ? .30f : .78f); moon(c, x, r * 1.15f, r * 1.28f, 0x18ffffff); moon(c, x, r * 1.15f, r, 0x40d8f4ff);
            water(c, w, h, h * .62f, m * .018f, 0, 0x305cc8ff); water(c, w, h, h * .72f, m * .022f, 2, 0x5000148c); water(c, w, h, h * .86f, m * .018f, 5, 0x8000083c);
            if (body == null) return; float a = body.getPaddingLeft(), split = a + (w - a - body.getPaddingRight()) * .42f, l = Math.min(h * .16f, 34 * dp), t = 7 * dp;   // between the two sides, which the edges of the screen move
            quad(c, q, p, 0x70000028, split + l / 2, 0, w, 0, w, h, split - l / 2, h); quad(c, q, p, RED, split + l / 2 - t, 0, split + l / 2, 0, split - l / 2, h, split - l / 2 - t, h); quad(c, q, p, WHITE, split + l / 2, 0, split + l / 2 + t * .4f, 0, split - l / 2 + t * .4f, h, split - l / 2, h);
        }
    }
    private static final class Bar extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path q = new Path(); private float at;
        Bar(Context c) { super(c); }
        void set(float v) { at = Math.max(0, Math.min(1, v)); invalidate(); }
        @Override protected void onDraw(Canvas c) { float w = getWidth(), h = getHeight(), l = h * .6f, x = l + (w - l) * at; quad(c, q, p, CARD, l, 0, w, 0, w - l, h, 0, h); if (at > 0) quad(c, q, p, CYAN, l, 0, x, 0, x - l, h, 0, h); }
    }
}
