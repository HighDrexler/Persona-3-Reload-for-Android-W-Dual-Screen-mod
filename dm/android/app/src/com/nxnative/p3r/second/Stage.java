package com.nxnative.p3r.second;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.ColorSpace;
import android.graphics.PixelFormat;
import android.hardware.HardwareBuffer;
import android.media.Image;
import android.media.ImageReader;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES30;
import android.opengl.GLUtils;
import android.util.Log;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import java.util.ArrayDeque;
import java.util.LinkedHashMap;

/** Draws a Persona (Model) with OpenGL ES into a picture the companion's canvas can use: nothing is read back, the canvas samples the same memory. One thread. Any failure turns it off, and the screen shows the game's flat art.
 *  The shading follows the game's materials: the colour picture, times the shadow picture where the light does not reach, a hard edge between them, the mask's shine, a light rim. Preview.java does the same on the CPU. */
final class Stage {
    private static final String VS = "#version 300 es\nlayout(location=0) in vec3 p; layout(location=1) in vec3 n; layout(location=2) in vec2 t; layout(location=3) in uvec4 b; layout(location=4) in vec4 w;"
        + "layout(std140) uniform Bones { vec4 r[768]; }; uniform vec4 v[3]; uniform float aspect; out vec3 nn; out vec2 uv;"
        + "void main() { vec4 a = vec4(0), c = vec4(0), d = vec4(0); for (int i = 0; i < 4; i++) { int k = int(b[i]) * 3; a += r[k] * w[i]; c += r[k + 1] * w[i]; d += r[k + 2] * w[i]; }"
        + "vec4 q = vec4(p, 1); vec4 m = vec4(dot(a, q), dot(c, q), dot(d, q), 1); vec3 g = vec3(dot(a.xyz, n), dot(c.xyz, n), dot(d.xyz, n)); vec3 s = vec3(dot(v[0], m), dot(v[1], m), dot(v[2], m));"
        + "nn = vec3(dot(v[0].xyz, g) * aspect, dot(v[1].xyz, g), dot(v[2].xyz, g)); uv = t; float e = 1. - s.z * .1; gl_Position = vec4(s.xy, -s.z * .1 * e, e); }";
    private static final String FS = "#version 300 es\nprecision highp float; in vec3 nn; in vec2 uv; uniform sampler2D col, sha, msk; uniform float shineK, alpha; out vec4 o;"
        + "void main() { vec3 n = normalize(nn), c = texture(col, uv).rgb, s = texture(sha, uv).rgb, m = texture(msk, uv).rgb;"
        + "float lit = max(1. - m.r, smoothstep(-.14, -.06, dot(n, vec3(-.45, .65, .61)) + (m.b - .5) * 2.)), shine = m.g * smoothstep(.55, .8, dot(n, vec3(-.25, .36, .9))) * lit * shineK,"
        + "rim = m.r * smoothstep(.62, .74, 1. - abs(n.z)) * smoothstep(-.1, .3, n.y * .6 - n.x * .4) * .28;"
        + "vec3 v = mix(c * s * .8, c, lit); v += shine * (.35 + v * .65) + rim * vec3(.6, .9, 1.); o = vec4(min(v, vec3(1)) * alpha, alpha); }";
    private final Pack pack; private boolean off; private EGLDisplay display; private EGLContext context; private EGLConfig config; private EGLSurface surface; private ImageReader reader; private int w, h, prog, ubo, uView, uAspect, uShine, uAlpha; private long spent;
    private final ArrayDeque<Image> held = new ArrayDeque<>(); private Bitmap last; private String lastCode; private float lastTime = -1, lastYaw; private FloatBuffer bones; private float[] pose;
    private static final class Figure { Model m; int vb, ib; int[][] tex; }
    private final LinkedHashMap<String, Figure> figures = new LinkedHashMap<>(8, .75f, true);
    Stage(Pack p) { pack = p; }
    /** Nanoseconds spent loading since the last call. */
    long loaded() { long t = spent; spent = 0; return t; }

