package com.nxnative.p3r;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.Color;
import android.hardware.input.InputManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Message;
import android.os.ParcelFileDescriptor;
import android.text.InputFilter;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.TextView;
import com.nxnative.p3r.second.Companion;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;

/** The game: a surface, the controller and the touches. Everything else is in libp3r.so (dm/android/app_jni.c). */
public class Game extends Activity implements SurfaceHolder.Callback, InputManager.InputDeviceListener {
    static native void start(String dir, String[] env);
    static native void window(Surface s);
    static native void focus(int event);
    static native void pad(long buttons, float lx, float ly, float rx, float ry);
    static native void padStyle(int style);
    static native String progress();
    static native void textDone(byte[] utf8);
    static native String second();
    static native void secondAsk(int what, int a, int b, int c);
    static native void secondLog(String s);

    private static Game self; private AlertDialog box;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private SurfaceView view; private TextView note; private boolean started; private static boolean stopped;   // the game out of sight, held still: of the process, as Android may make this screen anew over a game that goes on
    private long played, sent; private float[] was = new float[4]; private Pads pads = new Pads(0, ""); private int shown = -1; private boolean touched; private TouchView touch; private int buttons; private Companion second;


    /** "Effects: light": a cheaper step of what costs the GPU most for what it shows (README "Speed"). */
    // Picture "auto": Unreal's own dynamic resolution, steered by the GPU times the renderer now reports where they stand (nvn_vk.c stamps), between 35 and 70 % of 1080p.
    // It counts the passes alone, not the GPU's ~2 ms a frame of waiting between submissions, and with its default 10 % headroom it held 70 % at ~14.7 ms of passes: frames
    // landed on 16.7 ms and ~12 % of them missed the screen's refresh (Thor logs 2026-12-18, screenshot stalls taken out). 25 % headroom aims at ~12.5 ms of passes
    private static final String AUTO = " r.DynamicRes.FrameTimeBudget=16.6 r.DynamicRes.TargetedGPUHeadRoomPercentage=25.0 r.DynamicRes.MinScreenPercentage=35.0 r.DynamicRes.MaxScreenPercentage=70.0";
    private static final String LIGHT = " r.TranslucencyLightingVolumeDim=32 r.AmbientOcclusionMaxQuality=40.0 r.ShadowQuality=3 r.SSR.Quality=1 r.BloomQuality=3 r.DepthOfFieldQuality=1 r.MotionBlurQuality=0 r.ContactShadows=0 r.SceneColorFringeQuality=0 r.SSS.Quality=0";

