package com.nxnative.p3r.second;

/** What the companion's screens draw with: Android's Canvas on the device (Companion.java), Java2D on the PC (dm/android/companion/pc/Preview.java). Colours are ARGB; a picture's tint multiplies it. */
public interface Gfx {
    void push(); void pop(); void move(float x, float y); void turn(float degrees); void lean(float k); void scale(float x, float y);
    void fade(float[] xy, float x0, float y0, int c0, float x1, float y1, int c1);   // polygon, two-colour ramp
    void poly(float[] xy, int color);
    void mesh(float[] xy, short[] index, int n, int color);
    /** Draws what fills the screen and never moves; under the same key it is kept as one picture. */
    void still(String key, Runnable draw);
    void clip(float[] xy);                                                            // until pop
    float w(String pic); float h(String pic);                                         // 0 when the pack has no such picture
    void pic(String pic, float x, float y, float w, float h, int tint);
    /** A Persona in 3D (Model), in this rectangle; flat: its shape in that one colour, 0 = as it is. False when the pack has none. */
    boolean model(String code, float time, float yaw, float x, float y, float w, float h, int flat);
    float text(String s, int font, float size, float x, float y, int color, float align); // font 0 text, 1 bold; y is the baseline; align 0 left .5 middle 1 right; returns the width
    float width(String s, int font, float size);
}
