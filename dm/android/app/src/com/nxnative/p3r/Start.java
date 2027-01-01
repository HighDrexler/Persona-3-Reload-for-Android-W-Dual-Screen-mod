package com.nxnative.p3r;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.os.Bundle;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.View;
import android.widget.TextView;
import java.io.File;

/** The first screen: the player's .nup, what is still missing, a few settings, and Play. Its look is Screen's; a setting is kept as soon as it is chosen. */
public class Start extends Activity {
    // The setup and a download go on when Android makes this screen anew, or it is left with Back and opened again: they belong to the app, not to one screen (two setups at once would write into the same files)
    private static boolean busy, setting; private static String error, doing = "", more = ""; private static float done = -1; private static Start now;
    private static void main(Runnable r) { new android.os.Handler(android.os.Looper.getMainLooper()).post(r); }
    /** At the start and end of such work, on the main thread: the screen that is there now shows it. */
    private static void work(boolean on) { busy = on; Start s = now; if (s != null) s.awake(); }
    private void awake() { if (busy) getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); else getWindow().clearFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); }
    private Screen ui; private boolean wide, goOn, second, safe; private int labels, scale, buttons, fps, level; private String driver = "";
    private static final int[] SCALES = {0, 80, 101, 50, 60, 102, 133}; private static final String[] WORDS = {"Up to 756p", "Up to 864p", "Up to 1080p", "Up to 540p, coolest", "Up to 648p", "Always 1080p, about 30 fps in Tartarus", "Always 1440p, a test"};
    // ---- A newer version of the app (Update.java): looked for as the app opens, once for each time, and at a tap on its button; nothing is fetched or installed without a yes ----
    private Update.New found; private boolean looking, front, ready, asking;
    private void updates() {
        String have = "Version " + Update.version(this); ui.update.setText(looking ? have + ", looking for a newer one" : found == null ? have + ", look for updates" : (ready ? "Install version " : "Update to version ") + found.version);
        ui.news(found != null && !looking); ui.auto.value.setText(getSharedPreferences("p3r", 0).getBoolean("look", true) ? "Looked for when the app opens" : "Only when you ask");
    }
    private void look(boolean tapped) {
        if (looking || busy) return; looking = true; updates(); String have = Update.version(this);
        new Thread(() -> { Update.New n = null; String e = null; try { n = Update.look(Update.LIST, have, Update.PAGE + "/releases/download/"); } catch (Exception x) { e = x instanceof java.net.UnknownHostException ? "no connection" : x.getMessage(); } Update.New got = n; String bad = e;
            runOnUiThread(() -> { looking = false; if (isDestroyed()) return; if (bad == null) { found = got; ready = false; } updates();
                if (found != null && (tapped || front && !found.version.equals(getSharedPreferences("p3r", 0).getString("later", "")))) ask(); else if (tapped) android.widget.Toast.makeText(this, bad == null ? "This is the newest version." : "The updates could not be looked up: " + bad + ".", android.widget.Toast.LENGTH_LONG).show(); }); }, "update").start();
    }
    private void ask() {
        if (asking || busy || found == null) return; asking = true; Update.New n = found; SharedPreferences p = getSharedPreferences("p3r", 0); String t = n.notes.length() > 1500 ? n.notes.substring(0, 1500) + " ..." : n.notes;
        new android.app.AlertDialog.Builder(this).setTitle("Version " + n.version + " is out").setMessage((t.isEmpty() ? "" : t + "\n\n") + "Download " + Math.max(1, n.size >> 20) + " MB and install it? Saves and settings stay. If the game is still open, save first: installing closes it.")
            .setPositiveButton("Update", (g, i) -> fetch(n)).setNegativeButton("Later", (g, i) -> p.edit().putString("later", n.version).apply()).setOnDismissListener(g -> asking = false).show();
    }
    private void fetch(Update.New n) {
        if (busy) return; work(true); error = null; doing = "Downloading version " + n.version; more = "Saves and settings stay."; done = 0; show(); File f = Update.file(this); android.content.Context app = getApplicationContext();
        new Thread(() -> { String e = null; try { Update.fetch(n, f, k -> main(() -> { done = k / 100f; if (now != null) now.show(); })); e = Update.check(app, f); if (e != null) f.delete(); } catch (Exception x) { e = "The update could not be downloaded: " + (x instanceof java.net.UnknownHostException ? "no connection" : x.getMessage()) + "."; } String bad = e;
            main(() -> { work(false); error = bad; Start s = now; if (s == null) return; s.found = n; s.ready = bad == null; s.updates(); s.show(); if (s.ready && s.front) s.install(); }); }, "update").start();
    }
    private void install() {   // Android asks once more, and the first time for the leave to install at all
        try { Update.install(this, Update.file(this), e -> { error = e; show(); }); } catch (Exception e) { error = "The update could not be installed: " + e.getMessage(); ready = false; updates(); show(); }
    }

    static final int MADE = 130;   // 30 drawn, and one made between each two (dm/android/fgen.inc)
    static final int[] RATES = {60, MADE, 40, 30}; static final String[] RATE = {"60 fps", "30 fps shown as 60, cooler", "40 fps, cooler", "30 fps, coolest"}, LEVEL = {"Full", "Light", "Lightest, coolest"}, TOUCH = {"Automatic, hidden while a controller is used", "Always shown", "Off"};
    private static int at(int[] a, int v) { for (int i = 0; i < a.length; i++) if (a[i] == v) return i; return 0; }
    private interface Chosen { void of(int i); }
    private android.app.AlertDialog.Builder list(String title, String[] words, int now, Chosen c) { return new android.app.AlertDialog.Builder(this).setTitle(title).setSingleChoiceItems(words, now, (g, i) -> { g.dismiss(); c.of(i); save(); settings(); }).setNegativeButton("Cancel", null); }
    private void save() { getSharedPreferences("p3r", 0).edit().putString("driver", driver).putInt("scale3", scale).putInt("buttons", buttons).putInt("effects", level).putInt("fps", fps).putInt("pad", labels).putBoolean("second", second).putBoolean("safe", safe).apply(); }
    private void settings() {
        ui.rate.value.setText(RATE[at(RATES, fps)]); ui.picture.value.setText(WORDS[at(SCALES, scale)] + (at(SCALES, scale) < 5 ? ", lower when the frame rate needs it" : "")); ui.effects.value.setText(LEVEL[level]); ui.touch.value.setText(TOUCH[buttons]);
        InputDevice d = Game.pad(); ui.pad.value.setText(words()[labels] + (labels != 0 || d == null ? "" : ", now " + Labels.WORDS[Labels.of(d.getVendorId(), d.getProductId(), 0, "").kind]));
        ui.second.view.setVisibility(Setup.two(this) ? View.VISIBLE : View.GONE); ui.second.value.setText(second ? "Shows the game's menus" : "Off"); ui.gpu.value.setText(driver.isEmpty() ? "The device's own" : title(driver)); ui.safe.value.setText(safe ? "On, slower" : "Off. Try it if something looks wrong in the game");
    }
    // GPU driver: the system's, or one installed from an .adpkg zip (Drivers.java)
    private String title(String d) { return Drivers.title(new File(Drivers.root(this), d.substring(0, d.indexOf('/')))); }
    private void drivers() {
        java.util.ArrayList<String> l = Drivers.list(this); String[] w = new String[l.size() + 2]; w[0] = "The device's own"; for (int i = 0; i < l.size(); i++) w[i + 1] = title(l.get(i)); w[l.size() + 1] = "Add a driver (.zip)";
        android.app.AlertDialog.Builder b = list("GPU driver", w, l.indexOf(driver) + 1, i -> { if (i <= l.size()) { driver = i == 0 ? "" : l.get(i - 1); return; }
            try { startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), 2); } catch (Exception e) { error = "This device has no file picker."; show(); } });
        if (!driver.isEmpty()) b.setNeutralButton("Remove the chosen one", (g, i) -> { Drivers.remove(this, driver); driver = ""; save(); settings(); }); b.show();
    }
    // The controller: which pictures the game shows for its buttons, and which of them confirms (Labels). Automatic goes by its maker
    private static String[] words() { String[] w = Labels.WORDS.clone(); w[0] = "Automatic"; return w; }
    /** Pads with A on the right: does that button send A's code, or that of its place? */
    private void learn() {
        if (Game.pad() == null) return; SharedPreferences p = getSharedPreferences("p3r", 0);
        new android.app.AlertDialog.Builder(this).setTitle("Press the button marked A").setMessage("On the controller you play with.").setNegativeButton("Skip", null).setOnKeyListener((g, c, k) -> {
            InputDevice d = k.getDevice(); if (c != KeyEvent.KEYCODE_BUTTON_A && c != KeyEvent.KEYCODE_BUTTON_B || !Game.gamepad(d)) return false;
            if (k.getAction() == KeyEvent.ACTION_UP) { if (k.getEventTime() - k.getDownTime() < 5000 && k.getDownTime() > asked) { p.edit().putString("sends", Labels.learn(p.getString("sends", ""), d.getVendorId(), d.getProductId(), c == KeyEvent.KEYCODE_BUTTON_A)).apply(); g.dismiss(); } } return true;
        }).show(); asked = android.os.SystemClock.uptimeMillis();
    }
    private long asked;   // the press that chose the line in the list does not count
    private static int known(int s) { return s == 100 ? 101 : s == 67 ? 0 : s; }   // what an app from before 2026-12-23 saved: "full (1080p)" and "fast (720p)", both of which ran at 30 fps

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b); now = this; awake(); SharedPreferences p = getSharedPreferences("p3r", 0); fps = RATES[at(RATES, p.getInt("fps", p.getBoolean("sixty", true) ? 60 : 30))]; scale = SCALES[at(SCALES, known(p.getInt("scale3", 0)))];   // "sixty", "light2": what an app from before 2026-12-25 saved
        level = p.getInt("effects", p.getBoolean("light2", true) ? 1 : 0); if (level < 0 || level >= LEVEL.length) level = 1; labels = p.getInt("pad", 0); if (labels < 0 || labels >= Labels.WORDS.length) labels = 0; buttons = Math.max(0, Math.min(2, p.getInt("buttons", 0)));
        second = p.getBoolean("second", true); safe = p.getBoolean("safe", false); driver = p.getString("driver", ""); if (!Drivers.list(this).contains(driver)) driver = "";
        build(); if (setting) tick(); if (b == null && p.getBoolean("look", true)) look(false);
    }
    @Override protected void onDestroy() { if (now == this) now = null; super.onDestroy(); }
    private static boolean wide(Configuration c) { return c.screenWidthDp >= 600 && c.screenWidthDp > c.screenHeightDp; }
    @Override public void onConfigurationChanged(Configuration c) { super.onConfigurationChanged(c); build(); show(); }   // another screen of a foldable, a larger text: the manifest keeps Android from making this screen anew
    private void build() {
        wide = wide(getResources().getConfiguration()); ui = new Screen(this, wide); setContentView(ui.root);
        ui.root.setOnApplyWindowInsetsListener((v, i) -> { android.graphics.Insets n = i.getInsets(android.view.WindowInsets.Type.displayCutout() | android.view.WindowInsets.Type.systemBars()); ui.body.setPadding(n.left, n.top, n.right, n.bottom); return i; });
        ui.play.setOnClickListener(x -> play()); ui.pick.setOnClickListener(x -> { if (goOn) start(null); else choose(); }); ui.update.setOnClickListener(x -> { if (ready) install(); else if (found != null) ask(); else look(true); });
        ui.rate.view.setOnClickListener(x -> list("Frame rate", RATE, at(RATES, fps), i -> fps = RATES[i]).show()); ui.picture.view.setOnClickListener(x -> list("Picture", WORDS, at(SCALES, scale), i -> scale = SCALES[i]).show()); ui.effects.view.setOnClickListener(x -> list("Effects", LEVEL, level, i -> level = i).show());
        ui.pad.view.setOnClickListener(x -> list("What the controller's buttons show", words(), labels, i -> { labels = i; if (i == Labels.SWITCH) learn(); }).show()); ui.touch.view.setOnClickListener(x -> list("Touch buttons", TOUCH, buttons, i -> buttons = i).show()); ui.second.view.setOnClickListener(x -> { second = !second; save(); settings(); });
        ui.gpu.view.setOnClickListener(x -> drivers()); ui.safe.view.setOnClickListener(x -> { safe = !safe; save(); settings(); }); ui.report.value.setText("Shares the last log and details of the device, with the app you choose"); ui.report.view.setOnClickListener(x -> share()); ui.auto.view.setOnClickListener(x -> { SharedPreferences p = getSharedPreferences("p3r", 0); p.edit().putBoolean("look", !p.getBoolean("look", true)).apply(); updates(); });
        settings(); updates();
    }
    private String last, lacks = "";
    /** What is wrong with this device or was with the last game, looked up off the main thread: a driver may take its time. */
    private void look() { new Thread(() -> { String l = Report.last(getApplicationContext()), g = Report.lacks(Setup.graphics()); runOnUiThread(() -> { last = l; lacks = driver.isEmpty() && !g.isEmpty() ? "\n\n" + g : ""; show(); }); }, "look").start(); }
    private void share() { new Thread(() -> { String t = Report.text(getApplicationContext(), driver, safe); runOnUiThread(() -> { try { startActivity(Intent.createChooser(new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_SUBJECT, "P3R for Android: a problem").putExtra(Intent.EXTRA_TEXT, t), "Report a problem")); } catch (Exception e) { error = "The report could not be shared: " + e.getMessage(); show(); } }); }, "report").start(); }
    private void play() { save(); last = null; error = null; Report.seen(this); startActivity(new Intent(this, Game.class).putExtra("scale", scale).putExtra("buttons", buttons).putExtra("effects", level).putExtra("fps", fps).putExtra("pad", labels).putExtra("second", second).putExtra("driver", driver).putExtra("safe", safe)); }

    @Override protected void onResume() { super.onResume(); front = true; settings(); show(); look(); }
    @Override protected void onPause() { front = false; super.onPause(); }
    private void show() {
        if (busy) { ui.state(Screen.BUSY, doing, more, done); buttons(false, false, ""); return; }
        File dir = getExternalFilesDir(null); if (dir == null) { ui.state(Screen.WRONG, "No storage", "The app's storage is not available.", -1); buttons(false, false, ""); return; }
        new File(dir, "mod").mkdirs(); new File(dir, "gpu").mkdirs(); boolean whole = Setup.image(dir) || Setup.readable(this), can = Setup.data(this, dir) && Setup.current(this, dir) && missing(dir).isEmpty(), art = Setup.artMade(dir) || !Setup.two(this); goOn = whole && !(can && art);
        if (error != null) ui.state(Screen.WRONG, "That did not work", error, -1);
        else if (!whole) ui.state(Screen.NEEDS, Setup.nup(this) == null ? "Choose your game" : "The game file is gone", Setup.nup(this) == null ? "Your own .nup dump of the Switch 2 version with update 262144. Keep it on the device: it is read where it is. A compressed one is unpacked first, which takes about 23 GB more." + lacks : "Your .nup is no longer where it was. Choose it again.", -1);
        else if (!can) ui.state(Screen.NEEDS, "Setup is not finished", "It goes on where it stopped.", -1); else if (last != null) ui.state(Screen.WRONG, "The game stopped last time", last, -1); else ui.state(Screen.READY, "Ready to play", (art ? "" : "The second screen is not set up yet.") + lacks, -1);
        buttons(can, true, goOn ? "Finish setting up" : whole ? "Choose another game file" : "Choose game file");
    }
    /** Play only once it works; until then the other large button is the one to press. */
    private void buttons(boolean can, boolean free, String choose) {
        boolean first = ui.play.getTag() != (Object) can; ui.play.setTag(can); ui.play.setVisibility(can ? View.VISIBLE : View.GONE); ui.pick.setVisibility(free ? View.VISIBLE : View.GONE); ui.pick.setText(choose); ui.important(ui.pick, !can); Screen.enabled(ui.update, !busy);
        if (first && free) (can ? ui.play : ui.pick).requestFocus();
    }
    private void choose() { error = null; try { startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), 1); } catch (Exception e) { error = "This device has no file picker."; show(); } }
    @Override protected void onActivityResult(int q, int r, Intent i) {
        super.onActivityResult(q, r, i);
        if (q == 2) { if (r != RESULT_OK || i == null || i.getData() == null) return; android.net.Uri u = i.getData(); new Thread(() -> { String e = Drivers.install(getApplicationContext(), u); runOnUiThread(() -> { error = e; if (e == null) { driver = Drivers.installed; save(); settings(); } show(); }); }, "driver").start(); return; }
        if (q != 1 || r != RESULT_OK || i == null || i.getData() == null || busy) return;
        start(i.getData());
    }
    private void start(android.net.Uri u) {
        if (busy) return; work(true); setting = true; error = null; File dir = getExternalFilesDir(null); android.content.Context app = getApplicationContext(); doing = "Setting up"; more = ""; done = 0; show(); tick();
        new Thread(() -> { String e = dir == null ? "The app's storage is not available." : Setup.run(app, u, dir); main(() -> { setting = false; work(false); error = e; if (now != null) now.show(); }); }, "setup").start();
    }
    private void tick() {
        if (!setting || isDestroyed()) return;
        if (Setup.unpacking) { doing = "Unpacking the game"; done = Setup.unpacked() / 1000f; more = String.format(java.util.Locale.ROOT, "%.1f%%", done * 100) + ". Your .nup is compressed, so this is done once. Leave the app open."; show(); ui.root.postDelayed(this::tick, 200); return; }
        int s = Setup.shadersDone(); doing = s < 0 ? "Setting up: the game code" : Setup.art ? "Setting up: the second screen" : "Setting up: the shaders"; done = s < 0 ? Setup.percent() / 100f : s / 1000f;
        more = String.format(java.util.Locale.ROOT, "%.1f%%", done * 100) + (s < 0 || Setup.art ? "" : ". This takes a while the first time. Leave the app open."); show(); ui.root.postDelayed(this::tick, 200);
    }
    /** What the app still lacks, the game data aside: the player's .nup or a RomFS.img made on a PC gives that. */
    static String missing(File dir) {
        StringBuilder s = new StringBuilder();
        for (String m : Setup.MODULES) if (!new File(dir, "mod/" + m + ".patched.bin").isFile()) { s.append("game code  "); break; }
        if (!new File(dir, "gpu/shaders.vks").isFile()) s.append("shaders");
        return s.toString().trim();
    }
}