    // Every choice of Picture is the most the 3D scene may have; the engine goes below it, down to 35 %, by itself. Without its own budget the game steers to 33.3 ms: on 2026-12-22 "full (1080p)", "fast"
    // and the like (a plain render scale then) held 30 fps in Tartarus with the GPU a third idle. Android's 60 fps switch off: 33.3 ms
    private static String upTo(String top, int fps) { String s = AUTO.replace("MaxScreenPercentage=70.0", "MaxScreenPercentage=" + top); return fps > 30 ? s : s.replace("FrameTimeBudget=16.6", "FrameTimeBudget=33.3"); }   // at 40 fps the picture stays what 60 allows: the third of the work that falls away is to cool the device, not to be drawn larger
    /** The settings of a choice of Picture (Start.SCALES): 0 up to 70 %, 101 up to all of 1080p, below 100 up to that part; 102 and 133 are held at 1080p and 1440p whatever the frame rate. */
    static String picture(int scale, int fps, boolean light) {
        if (scale == 102 || scale == 133) return fixed(scale == 133 ? "133.3" : "100.0");
        String s = upTo(scale == 0 || scale == 67 ? "70.0" : scale >= 100 ? "100.0" : scale + ".0", fps); return light || scale == 0 || scale >= 100 ? s : s + " r.TemporalAA.Upsampling=1";
    }
    // "Effects: lightest": also without the soft shade in corners and the reflections of what is on the screen, and with two shadow maps of 1024 instead of four of 2048 (Thor, one at a time: 0.8, 0.1 and 1 to 2 ms of 17 to 27)
    private static final String LIGHTEST = LIGHT.replace("r.AmbientOcclusionMaxQuality=40.0", "r.AmbientOcclusionLevels=0").replace("r.SSR.Quality=1", "r.SSR.Quality=0") + " r.Shadow.MaxCSMResolution=1024 r.Shadow.CSM.MaxCascades=2";
    static String effects(int level) { return level <= 0 ? "" : level == 1 ? LIGHT : LIGHTEST; }
    /** With light effects: what of "lightest" is taken on while the GPU does not keep up with the smallest picture, the shadows first (hle_uecvar.c DM_UE_EASE). */
    static final String EASE = "r.Shadow.MaxCSMResolution=1024 r.Shadow.CSM.MaxCascades=2 | r.AmbientOcclusionLevels=0";
    /** The renderer's switches for a frame rate and a level of effects (README "Speed"). */
    static java.util.List<String> speed(int fps, int effects, boolean safe) {
        ArrayList<String> e = new ArrayList<>(); int drawn = fps == Start.MADE ? 30 : fps; e.add("DM_FPS_TARGET=" + drawn); e.add("DM_VK_PACE=" + drawn); if (!safe) e.add("DM_VK_SKIP_NEW=1"); if (fps == Start.MADE) e.add("DM_FRAMEGEN=1");
        // Of the three ways to record a frame the one with the fewest late ones wherever the logs of 2026-12-25 let them be compared, on both devices. DM_PERF=728 in env.txt: that, and the picture's least size by the GPU's clock
        // (floor.inc), which nobody has played with yet
        // "Compatibility mode": recorded in the plainest way, for when something looks wrong
        e.add(safe ? "DM_PERF=0" : "DM_PERF=216"); if (safe) { e.add("DM_VK_INS=0"); e.add("DM_UNSEEN=0"); }
        // Characters' models by the size they are drawn at. Off from 2026-12-25 to 30, as a suspect for the black party; that was draw state left out (DM_VK_RESTATE)
        if (!safe && effects > 0) e.add("DM_UE_LOD=100"); if (!safe && effects == 1) e.add("DM_UE_EASE=" + EASE);
        return e;
    }
    /** The 3D picture held at this part of 1080p, above 100 too: the game draws its output at 1080p whatever the screen, so more is drawn larger and shrunk. */
    private static String fixed(String percent) { return " r.ScreenPercentage=" + percent + " r.DynamicRes.MinScreenPercentage=" + percent + " r.DynamicRes.MaxScreenPercentage=" + percent; }

