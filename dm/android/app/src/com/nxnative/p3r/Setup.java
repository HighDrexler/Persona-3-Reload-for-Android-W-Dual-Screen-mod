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
    private static native long packed(int fd);
    private static native String unpack(int fd, String dir);
    static native int unpacked();
    private static native String error();
    private static native String gpu();
    /** The game is being unpacked out of a compressed .nup. */
    static volatile boolean unpacking;
    private static String gpu;
    /** The device's own graphics driver: name, Vulkan version, what it lacks for the game, notes. Asked once, off the main thread the first time. */
    static synchronized String[] graphics() { if (gpu == null) gpu = gpu(); return gpu.split("\\|", -1); }
    /** Goes up when the converter's output changes: shaders made by an older app are made again. */
    private static final String SHADERS = "2", ART = "3";
    /** The second screen's pack is being made, not the shaders. */
    static volatile boolean art;
    static final String[] MODULES = {"main", "subsdk0", "sdk"};

    static Uri nup(Context c) { String s = c.getSharedPreferences("p3r", 0).getString("nup", ""); return s.isEmpty() ? null : Uri.parse(s); }
    /** The picked file, opened; null when it is gone or the app may no longer read it. */
    static ParcelFileDescriptor open(Context c) { Uri u = nup(c); if (u == null) return null; try { return c.getContentResolver().openFileDescriptor(u, "r"); } catch (Exception e) { return null; } }
    static boolean readable(Context c) { try (ParcelFileDescriptor f = open(c)) { return f != null && f.getStatSize() > 0; } catch (Exception e) { return false; } }
    static boolean image(File dir) { return Starts.image(new File(dir, "RomFS.img")); }
    /** The game's data can be read: unpacked here (or put here by a PC), or in place in a .nup that is not compressed. */
    static boolean data(Context c, File dir) { return image(dir) || !c.getSharedPreferences("p3r", 0).getBoolean("packed", false) && readable(c); }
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
            boolean picked = u != null; android.content.SharedPreferences p = c.getSharedPreferences("p3r", 0);
            if (picked) try { c.getContentResolver().takePersistableUriPermission(u, Intent.FLAG_GRANT_READ_URI_PERMISSION); } catch (SecurityException e) { return "The app may not keep reading a file chosen there. Choose the .nup with the system's own file picker, from the device's storage."; }
            ParcelFileDescriptor f = picked ? c.getContentResolver().openFileDescriptor(u, "r") : open(c); if (picked && f == null) return "The file cannot be opened. Copy the .nup to the device's own storage and choose it there.";
            try {
                byte[] patch = asset(c, "code.patch"); String was = read(done);
                if (f != null && (picked || !made(dir) || !was.equals(stamp(patch)))) {
                    if ((bad = check(f.getFd())) != null) return bad;
                    done.delete(); if ((bad = code(f.getFd(), patch, dir.getPath())) != null) return bad;
                    long z = packed(f.getFd()); if (z < 0) return error(); android.content.SharedPreferences.Editor e = p.edit().putBoolean("packed", z > 0); if (picked) e.putString("nup", u.toString()); e.commit();   // commit: the game's process reads it
                    write(done, stamp(patch).getBytes());
                }
                boolean code = true; for (String m : MODULES) code &= new File(dir, "mod/" + m + ".patched.bin").isFile();
                if (f == null && (!code || !was.isEmpty() && !was.equals(stamp(patch)))) return "This version of the app needs your .nup once more. Choose it again.";
                boolean packed = p.getBoolean("packed", false); if (!packed) { new File(dir, "RomFS.img.part").delete(); new File(dir, "RomFS.img.at").delete(); }   // left by another .nup
                if (packed && !image(dir)) {
                    if (f == null) return "Choose your .nup first.";
                    unpacking = true; try { if ((bad = unpack(f.getFd(), dir.getPath())) != null) return bad; } finally { unpacking = false; }
                }
                boolean img = f == null || packed;
                if (!vks.isFile() || made.isFile() && !read(made).equals(SHADERS)) {
                    if (f == null && !image(dir)) return "Choose your .nup first.";
                    if (dir.getUsableSpace() < 900L << 20 && !new File(vks.getPath() + ".part").isFile()) return "The shaders need 900 MB of free storage.";
                    if (!read(made).equals(SHADERS)) { vks.delete(); new File(vks.getPath() + ".part").delete(); new File(vks.getPath() + ".log").delete(); }   // another app's
                    write(made, SHADERS.getBytes());   // first: a library without it would pass for one a PC made
                    // (tries2: 0.2.0 counted a fault of its converter) a try that ended with the app (memory, the converter itself): the next ones take less at once; what is done stays done
                    int tries = p.getInt("tries2", 0), cores = Math.max(1, Runtime.getRuntime().availableProcessors() - 1); p.edit().putInt("tries2", tries + 1).commit();
                    bad = shaders(img ? -1 : f.getFd(), img ? rom.getPath() : null, asset(c, "shaders.idx"), dir.getPath(), tries == 0 ? cores : tries == 1 ? Math.min(cores, 3) : 1, false); p.edit().putInt("tries2", 0).commit(); if (bad != null) return bad;
                }
                File list = new File(dir, "gpu/pipelines.vkp"); if (!list.isFile()) write(list, asset(c, "pipelines.vkp"));
                if (!artMade(dir) && two(c)) {
                    if (f == null && !image(dir)) return "Choose your .nup first.";
                    if (dir.getUsableSpace() < 300L << 20) return "The second screen needs 300 MB of free storage.";
                    File pack = new File(dir, "companion.pack"); pack.delete(); write(new File(dir, "companion.made"), ART.getBytes()); art = true;   // four at a time: each holds whole pictures
                    int tries = p.getInt("arttries2", 0), cores = Math.min(4, Math.max(1, Runtime.getRuntime().availableProcessors() - 1)); p.edit().putInt("arttries2", tries + 1).commit();
                    bad = shaders(img ? -1 : f.getFd(), img ? rom.getPath() : null, asset(c, "art.idx"), dir.getPath(), tries == 0 ? cores : 1, true); p.edit().putInt("arttries2", 0).commit(); if (bad != null) return bad;
                }
                return null;
            } finally { art = false; if (f != null) f.close(); }
        } catch (Throwable e) { android.util.Log.w("p3r", "setup", e); return "The setup could not be finished: " + (e.getMessage() == null ? e.toString() : e.getMessage()); }   // running out of memory and a library that does not load are no Exceptions
    }
}