    Bitmap picture(String code, float time, float yaw, int width, int height) {
        if (off || code == null) return null;
        if (last != null && code.equals(lastCode) && time == lastTime && yaw == lastYaw && width == w && height == h) return last;   // its shadow, then itself
        try {
            if (prog == 0 || width != w || height != h) open(width, height);
            Figure f = figure(code); if (f == null) return null;
            boolean same = code.equals(lastCode); draw(f, time, yaw); EGL14.eglSwapBuffers(display, surface); if (!same) GLES30.glFinish();
            Image i = reader.acquireLatestImage(); for (int k = 0; i == null && !same && k < 40; k++) { try { Thread.sleep(1); } catch (InterruptedException e) { Thread.currentThread().interrupt(); break; } i = reader.acquireLatestImage(); }   // another Persona: its own picture, not the last one's
            if (i != null) {
                HardwareBuffer b = i.getHardwareBuffer(); if (b == null) throw new IllegalStateException("no buffer"); last = Bitmap.wrapHardwareBuffer(b, ColorSpace.get(ColorSpace.Named.SRGB)); b.close(); held.add(i); while (held.size() > 2) held.poll().close();   // the canvas may still read the one before
            } else if (!same) last = null;
            lastCode = code; lastTime = time; lastYaw = yaw; return last;
        } catch (RuntimeException e) { Log.w("p3r", "Personas in 3D are off: " + e); off = true; close(); return null; }
    }
    private static void check(boolean ok, String what) { if (!ok) throw new IllegalStateException(what + " " + Integer.toHexString(EGL14.eglGetError())); }
    private void open(int width, int height) {
        if (display == null) {
            display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY); int[] v = new int[2]; check(EGL14.eglInitialize(display, v, 0, v, 1), "EGL"); EGLConfig[] c = new EGLConfig[1]; int[] n = new int[1];
            for (int s = 4; s >= 0 && n[0] == 0; s -= 4) EGL14.eglChooseConfig(display, new int[]{EGL14.EGL_RENDERABLE_TYPE, 0x40, EGL14.EGL_SURFACE_TYPE, EGL14.EGL_WINDOW_BIT, EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_ALPHA_SIZE, 8, EGL14.EGL_DEPTH_SIZE, 24, EGL14.EGL_SAMPLES, s, EGL14.EGL_NONE}, 0, c, 0, 1, n, 0);
            check(n[0] > 0, "no EGL config"); config = c[0]; context = EGL14.eglCreateContext(display, config, EGL14.EGL_NO_CONTEXT, new int[]{EGL14.EGL_CONTEXT_CLIENT_VERSION, 3, EGL14.EGL_NONE}, 0); check(context != EGL14.EGL_NO_CONTEXT, "EGL context");
        }
        drop(); w = width; h = height; reader = ImageReader.newInstance(w, h, PixelFormat.RGBA_8888, 4, HardwareBuffer.USAGE_GPU_SAMPLED_IMAGE | HardwareBuffer.USAGE_GPU_COLOR_OUTPUT);
        surface = EGL14.eglCreateWindowSurface(display, config, reader.getSurface(), new int[]{EGL14.EGL_NONE}, 0); check(surface != EGL14.EGL_NO_SURFACE && EGL14.eglMakeCurrent(display, surface, surface, context), "EGL surface"); EGL14.eglSwapInterval(display, 0);
        if (prog != 0) return;
        prog = GLES30.glCreateProgram(); shader(GLES30.GL_VERTEX_SHADER, VS); shader(GLES30.GL_FRAGMENT_SHADER, FS); GLES30.glLinkProgram(prog); int[] ok = new int[1]; GLES30.glGetProgramiv(prog, GLES30.GL_LINK_STATUS, ok, 0); if (ok[0] == 0) throw new IllegalStateException(GLES30.glGetProgramInfoLog(prog));
        GLES30.glUseProgram(prog); uView = GLES30.glGetUniformLocation(prog, "v"); uAspect = GLES30.glGetUniformLocation(prog, "aspect"); uShine = GLES30.glGetUniformLocation(prog, "shineK"); uAlpha = GLES30.glGetUniformLocation(prog, "alpha");
        String[] s = {"col", "sha", "msk"}; for (int i = 0; i < 3; i++) GLES30.glUniform1i(GLES30.glGetUniformLocation(prog, s[i]), i);
        int[] b = new int[1]; GLES30.glGenBuffers(1, b, 0); ubo = b[0]; GLES30.glBindBuffer(GLES30.GL_UNIFORM_BUFFER, ubo); GLES30.glBufferData(GLES30.GL_UNIFORM_BUFFER, 768 * 16, null, GLES30.GL_STREAM_DRAW); GLES30.glUniformBlockBinding(prog, GLES30.glGetUniformBlockIndex(prog, "Bones"), 0); GLES30.glBindBufferBase(GLES30.GL_UNIFORM_BUFFER, 0, ubo);
        bones = ByteBuffer.allocateDirect(768 * 16).order(ByteOrder.nativeOrder()).asFloatBuffer(); pose = new float[768 * 4];
    }
    private void shader(int type, String src) { int s = GLES30.glCreateShader(type); GLES30.glShaderSource(s, src); GLES30.glCompileShader(s); int[] ok = new int[1]; GLES30.glGetShaderiv(s, GLES30.GL_COMPILE_STATUS, ok, 0); if (ok[0] == 0) throw new IllegalStateException(GLES30.glGetShaderInfoLog(s)); GLES30.glAttachShader(prog, s); GLES30.glDeleteShader(s); }
    private Figure figure(String code) {
        Figure f = figures.get(code); if (f != null) return f;
        long t = System.nanoTime(); Model m = Model.load(pack, code); if (m == null) return null;
        f = new Figure(); f.m = m; int[] b = new int[2]; GLES30.glGenBuffers(2, b, 0); f.vb = b[0]; f.ib = b[1];
        GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, f.vb); GLES30.glBufferData(GLES30.GL_ARRAY_BUFFER, m.vertices * Model.VERTEX, m.vertex, GLES30.GL_STATIC_DRAW); GLES30.glBindBuffer(GLES30.GL_ELEMENT_ARRAY_BUFFER, f.ib); GLES30.glBufferData(GLES30.GL_ELEMENT_ARRAY_BUFFER, m.indices * 2, m.index, GLES30.GL_STATIC_DRAW);
        f.tex = new int[m.part.length][3]; for (int i = 0; i < m.part.length; i++) for (int k = 0; k < 3; k++) f.tex[i][k] = texture("model/" + code + "_" + m.part[i][3] + "csm".charAt(k) + ".jpg", new int[]{0xffffffff, 0xffd0d0ff, 0xffff0080}[k]);
        figures.put(code, f); if (figures.size() > 3) { Figure o = figures.remove(figures.keySet().iterator().next()); GLES30.glDeleteBuffers(2, new int[]{o.vb, o.ib}, 0); for (int[] x : o.tex) GLES30.glDeleteTextures(3, x, 0); }
        spent += System.nanoTime() - t; return f;
    }
    private int texture(String name, int none) {
        byte[] d = pack.read(name); Bitmap b = d == null ? null : BitmapFactory.decodeByteArray(d, 0, d.length); if (b == null) { b = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888); b.setPixel(0, 0, none); }
        int[] t = new int[1]; GLES30.glGenTextures(1, t, 0); GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, t[0]); GLUtils.texImage2D(GLES30.GL_TEXTURE_2D, 0, b, 0); GLES30.glGenerateMipmap(GLES30.GL_TEXTURE_2D); GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, GLES30.GL_LINEAR_MIPMAP_LINEAR); b.recycle(); return t[0];
    }
    private void draw(Figure f, float time, float yaw) {
        Model m = f.m; m.pose(time, pose); bones.clear(); bones.put(pose, 0, m.bones * 12); bones.flip(); GLES30.glBindBuffer(GLES30.GL_UNIFORM_BUFFER, ubo); GLES30.glBufferData(GLES30.GL_UNIFORM_BUFFER, 768 * 16, null, GLES30.GL_STREAM_DRAW); GLES30.glBufferSubData(GLES30.GL_UNIFORM_BUFFER, 0, m.bones * 48, bones);
        GLES30.glViewport(0, 0, w, h); GLES30.glDepthMask(true); GLES30.glClearColor(0, 0, 0, 0); GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT | GLES30.GL_DEPTH_BUFFER_BIT); GLES30.glEnable(GLES30.GL_DEPTH_TEST); GLES30.glUniform4fv(uView, 3, m.view(yaw, (float) w / h), 0); GLES30.glUniform1f(uAspect, (float) w / h);
        GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, f.vb); GLES30.glBindBuffer(GLES30.GL_ELEMENT_ARRAY_BUFFER, f.ib); for (int i = 0; i < 5; i++) GLES30.glEnableVertexAttribArray(i); int s = Model.VERTEX;
        GLES30.glVertexAttribPointer(0, 3, GLES30.GL_FLOAT, false, s, 0); GLES30.glVertexAttribPointer(1, 3, GLES30.GL_BYTE, true, s, 12); GLES30.glVertexAttribPointer(2, 2, GLES30.GL_FLOAT, false, s, 16); GLES30.glVertexAttribIPointer(3, 4, GLES30.GL_UNSIGNED_BYTE, s, 24); GLES30.glVertexAttribPointer(4, 4, GLES30.GL_UNSIGNED_BYTE, true, s, 28);
        for (int i = 0; i < m.part.length; i++) {
            int[] q = m.part[i]; boolean clear = q[2] >= Model.LIGHT; GLES30.glDepthMask(!clear); if (clear) { GLES30.glEnable(GLES30.GL_BLEND); GLES30.glBlendFunc(GLES30.GL_ONE, GLES30.GL_ONE_MINUS_SRC_ALPHA); } else GLES30.glDisable(GLES30.GL_BLEND);
            GLES30.glUniform1f(uShine, q[2] == Model.METAL ? 1 : .6f); GLES30.glUniform1f(uAlpha, clear ? .5f : 1); for (int k = 0; k < 3; k++) { GLES30.glActiveTexture(GLES30.GL_TEXTURE0 + k); GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, f.tex[i][k]); }
            GLES30.glDrawElements(GLES30.GL_TRIANGLES, q[1], GLES30.GL_UNSIGNED_SHORT, q[0] * 2);
        }
        int e = GLES30.glGetError(); if (e != 0) throw new IllegalStateException("GL error " + Integer.toHexString(e));
    }
    private void drop() {
        last = null; lastCode = null; if (surface != null) { EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT); EGL14.eglDestroySurface(display, surface); surface = null; }
        for (Image i; (i = held.poll()) != null; ) i.close();
        if (reader != null) { reader.close(); reader = null; }
    }
    void close() { if (display == null) return; drop(); figures.clear(); prog = 0; if (context != null) EGL14.eglDestroyContext(display, context); context = null; display = null; EGL14.eglReleaseThread(); }   // the context takes its buffers and textures with it
}
