package com.nxnative.p3r;

/** The buttons on the screen, for a device without a controller: where they are and what the fingers on them mean. The game reads no touches of its own. Nothing of Android is used, so it runs on a PC (tests/PadsTest.java); TouchView draws it.
 *  Left: a stick that starts where the thumb lands, the D-pad, L, ZL. Right: A B X Y in the places the game's prompts show, R, ZR; a finger anywhere else on the right half turns the camera. */
final class Touch {
    static final class Key { final int bit; final String name; float x, y, r; Key(int b, String n) { bit = b; name = n; } }
    final Key[] keys = {new Key(Pads.A, "A"), new Key(Pads.B, "B"), new Key(Pads.X, "X"), new Key(Pads.Y, "Y"), new Key(Pads.L, "L"), new Key(Pads.R, "R"), new Key(Pads.ZL, "ZL"), new Key(Pads.ZR, "ZR"), new Key(Pads.PLUS, "+"), new Key(Pads.MINUS, "\u2212"), new Key(Pads.LS, "LS"), new Key(Pads.RS, "RS")};
    float u = 1, dx, dy, dr, sx, sy, sr, half; long buttons; final float[] st = new float[4];   // u: a unit in pixels. dx..: the D-pad's middle and reach. sx..: the stick's resting place
    static final class Finger { int id, what; float x0, y0, x, y; int bit; }   // what: 0 a button, 1 the D-pad, 2 the stick, 3 the camera
    final Finger[] on = new Finger[10];

    /** The screen in pixels, a dp in pixels, and what a camera hole takes on each side. */
    void size(float w, float h, float dp, float il, float ir) {
        u = Math.min(Math.min(h / 400, (w - il - ir) / 700), dp * 1.3f); half = (il + w - ir) / 2; float l = il, r = w - ir;   // no larger than a thumb needs on a tablet
        at(0, r - 52 * u, h - 115 * u, 30); at(1, r - 102 * u, h - 65 * u, 30); at(2, r - 102 * u, h - 165 * u, 30); at(3, r - 152 * u, h - 115 * u, 30);
        at(4, l + 140 * u, 36 * u, 26); at(5, r - 140 * u, 36 * u, 26); at(6, l + 60 * u, 36 * u, 30); at(7, r - 60 * u, 36 * u, 30); at(8, half + 44 * u, 30 * u, 22); at(9, half - 44 * u, 30 * u, 22); at(10, l + 226 * u, h - 40 * u, 22); at(11, r - 226 * u, h - 40 * u, 22);
        dx = l + 90 * u; dy = h - 238 * u; dr = 56 * u; sx = l + 110 * u; sy = h - 95 * u; sr = 60 * u;
    }
    private void at(int i, float x, float y, float r) { keys[i].x = x; keys[i].y = y; keys[i].r = r * u; }
    private Key hit(float x, float y) { Key b = null; float best = 1.5f; for (Key k : keys) { float d = (float) Math.hypot(x - k.x, y - k.y) / k.r; if (d < best) { best = d; b = k; } } return b; }   // the nearest, with room around it

    void down(int id, float x, float y) {
        up(id); Finger f = new Finger(); f.id = id; f.x0 = f.x = x; f.y0 = f.y = y; Key k = hit(x, y);
        if (k != null) f.bit = k.bit; else if (Math.hypot(x - dx, y - dy) < dr * 1.25f) f.what = 1; else f.what = x < half ? 2 : 3;
        for (Finger o : on) if (o != null && f.what >= 2 && o.what == f.what) return;   // a second finger on the same stick
        for (int i = 0; i < on.length; i++) if (on[i] == null) { on[i] = f; break; } sum();
    }
    void move(int id, float x, float y) {
        for (Finger f : on) if (f != null && f.id == id) { f.x = x; f.y = y; if (f.what == 0) { Key k = hit(x, y); if (k != null && (k.bit & 15) != 0 && (f.bit & 15) != 0) f.bit = k.bit; }   // a thumb rolls from one of A B X Y to the next
            if (f.what >= 2) { float r = sr, d = (float) Math.hypot(x - f.x0, y - f.y0); if (d > r) { f.x0 = x - (x - f.x0) * r / d; f.y0 = y - (y - f.y0) * r / d; } } }   // the stick follows a thumb that goes too far
        sum();
    }
    void up(int id) { for (int i = 0; i < on.length; i++) if (on[i] != null && on[i].id == id) on[i] = null; sum(); }
    void clear() { java.util.Arrays.fill(on, null); sum(); }
    private void sum() {
        buttons = 0; java.util.Arrays.fill(st, 0);
        for (Finger f : on) if (f != null) switch (f.what) {
            case 0: buttons |= f.bit; break;
            case 1: { float x = f.x - dx, y = f.y - dy, d = (float) Math.hypot(x, y); if (d < dr * .2f) break; if (Math.abs(x) > d * .38f) buttons |= x < 0 ? Pads.LEFT : Pads.RIGHT; if (Math.abs(y) > d * .38f) buttons |= y < 0 ? Pads.UP : Pads.DOWN; break; }
            default: { float x = (f.x - f.x0) / sr, y = (f.y0 - f.y) / sr; if (x * x + y * y < .015f) break; int i = f.what == 2 ? 0 : 2; st[i] = Math.max(-1, Math.min(1, x)); st[i + 1] = Math.max(-1, Math.min(1, y)); }
        }
    }
    Finger stick(int what) { for (Finger f : on) if (f != null && f.what == what) return f; return null; }
}
