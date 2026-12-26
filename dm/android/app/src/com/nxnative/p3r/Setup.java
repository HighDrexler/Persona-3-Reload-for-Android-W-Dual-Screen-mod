package com.nxnative.p3r;

import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.InputStream;

/** The player's .nup: picked once, read in place from then on (the game data is never copied), and the code modules made from it (setup.c). */
final class Setup {
    static { System.loadLibrary("p3rsetup"); }
    private static native String check(int fd);
    private static native String code(int fd, byte[] patch, String dir);
    private static native String shaders(int fd, String rom, byte[] index, String dir, int threads, boolean art);
    static native int percent();
    static native int shadersDone();
    static native void stop();
    /** Goes up when the converter's output changes: shaders made by an older app are made again. */
    private static final String SHADERS = "2", ART = "3";
    /** The second screen's pack is being made, not the shaders. */
    static volatile boolean art;
    static final String[] MODULES = {"main", "subsdk0", "sdk"};

    static Uri nup(Context c) { String s = c.getSharedPreferences("p3r", 0).getString("nup", ""); return s.isEmpty() ? null : Uri.parse(s); }
    /** The picked file, opened; null when it is gone or the app may no longer read it. */
    static ParcelFileDescriptor open(Context c) { Uri u = nup(c); if (u == null) return null; try { return c.getContentResolver().openFileDescriptor(u, "r"); } catch (Exception e) { return null; } }
    static boolean readable(Context c) { try (ParcelFileDescriptor f = open(c)) { return f != null && f.getStatSize() > 0; } catch (Exception e) { return false; } }
    static boolean made(File dir) { for (String m : MODULES) if (!new File(dir, "mod/" + m + ".patched.bin").isFile()) return false; return new File(dir, "mod/done").isFile(); }

    private static byte[] asset(Context c, String name) throws java.io.IOException { try (InputStream in = c.getAssets().open(name)) { ByteArrayOutputStream p = new ByteArrayOutputStream(); byte[] b = new byte[1 << 16]; for (int n; (n = in.read(b)) > 0; ) p.write(b, 0, n); return p.toByteArray(); } }
    private static String read(File f) { try (java.io.FileInputStream in = new java.io.FileInputStream(f)) { byte[] b = new byte[64]; int n = in.read(b); return n < 1 ? "" : new String(b, 0, n); } catch (Exception e) { return ""; } }
    private static void write(File f, byte[] b) throws java.io.IOException { File t = new File(f.getPath() + ".part"); try (java.io.FileOutputStream o = new java.io.FileOutputStream(t)) { o.write(b); } if (!t.renameTo(f)) throw new java.io.IOException(f.getName() + " cannot be written"); }
    /** The pipelines made at the start and the buttons of other controllers: this app's, where older ones lie. */
    static void list(Context c, File dir) { for (String n : new String[]{"pipelines.vkp", "pads.bin"}) try { byte[] b = asset(c, n); File f = new File(dir, "gpu/" + n); if (f.length() != b.length || !java.util.Arrays.equals(java.nio.file.Files.readAllBytes(f.toPath()), b)) write(f, b); } catch (java.io.IOException e) { android.util.Log.w("p3r", n, e); } }
    private static String stamp(byte[] b) { java.util.zip.CRC32 k = new java.util.zip.CRC32(); k.update(b); return Long.toHexString(k.getValue()); }

    /** What this app makes itself is there and of this version. Files a PC put there (no stamps) are taken as they are. */
    static boolean current(Context c, File dir) {
        try {
            String m = read(new File(dir, "mod/done")), s = read(new File(dir, "gpu/shaders.made")); boolean code = true; for (String n : MODULES) code &= new File(dir, "mod/" + n + ".patched.bin").isFile();
            return code && (m.isEmpty() || m.equals(stamp(asset(c, "code.patch")))) && new File(dir, "gpu/shaders.vks").isFile() && (s.isEmpty() || s.equals(SHADERS)) && new File(dir, "gpu/pipelines.vkp").isFile();
        } catch (Exception e) { return true; }
    }

