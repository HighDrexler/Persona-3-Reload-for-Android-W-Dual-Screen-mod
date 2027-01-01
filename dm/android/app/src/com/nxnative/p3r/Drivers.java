package com.nxnative.p3r;

import android.content.Context;
import android.net.Uri;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import org.json.JSONObject;

/** Custom Vulkan drivers (Turnip and the like) in the emulators' .adpkg zip form: meta.json with "libraryName", and that library.
 *  Installed into files/gpu_drivers/<name>/; the game loads the chosen one through libadrenotools (gpu/p3r_gpu.c, nvn_vk.c DM_VK_DRIVER),
 *  whose libraries ship as assets/gpu/ and are copied to files/gpu_hooks/ (the APK keeps its native libraries packed). */
final class Drivers {
    static volatile String installed = "";   // "name/library" of the last one install() put in
    static File root(Context c) { File d = new File(c.getFilesDir(), "gpu_drivers"); d.mkdirs(); return d; }

    /** The installed drivers: folder name and library, as "name/library". */
    static ArrayList<String> list(Context c) {
        ArrayList<String> r = new ArrayList<>(); File[] ds = root(c).listFiles(); if (ds == null) return r;
        for (File d : ds) { String lib = library(d); if (lib != null && new File(d, lib).isFile()) r.add(d.getName() + "/" + lib); }
        java.util.Collections.sort(r); return r;
    }
    static String library(File d) { try { return new JSONObject(new String(Files.readAllBytes(new File(d, "meta.json").toPath()), StandardCharsets.UTF_8)).getString("libraryName"); } catch (Exception e) { return null; } }
    static String title(File d) { try { JSONObject j = new JSONObject(new String(Files.readAllBytes(new File(d, "meta.json").toPath()), StandardCharsets.UTF_8)); return j.optString("name", d.getName()); } catch (Exception e) { return d.getName(); } }

    /** Installs a picked .adpkg zip; returns null, or what went wrong. */
    static String install(Context c, Uri u) {
        File tmp = new File(root(c), ".new"); delete(tmp); tmp.mkdirs();
        try (InputStream in = c.getContentResolver().openInputStream(u); ZipInputStream z = new ZipInputStream(in)) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                String n = new File(e.getName()).getName(); if (e.isDirectory() || n.isEmpty() || n.startsWith(".")) continue;
                try (OutputStream o = new FileOutputStream(new File(tmp, n))) { byte[] b = new byte[1 << 16]; for (int k; (k = z.read(b)) > 0; ) o.write(b, 0, k); }
            }
        } catch (Exception e) { delete(tmp); return "That file could not be read as a driver package (" + e.getMessage() + ")."; }
        String lib = library(tmp); if (lib == null || !new File(tmp, lib).isFile()) { delete(tmp); return "That zip is not a driver package: it needs meta.json with libraryName, and that library."; }
        String name = title(tmp).replaceAll("[^A-Za-z0-9._-]+", "_"); if (name.length() > 60) name = name.substring(0, 60); if (name.isEmpty() || name.startsWith(".")) name = "driver" + name;   // "" and ".." are other folders
        File to = new File(root(c), name); delete(to); if (!tmp.renameTo(to)) return "The driver could not be installed."; installed = name + "/" + lib; return null;
    }
    static void remove(Context c, String choice) { int s = choice.indexOf('/'); if (s > 0) delete(new File(root(c), choice.substring(0, s))); }

    /** Environment lines for the game, or none when no driver is chosen (or it is gone). */
    static void env(Context c, String choice, ArrayList<String> e) {
        if (choice == null || choice.isEmpty()) return; File lib = new File(root(c), choice); if (!lib.isFile()) return;
        File hooks = new File(c.getFilesDir(), "gpu_hooks"); hooks.mkdirs();
        try { long stamp = c.getPackageManager().getPackageInfo(c.getPackageName(), 0).lastUpdateTime; File mark = new File(hooks, ".stamp");
            String want = Long.toString(stamp); boolean fresh = mark.isFile() && new String(Files.readAllBytes(mark.toPath()), StandardCharsets.UTF_8).equals(want);
            if (!fresh) { for (String n : new String[]{"libp3r_gpu.so", "libhook_impl.so", "libmain_hook.so"}) try (InputStream in = c.getAssets().open("gpu/" + n); OutputStream o = new FileOutputStream(new File(hooks, n))) { byte[] b = new byte[1 << 16]; for (int k; (k = in.read(b)) > 0; ) o.write(b, 0, k); }
                Files.write(mark.toPath(), want.getBytes(StandardCharsets.UTF_8)); }
        } catch (Exception x) { android.util.Log.w("p3r", "GPU driver hooks: " + x); return; }
        e.add("DM_VK_DRIVER=" + lib.getPath()); e.add("DM_VK_HOOKS=" + hooks.getPath() + "/");
    }
    static void delete(File f) { File[] k = f.listFiles(); if (k != null) for (File x : k) delete(x); f.delete(); }
}
