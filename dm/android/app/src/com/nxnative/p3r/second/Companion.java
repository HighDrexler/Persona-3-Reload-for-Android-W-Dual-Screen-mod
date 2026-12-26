package com.nxnative.p3r.second;

import android.app.Activity;
import android.app.Presentation;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LightingColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffColorFilter;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.util.Log;
import android.util.LruCache;
import android.view.Display;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.WindowManager;
import java.io.File;
import java.io.FileOutputStream;
import java.util.HashMap;
import java.util.HashSet;
import java.util.concurrent.ConcurrentLinkedQueue;
import java.util.function.Supplier;

/** The second screen: Screens, drawn on the other display of a two-screen device (the AYN Thor's lower one) by a thread of its own, so the app's main thread, which carries the controller, never waits for it.
 *  Without a second display or a companion.pack there is none, and the game runs as before. */
public final class Companion implements DisplayManager.DisplayListener {
    private final Activity app; private final Pack pack; private final Screens screens; private final Supplier<String> state; private final DisplayManager displays; private final Handler ui = new Handler(Looper.getMainLooper());
    private final Typeface[] font = new Typeface[2]; private Show show; private boolean on; private final java.util.function.Consumer<String> say;

    /** state: the game's lines for State.parse. act: what a touch asks for, called on the companion's thread. */
    public Companion(Activity a, File packFile, Supplier<String> state, Screens.Act act, java.util.function.Consumer<String> log) throws Exception {   // log: lines for the app's log.txt
        say = log; app = a; pack = new Pack(packFile.getPath()); this.state = state; displays = (DisplayManager) a.getSystemService(Context.DISPLAY_SERVICE); screens = new Screens(pack, act);
        String[] f = {"text", "bold"};
        for (int i = 0; i < 2; i++) { File t = new File(a.getCacheDir(), f[i] + ".otf"); byte[] b = pack.read("font/" + f[i] + ".otf"); if (b == null) throw new Exception("no font in the pack"); try (FileOutputStream o = new FileOutputStream(t)) { o.write(b); } font[i] = Typeface.createFromFile(t); }
    }
    public void start() { if (on) return; on = true; displays.registerDisplayListener(this, ui); place(); }
    public void stop() { if (!on) return; on = false; displays.unregisterDisplayListener(this); if (show != null) { Show s = show; show = null; s.dismiss(); } }
    @Override public void onDisplayAdded(int id) { place(); }
    @Override public void onDisplayRemoved(int id) { if (show != null && show.getDisplay().getDisplayId() == id) { show = null; } place(); }
    @Override public void onDisplayChanged(int id) { }
    private Display pick() {
        int own = app.getDisplay() == null ? Display.DEFAULT_DISPLAY : app.getDisplay().getDisplayId();
        for (Display d : displays.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION)) if (d.getDisplayId() != own) return d;
        for (Display d : displays.getDisplays()) if (d.getDisplayId() != own && (d.getFlags() & Display.FLAG_PRIVATE) == 0) return d;
        return null;
    }
    private void place() {
        if (!on || show != null) return;
        Display d = pick(); if (d == null) return;
        try { Show s = new Show(d); s.setOnDismissListener(x -> { if (show == s) { show = null; ui.postDelayed(this::place, 500); } }); s.show(); show = s; Log.i("p3r", "second screen on display " + d.getDisplayId()); say.accept("on display " + d.getDisplayId()); }
        catch (WindowManager.InvalidDisplayException | SecurityException e) { Log.w("p3r", "second screen: " + e); say.accept("cannot show: " + e); }
    }

    private final class Show extends Presentation {
        Show(Display d) { super(app, d, android.R.style.Theme_Material_NoActionBar_Fullscreen); }
        @Override protected void onCreate(Bundle b) {
            super.onCreate(b); getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);   // the controller stays with the game
            SurfaceView v = new SurfaceView(getContext()); Painter p = new Painter(); v.getHolder().addCallback(p); v.setOnTouchListener((x, m) -> { p.touch(m); return true; }); setContentView(v);
        }
    }

    private final class Painter implements SurfaceHolder.Callback, Runnable {
        private final ConcurrentLinkedQueue<float[]> touches = new ConcurrentLinkedQueue<>(); private final Object bell = new Object(); private SurfaceHolder holder; private Thread thread; private volatile boolean run; private volatile int w, h;
        @Override public void surfaceCreated(SurfaceHolder s) { }
        @Override public void surfaceChanged(SurfaceHolder s, int f, int wd, int ht) { holder = s; w = wd; h = ht; if (thread == null) { run = true; thread = new Thread(this, "second-screen"); thread.start(); } }
        @Override public void surfaceDestroyed(SurfaceHolder s) { run = false; ring(); if (thread != null) try { thread.join(); } catch (InterruptedException e) { Thread.currentThread().interrupt(); } thread = null; }
        private void ring() { synchronized (bell) { bell.notifyAll(); } }
        void touch(MotionEvent m) {
            int a = m.getActionMasked(), what = a == MotionEvent.ACTION_DOWN ? 0 : a == MotionEvent.ACTION_MOVE ? 1 : a == MotionEvent.ACTION_UP ? 2 : -1; if (what < 0 || w == 0) return;
            float k = fit(); touches.add(new float[]{what, (m.getX() - (w - Screens.W * k) / 2) / k, (m.getY() - (h - Screens.H * k) / 2) / k}); ring();
        }
        private float fit() { return Math.min((float) w / Screens.W, (float) h / Screens.H); }
        @Override public void run() {
            Process.setThreadPriority(Process.THREAD_PRIORITY_DISPLAY); Draw g = new Draw(); long t0 = System.nanoTime(), asked = 0, spent = 0, since = t0; int frames = 0, fails = 0; boolean still = false, fresh = true; String last = null; java.io.File quiet = new java.io.File(app.getExternalFilesDir(null), "still");   // a file of that name holds the water: nothing is drawn until something changes
            while (run) {
                long t = System.nanoTime(); float now = (t - t0 - g.loading) / 1e9f;   // the time pictures took to load is left out, so a screen's entrance is seen whole
                if (t - asked > (screens.roams() ? 90_000_000L : 250_000_000L)) { asked = t; still = quiet.exists(); String s = state.get(); if (!s.equals(last)) { last = s; screens.state(State.parse(s)); fresh = true; } }
                for (float[] e; (e = touches.poll()) != null; ) { fresh = true; screens.touch((int) e[0], e[1], e[2]); g.lively = t + 900_000_000L; }
                if (still && !fresh && !screens.entering(now) && t >= g.lively && !screens.figure()) { synchronized (bell) { if (run && touches.isEmpty()) try { bell.wait(90); } catch (InterruptedException e) { break; } } continue; }
                fresh = screens.entering(now) || t < g.lively;   // one more when it has come to rest
                Canvas c; try { c = holder.getSurface().lockHardwareCanvas(); } catch (IllegalStateException | IllegalArgumentException e) { break; }
                try { float k = fit(); g.begin(c, k); c.drawColor(Color.BLACK); c.translate((w - Screens.W * k) / 2, (h - Screens.H * k) / 2); c.scale(k, k); c.clipRect(0, 0, Screens.W, Screens.H); screens.draw(g, now); }
                catch (RuntimeException e) {   // a picture that fails is left out and the screen goes on (it used to stop for good, and only logcat heard of it); said in log.txt with where, and with the state's first lines
                    Log.e("p3r", "second screen", e); if (fails++ < 5 || fails % 500 == 0) { StackTraceElement[] st = e.getStackTrace(); StringBuilder b = new StringBuilder(e.toString());
                        for (int i = 0; i < st.length && i < 6; i++) b.append(" at ").append(st[i].getClassName().replaceAll(".*\\.", "")).append('.').append(st[i].getMethodName()).append(':').append(st[i].getLineNumber());
                        say.accept("picture " + fails + " failed (screen " + screens.screen + "): " + b + " | " + (last == null ? "" : last.replace('\n', ';').substring(0, Math.min(400, last.length())))); }
                } finally { holder.getSurface().unlockCanvasAndPost(c); }
                spent += System.nanoTime() - t; if (++frames == 300) { say.accept(String.format(java.util.Locale.ROOT, "300 pictures in %.1f s, %.2f ms each on the processor (screen %d)", (t - since) / 1e9, spent / 3e8, screens.screen)); frames = 0; spent = 0; since = t; }
                // The water moves 15 times a second. After a touch or while a screen comes in: every refresh. A Persona in 3D: 30
                long left = (screens.entering(now) || System.nanoTime() < g.lively ? 16 : screens.figure() ? 33 : 66) - (System.nanoTime() - t) / 1_000_000;
                if (left > 0) synchronized (bell) { if (run && touches.isEmpty()) try { bell.wait(left); } catch (InterruptedException e) { break; } }
            }
            g.stage.close();
        }
    }

    private final class Draw implements Gfx {
        Canvas c; long loading, lively; private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG), txt = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG); private final Path path = new Path(); private final RectF box = new RectF();
        private final HashMap<String, float[]> size = new HashMap<>(); private final HashSet<String> none = new HashSet<>(); private final HashMap<Integer, LightingColorFilter> tints = new HashMap<>();
        private final LruCache<String, Bitmap> pics = new LruCache<String, Bitmap>(96 << 20) { @Override protected int sizeOf(String k, Bitmap b) { return Math.max(1, b.getAllocationByteCount()); } };
        private final Stage stage = new Stage(pack); private final Paint shape = new Paint(Paint.FILTER_BITMAP_FLAG);
        private float k = 1; private boolean plain; private final Paint whole = new Paint(Paint.FILTER_BITMAP_FLAG); { whole.setBlendMode(android.graphics.BlendMode.SRC); }   // k: the screen's pixels to one of ours. plain: the system could not make such a picture, so everything is drawn each time
        void begin(Canvas canvas, float scale) { c = canvas; k = scale; }
        @Override public void still(String key, Runnable draw) {   // four pictures the size of the screen, one over the other, 15 times a second on the GPU the game needs
            int w = Math.round(Screens.W * k), h = Math.round(Screens.H * k); String n = "still " + key + ' ' + w; Bitmap b = plain ? null : pics.get(n);
            if (b == null && !plain) {
                long t = System.nanoTime(), was = loading; Canvas to = c;
                try { android.graphics.Picture p = new android.graphics.Picture(); c = p.beginRecording(w, h); c.scale(k, k); draw.run(); p.endRecording(); b = Bitmap.createBitmap(p, w, h, Bitmap.Config.HARDWARE); } catch (RuntimeException e) { Log.w("p3r", "second screen: no kept picture: " + e); } finally { c = to; }
                loading = was + System.nanoTime() - t; if (b == null) plain = true; else pics.put(n, b);
            }
            if (b == null) draw.run(); else { c.save(); c.scale(1 / k, 1 / k); c.drawBitmap(b, 0, 0, whole); c.restore(); }
        }
        @Override public boolean model(String code, float time, float yaw, float x, float y, float w, float h, int flat) {
            Bitmap b = stage.picture(code, time, yaw, (int) w, (int) h); loading += stage.loaded(); if (b == null) return false;
            shape.setColorFilter(flat == 0 ? null : new PorterDuffColorFilter(flat, PorterDuff.Mode.SRC_IN)); box.set(x, y, x + w, y + h); c.drawBitmap(b, null, box, shape); return true;
        }
        private Bitmap pic(String n) {
            Bitmap b = pics.get(n); if (b != null || none.contains(n)) return b;
            long t = System.nanoTime(); byte[] d = pack.read(n + ".png"); BitmapFactory.Options o = new BitmapFactory.Options(); o.inPreferredConfig = Bitmap.Config.HARDWARE; o.inScaled = false; b = d == null ? null : BitmapFactory.decodeByteArray(d, 0, d.length, o);
            if (b == null) none.add(n); else { pics.put(n, b); size.put(n, new float[]{b.getWidth(), b.getHeight()}); } loading += System.nanoTime() - t; return b;
        }
        private float size(String n, int i) { float[] s = size.get(n); if (s == null) { if (pic(n) == null) return 0; s = size.get(n); } return s[i]; }
        private Path path(float[] v) { path.rewind(); path.moveTo(v[0], v[1]); for (int i = 2; i < v.length; i += 2) path.lineTo(v[i], v[i + 1]); path.close(); return path; }
        @Override public void push() { c.save(); }
        @Override public void pop() { c.restore(); }
        @Override public void move(float x, float y) { c.translate(x, y); }
        @Override public void turn(float d) { c.rotate(d); }
        @Override public void lean(float k) { c.skew(k, 0); }
        @Override public void scale(float x, float y) { c.scale(x, y); }
        @Override public void fade(float[] v, float x0, float y0, int a, float x1, float y1, int b) { p.setColorFilter(null); p.setColor(Color.BLACK); p.setShader(new LinearGradient(x0, y0, x1, y1, a, b, Shader.TileMode.CLAMP)); c.drawPath(path(v), p); p.setShader(null); }
        @Override public void poly(float[] v, int color) { p.setColorFilter(null); p.setColor(color); c.drawPath(path(v), p); }
        @Override public void mesh(float[] v, short[] i, int n, int color) { if (n == 0) return; p.setColorFilter(null); p.setColor(color); c.drawVertices(Canvas.VertexMode.TRIANGLES, v.length, v, 0, null, 0, null, 0, i, 0, n, p); }
        @Override public void clip(float[] v) { c.clipPath(path(v)); }
        @Override public float w(String n) { return size(n, 0); }
        @Override public float h(String n) { return size(n, 1); }
        @Override public void pic(String n, float x, float y, float w, float h, int tint) {
            Bitmap b = w == 0 ? null : pic(n); if (b == null) return;
            p.setColor(tint | 0xffffff); int rgb = tint & 0xffffff; p.setColorFilter(rgb == 0xffffff ? null : tints.computeIfAbsent(rgb, k -> new LightingColorFilter(k, 0))); box.set(x, y, x + w, y + h); c.drawBitmap(b, null, box, p);
        }
        @Override public float text(String s, int f, float z, float x, float y, int color, float al) { float w = width(s, f, z); txt.setColor(color); c.drawText(s, x - w * al, y, txt); return w; }
        @Override public float width(String s, int f, float z) { txt.setTypeface(font[f]); txt.setTextSize(z); return txt.measureText(s); }
    }
}