    /** The same for the second screen's art; the game runs without it. */
    static boolean artMade(File dir) { String s = read(new File(dir, "companion.made")); return new File(dir, "companion.pack").isFile() && (s.isEmpty() || s.equals(ART)); }

    /** A device with a second screen: only that needs the second screen's art. */
    static boolean two(Context c) { for (android.view.Display d : c.getSystemService(android.hardware.display.DisplayManager.class).getDisplays()) if (d.getDisplayId() != android.view.Display.DEFAULT_DISPLAY && (d.getFlags() & android.view.Display.FLAG_PRIVATE) == 0) return true; return false; }

    /** Off the main thread. u: the .nup just picked, or null to go on with what is there. null = ready, else what went wrong, for the player. */
    static String run(Context c, Uri u, File dir) {
        try {
            new File(dir, "mod").mkdirs(); new File(dir, "aoc").mkdirs(); new File(dir, "gpu").mkdirs(); File rom = new File(dir, "RomFS.img"), done = new File(dir, "mod/done"), made = new File(dir, "gpu/shaders.made"), vks = new File(dir, "gpu/shaders.vks"); String bad;
            boolean picked = u != null; if (!picked) u = nup(c);
            ParcelFileDescriptor f = u == null ? null : c.getContentResolver().openFileDescriptor(u, "r");
            try {
                byte[] patch = asset(c, "code.patch"); String was = read(done);
                if (f != null && (picked || !made(dir) || !was.equals(stamp(patch)))) {
                    if ((bad = check(f.getFd())) != null) return bad;
                    done.delete(); if ((bad = code(f.getFd(), patch, dir.getPath())) != null) return bad;
                    if (picked) { c.getContentResolver().takePersistableUriPermission(u, Intent.FLAG_GRANT_READ_URI_PERMISSION); c.getSharedPreferences("p3r", 0).edit().putString("nup", u.toString()).commit(); }   // commit: the game's process reads it
                    write(done, stamp(patch).getBytes());
                }
                if (!vks.isFile() || made.isFile() && !read(made).equals(SHADERS)) {
                    if (f == null && !rom.isFile()) return "Choose your .nup first.";
                    if (dir.getUsableSpace() < 900L << 20 && !new File(vks.getPath() + ".part").isFile()) return "The shaders need 900 MB of free storage.";
                    if (!read(made).equals(SHADERS)) { vks.delete(); new File(vks.getPath() + ".part").delete(); new File(vks.getPath() + ".log").delete(); }   // another app's
                    write(made, SHADERS.getBytes());   // first: a library without it would pass for one a PC made
                    if ((bad = shaders(f == null ? -1 : f.getFd(), f == null ? rom.getPath() : null, asset(c, "shaders.idx"), dir.getPath(), Math.max(1, Runtime.getRuntime().availableProcessors() - 1), false)) != null) return bad;
                }
                File list = new File(dir, "gpu/pipelines.vkp"); if (!list.isFile()) write(list, asset(c, "pipelines.vkp"));
                if (!artMade(dir) && two(c)) {
                    if (f == null && !rom.isFile()) return "Choose your .nup first.";
                    if (dir.getUsableSpace() < 300L << 20) return "The second screen needs 300 MB of free storage.";
                    File pack = new File(dir, "companion.pack"); pack.delete(); write(new File(dir, "companion.made"), ART.getBytes()); art = true;   // four at a time: each holds whole pictures
                    if ((bad = shaders(f == null ? -1 : f.getFd(), f == null ? rom.getPath() : null, asset(c, "art.idx"), dir.getPath(), Math.min(4, Math.max(1, Runtime.getRuntime().availableProcessors() - 1)), true)) != null) return bad;
                }
                return null;
            } finally { art = false; if (f != null) f.close(); }
        } catch (Exception e) { return "The setup could not be finished: " + e.getMessage(); }
    }
}