    /** The game's picture has this size whatever the screen. Its surface too, as large as fits and in the middle: the display hardware enlarges it. The size of the window, 2504x2256 on a Fold 8, it was cleared and
     *  then enlarged by the GPU for each frame, 5.6 million pixels beside the game's own two. */
    static final int WIDE = 1920, HIGH = 1080;
    static int[] fit(int w, int h) { return (long) w * HIGH <= (long) h * WIDE ? new int[]{w, w * HIGH / WIDE} : new int[]{h * WIDE / HIGH, h}; }
    private static final class Picture169 extends SurfaceView {
        Picture169(android.content.Context c) { super(c); }
        @Override protected void onMeasure(int w, int h) { int[] s = fit(MeasureSpec.getSize(w), MeasureSpec.getSize(h)); setMeasuredDimension(s[0], s[1]); }
    }

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b); self = this;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        FrameLayout f = new FrameLayout(this); f.setBackgroundColor(Color.BLACK); view = new Picture169(this); view.getHolder().setFixedSize(WIDE, HIGH); view.getHolder().addCallback(this); f.addView(view, new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER)); touch = new TouchView(this); f.addView(touch);
        note = new TextView(this); note.setTextColor(Color.WHITE); note.setTextSize(18); note.setText("Starting"); f.addView(note, new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER)); setContentView(f);
        File dir = getExternalFilesDir(null); if (dir == null || !Start.missing(dir).isEmpty()) { finish(); return; }
        String rom = dir.getPath() + "/RomFS.img"; if (!Setup.image(dir)) { ParcelFileDescriptor n = Setup.data(this, dir) ? Setup.open(this) : null; if (n == null) { finish(); return; } rom = "/proc/self/fd/" + n.detachFd(); }   // the .nup itself, open for as long as the game runs
        Setup.list(this, dir); System.loadLibrary("p3r"); String d = dir.getPath(), g = d + "/gpu/"; ArrayList<String> e = new ArrayList<>();
        for (String s : new String[]{"save", "temp", "sdmc", "system"}) new File(dir, s).mkdirs();
        e.add("DM_ROMFS=" + rom); e.add("DM_AOC_DIR=" + d + "/aoc"); e.add("DM_SAVE=" + d + "/save"); e.add("DM_TEMP=" + d + "/temp"); e.add("DM_SDCARD=" + d + "/sdmc"); e.add("DM_SYSTEM_DIR=" + d + "/system"); e.add("TMPDIR=" + getCacheDir().getPath()); e.add("DM_FONT_DIR=" + d + "/font");
        e.add("DM_AUDIO=1"); e.add("DM_VK_SHADERS=" + g + "shaders.vks"); e.add("DM_VK_CACHE=" + g + "pipes.bin"); if (new File(g + "pipelines.vkp").isFile() && Starts.prepare(this, new File(g), Update.version(this) + " " + getIntent().getStringExtra("driver"))) e.add("DM_VK_WARM=" + g + "pipelines.vkp"); if (new File(g + "pads.bin").isFile()) e.add("DM_PADS=" + g + "pads.bin");
        int fps = getIntent().getIntExtra("fps", 60), effects = getIntent().getIntExtra("effects", 1); e.addAll(speed(fps, effects, getIntent().getBooleanExtra("safe", false)));
        pads = new Pads(getIntent().getIntExtra("pad", 0), getSharedPreferences("p3r", 0).getString("sends", "")); buttons = getIntent().getIntExtra("buttons", 0); getSystemService(InputManager.class).registerInputDeviceListener(this, ui);
        String set = picture(getIntent().getIntExtra("scale", 0), fps, effects > 0) + effects(effects); e.add("DM_UE_SET=" + set.trim());   // the 3D picture smaller, brought up to 1080p by the engine; menus stay at 1080p
        Drivers.env(this, getIntent().getStringExtra("driver"), e);   // a custom GPU driver, when one is chosen
        try { for (String l : Files.readAllLines(new File(dir, "env.txt").toPath())) if (l.indexOf('=') > 0 && !l.startsWith("#")) e.add(l.trim()); } catch (Exception none) { }   // switches for tests, the last word
        start(d, e.toArray(new String[0])); started = true; newest(); style(); touch.show(buttons == 1 || buttons == 0 && !anyPad()); File art = new File(dir, "companion.pack");
        if (art.isFile() && getIntent().getBooleanExtra("second", true)) try { second = new Companion(this, art, Game::second, this::asked, Game::secondLog); } catch (Exception x) { android.util.Log.w("p3r", "second screen: " + x); secondLog("none: " + x); }
        ui.post(this::tick); ui.postDelayed(this::power, 5000);
    }
    /** What the device takes from its battery and how near the system is to slowing it down, every 2 s in the log; powerab.py sets it against the [perf] lines. Means nothing while it charges. */
    private void power() {
        if (isDestroyed()) return; ui.postDelayed(this::power, 2000); if (stopped) return;
        try { android.content.Intent b = registerReceiver(null, new android.content.IntentFilter(android.content.Intent.ACTION_BATTERY_CHANGED)); long ua = getSystemService(android.os.BatteryManager.class).getLongProperty(android.os.BatteryManager.BATTERY_PROPERTY_CURRENT_NOW); android.os.PowerManager p = getSystemService(android.os.PowerManager.class);
            secondLog(String.format(java.util.Locale.ROOT, "power: current %d, %d mV, plugged %d, battery %.1f C, thermal status %d, headroom %.2f", ua, b.getIntExtra("voltage", 0), b.getIntExtra("plugged", -1), b.getIntExtra("temperature", 0) / 10f, p.getCurrentThermalStatus(), p.getThermalHeadroom(0))); } catch (Exception x) { secondLog("power: none, " + x); }
    }
    private void tick() { String p = progress(); if (!p.isEmpty()) note.setText(p); else if (!note.getText().equals("Starting")) { note.setVisibility(View.GONE); return; } ui.postDelayed(this::tick, 200); }

    @Override public void surfaceCreated(SurfaceHolder h) { }
    /** The screen's rate to ask for, 0: whatever the system gives. 30 pictures, or 60 of which half are made, are even at 60 Hz too, which takes less power than 120; at real 60 a late frame waits half as long at 120, and 40 needs it. */
    static float screen(int fps) { return fps == Start.MADE || fps == 30 ? 60 : 0; }
    @Override public void surfaceChanged(SurfaceHolder h, int fmt, int w, int ht) { try { h.getSurface().setFrameRate(screen(getIntent().getIntExtra("fps", 60)), Surface.FRAME_RATE_COMPATIBILITY_DEFAULT); } catch (Exception x) { android.util.Log.w("p3r", "screen rate: " + x); } if (started) window(h.getSurface()); }
    @Override public void surfaceDestroyed(SurfaceHolder h) { if (started) window(null); }
    @Override protected void onStart() { super.onStart(); if (second != null) second.start(); if (started && stopped) { stopped = false; focus(2); } }
    @Override protected void onResume() { super.onResume(); if (started) focus(3); }
    @Override protected void onPause() { super.onPause(); pads.clear(); touch.clear(); played = 0; if (started) { send(); focus(0); } }
    @Override protected void onDestroy() { super.onDestroy(); if (box != null) box.dismiss(); getSystemService(InputManager.class).unregisterInputDeviceListener(this); }
    @Override protected void onStop() { super.onStop(); if (second != null) second.stop(); if (started) { stopped = true; focus(1); } }
    @Override public void onBackPressed() { }   // the controller's B must not close the game
    @Override public void onWindowFocusChanged(boolean on) {
        super.onWindowFocusChanged(on); if (!on) return;
        getWindow().setDecorFitsSystemWindows(false); WindowInsetsController c = getWindow().getInsetsController(); if (c != null) { c.hide(WindowInsets.Type.systemBars()); c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE); }
    }

    /** A touch on the second screen, on its thread. The host (dm/android/second.c) heals and changes Personas; a word of START is pressed the way a player would: the menu's button, down to the word, A. */
    private void asked(String what, int a, int b, int c) {
        switch (what) {
            case "item": secondAsk(1, a, 0, c); break;
            case "skill": secondAsk(2, a, b, c); break;
            case "persona": secondAsk(3, a, b, 0); break;
            case "attack": secondAsk(10, 0, 0, c); break;   // in a battle: the host presses the game's own buttons for these (second_battle.inc)
            case "cast": secondAsk(11, a, 0, c); break;
            case "throw": secondAsk(12, a, 0, c); break;
            case "guard": secondAsk(13, 0, 0, -1); break;
            case "shift": secondAsk(14, 0, 0, c); break;
            case "theurgy": secondAsk(15, a, 0, c); break;
            case "change": secondAsk(16, a, b, -1); break;
            case "answer": secondAsk(17, a, 0, -1); break;
            case "menu": ui.post(() -> { if (played != 0 || ui.hasMessages(1)) return; press(Pads.X, 0); for (int i = 0; i < a; i++) press(Pads.DOWN, 1100 + 130 * i); press(Pads.A, 1200 + 130 * a); }); break;
        }
    }
    private void press(long key, long after) { Message m = Message.obtain(ui, () -> { played = key; send(); }); m.what = 1; ui.sendMessageDelayed(m, after); ui.postDelayed(() -> { played = 0; send(); }, after + 70); }

    private void send() { long b = pads.buttons | touch.t.buttons | played; float[] s = pads.st.clone(); Pads.further(s, touch.t.st); if (b == sent && java.util.Arrays.equals(s, was)) return; sent = b; was = s; pad(b, s[0], s[1], s[2], s[3]); }
    static boolean gamepad(InputDevice d) { return d != null && !d.isVirtual() && ((d.getSources() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD || (d.getSources() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK); }
    /** The controller connected last (a handheld's own is always there and has the lowest number), or null. */
    static InputDevice pad() { InputDevice n = null; for (int id : InputDevice.getDeviceIds()) { InputDevice d = InputDevice.getDevice(id); if (gamepad(d) && (n == null || d.getId() > n.getId())) n = d; } return n; }
    private static boolean anyPad() { return pad() != null; }
    private void newest() { InputDevice d = pad(); if (d != null) pads.here(d.getId(), d.getVendorId(), d.getProductId()); }
    /** The pictures of buttons in the game: of the controller used last, or, after a touch, of the buttons on the screen, which are the Switch's. */
    private void style() { int s = touched ? 0 : pads.style(); if (s != shown) padStyle(shown = s); }
    // Touch buttons: 0 auto (there without a controller and after a touch, gone once a controller is used), 1 always, 2 never
    private void padUsed() { if (pads.busy()) { touched = false; if (buttons == 0 && touch.shown()) touch.show(false); } style(); send(); }
    @Override public boolean dispatchKeyEvent(KeyEvent k) {
        InputDevice d = k.getDevice(); int m = Pads.key(k.getKeyCode(), gamepad(d)); if (m == 0 || !started) return super.dispatchKeyEvent(k);
        pads.key(k.getDeviceId(), d == null ? 0 : d.getVendorId(), d == null ? 0 : d.getProductId(), m, k.getAction() == KeyEvent.ACTION_DOWN); padUsed(); return true;
    }
    @Override public boolean dispatchGenericMotionEvent(MotionEvent m) {
        if (!started || (m.getSource() & InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) return super.dispatchGenericMotionEvent(m);
        InputDevice d = m.getDevice(); pads.move(m.getDeviceId(), d == null ? 0 : d.getVendorId(), d == null ? 0 : d.getProductId(), new Pads.Axes() {
            @Override public boolean has(int a) { return d != null && d.getMotionRange(a, InputDevice.SOURCE_JOYSTICK) != null; }
            @Override public float at(int a) { return m.getAxisValue(a); } }); padUsed(); return true;
    }
    @Override public void onInputDeviceAdded(int id) { }
    @Override public void onInputDeviceChanged(int id) { }
    @Override public void onInputDeviceRemoved(int id) { pads.gone(id); newest(); if (buttons == 0 && !anyPad()) touch.show(true); style(); send(); }
    @Override public boolean dispatchTouchEvent(MotionEvent m) {
        if (!started || buttons == 2) return super.dispatchTouchEvent(m);
        if (!touch.shown()) { if (m.getActionMasked() == MotionEvent.ACTION_UP) { touch.show(true); touched = true; style(); } return true; }   // the touch that brings them presses nothing
        touched = true; style(); touch.touch(m); send(); return true;
    }

    /** From the game, on a thread of its own: a text box; textDone answers. */
    static void askText(String title, String sub, String guide, String initial, int max) {
        Game g = self; if (g == null) { textDone(null); return; } g.ui.post(() -> { try {
            if (g.isFinishing() || g.isDestroyed()) { textDone(null); return; } boolean[] said = new boolean[1];   // the game waits for an answer: exactly one, whatever becomes of the box
            EditText t = new EditText(g); t.setText(initial); t.setHint(guide); t.setSingleLine(); if (max > 0) t.setFilters(new InputFilter[]{new InputFilter.LengthFilter(max)}); t.setSelection(t.getText().length());
            g.box = new AlertDialog.Builder(g).setTitle(title.isEmpty() ? "Text" : title).setMessage(sub.isEmpty() ? null : sub).setView(t).setPositiveButton("OK", (d, i) -> { said[0] = true; textDone(t.getText().toString().getBytes(StandardCharsets.UTF_8)); }).setNegativeButton("Cancel", null).setOnDismissListener(d -> { g.box = null; if (!said[0]) { said[0] = true; textDone(null); } }).show();
        } catch (RuntimeException x) { android.util.Log.w("p3r", "text box", x); textDone(null); } });
    }
}
