package com.nxnative.p3r;

import android.view.KeyEvent;
import android.view.MotionEvent;
import java.util.HashMap;

/** Every controller of the device, each with a state of its own; the game (one player) gets them together: all buttons, and for each stick the one pushed furthest. Only constants of Android are used, so it runs on a PC (tests/PadsTest.java). */
final class Pads {
    static final int A = 1, B = 1 << 1, X = 1 << 2, Y = 1 << 3, LS = 1 << 4, RS = 1 << 5, L = 1 << 6, R = 1 << 7, ZL = 1 << 8, ZR = 1 << 9, PLUS = 1 << 10, MINUS = 1 << 11, LEFT = 1 << 12, UP = 1 << 13, RIGHT = 1 << 14, DOWN = 1 << 15;   // dm/host/dm_input.h, face buttons by position
    interface Axes { boolean has(int axis); float at(int axis); }
    private static final class One { long keys, axes; final float[] st = new float[4]; final Labels l; One(Labels l) { this.l = l; } int right; boolean lt, rt; }   // right: where the right stick is, 0 not known, 1 Z/RZ, 2 RX/RY. lt, rt: a trigger that rests at -1 has been seen there
    private final HashMap<Integer, One> all = new HashMap<>(); private final int choice; private final String learned; private One last; long buttons; final float[] st = new float[4];
    Pads(int choice, String learned) { this.choice = choice; this.learned = learned; }   // Labels.of

    /** The game's button for a key code, by place; Labels.game turns it into the one that is printed there. */
    static int key(int c, boolean gamepad) {
        switch (c) {
            case KeyEvent.KEYCODE_BUTTON_A: return B; case KeyEvent.KEYCODE_BUTTON_B: return A; case KeyEvent.KEYCODE_BUTTON_X: return Y; case KeyEvent.KEYCODE_BUTTON_Y: return X;
            case KeyEvent.KEYCODE_BUTTON_L1: return L; case KeyEvent.KEYCODE_BUTTON_R1: return R; case KeyEvent.KEYCODE_BUTTON_L2: return ZL; case KeyEvent.KEYCODE_BUTTON_R2: return ZR;
            case KeyEvent.KEYCODE_BUTTON_THUMBL: return LS; case KeyEvent.KEYCODE_BUTTON_THUMBR: return RS; case KeyEvent.KEYCODE_BUTTON_START: return PLUS; case KeyEvent.KEYCODE_BUTTON_SELECT: return MINUS;
            case KeyEvent.KEYCODE_DPAD_LEFT: return LEFT; case KeyEvent.KEYCODE_DPAD_RIGHT: return RIGHT; case KeyEvent.KEYCODE_DPAD_UP: return UP; case KeyEvent.KEYCODE_DPAD_DOWN: return DOWN;
            case KeyEvent.KEYCODE_MENU: return gamepad ? PLUS : 0; case KeyEvent.KEYCODE_BACK: return gamepad ? MINUS : 0;   // what some pads send for Start and Select
        }
        return 0;
    }
    private One one(int id, int vendor, int product) { One o = all.get(id); if (o == null) all.put(id, o = new One(Labels.of(vendor, product, choice, learned))); return o; }
    void key(int id, int vendor, int product, int m, boolean down) { One o = one(id, vendor, product); if (down) { o.keys |= m; last = o; } else o.keys &= ~(long) m; sum(); }
    /** The pictures of buttons for the controller used last; 0, the game's own, before any. */
    int style() { return last == null ? 0 : last.l.style; }
    /** This one is there and none has been used yet, or the one that was is gone. */
    void here(int id, int vendor, int product) { if (last == null) last = one(id, vendor, product); }

    void move(int id, int vendor, int product, Axes a) {
        One o = one(id, vendor, product); float lt = Math.max(a.at(MotionEvent.AXIS_LTRIGGER), a.at(MotionEvent.AXIS_BRAKE)), rt = Math.max(a.at(MotionEvent.AXIS_RTRIGGER), a.at(MotionEvent.AXIS_GAS)), z = a.at(MotionEvent.AXIS_Z), rz = a.at(MotionEvent.AXIS_RZ), rx = a.at(MotionEvent.AXIS_RX), ry = a.at(MotionEvent.AXIS_RY);
        // Android knows most pads and gives them the right stick as Z and RZ. One it has no layout for shows two more pairs: a stick, and two triggers that rest at -1. A stick does not reach that corner
        boolean named = a.has(MotionEvent.AXIS_LTRIGGER) || a.has(MotionEvent.AXIS_RTRIGGER) || a.has(MotionEvent.AXIS_BRAKE) || a.has(MotionEvent.AXIS_GAS), zz = a.has(MotionEvent.AXIS_Z) && a.has(MotionEvent.AXIS_RZ), rr = a.has(MotionEvent.AXIS_RX) && a.has(MotionEvent.AXIS_RY);
        if (named || !rr) o.right = 1; else if (!zz) o.right = 2; else if (o.right == 0) o.right = z < -.9f && rz < -.9f ? 2 : rx < -.9f && ry < -.9f ? 1 : 0;
        if (zz && rr && !named && o.right != 0) { float l = o.right == 2 ? z : rx, r = o.right == 2 ? rz : ry; if (l < -.9f) o.lt = true; if (r < -.9f) o.rt = true; lt = o.lt ? (l + 1) / 2 : 0; rt = o.rt ? (r + 1) / 2 : 0; }
        float hx = a.at(MotionEvent.AXIS_HAT_X), hy = a.at(MotionEvent.AXIS_HAT_Y);
        o.axes = (hx < -.5f ? LEFT : hx > .5f ? RIGHT : 0) | (hy < -.5f ? UP : hy > .5f ? DOWN : 0) | (lt > .3f ? ZL : 0) | (rt > .3f ? ZR : 0);
        stick(o.st, 0, a.at(MotionEvent.AXIS_X), -a.at(MotionEvent.AXIS_Y)); if (o.right == 2) stick(o.st, 2, rx, -ry); else stick(o.st, 2, o.right == 1 ? z : 0, o.right == 1 ? -rz : 0); if (o.axes != 0 || pushed(o.st)) last = o; sum();
    }
    private static void stick(float[] st, int i, float x, float y) { boolean still = x * x + y * y < .0064f; st[i] = still ? 0 : x; st[i + 1] = still ? 0 : y; }
    /** Unplugged, or out of battery: nothing of it stays pressed. */
    void gone(int id) { One o = all.remove(id); if (o == null) return; if (o == last) last = null; sum(); }
    void clear() { for (One o : all.values()) { o.keys = o.axes = 0; java.util.Arrays.fill(o.st, 0); } sum(); }
    private void sum() {
        buttons = 0; java.util.Arrays.fill(st, 0);
        for (One o : all.values()) { buttons |= o.l.game(o.keys | o.axes); further(st, o.st); }
    }
    static void further(float[] to, float[] s) { for (int i = 0; i < 4; i += 2) if (s[i] * s[i] + s[i + 1] * s[i + 1] > to[i] * to[i] + to[i + 1] * to[i + 1]) { to[i] = s[i]; to[i + 1] = s[i + 1]; } }
    private static boolean pushed(float[] s) { return Math.abs(s[0]) + Math.abs(s[1]) + Math.abs(s[2]) + Math.abs(s[3]) > .4f; }
    boolean busy() { return buttons != 0 || pushed(st); }
}
