package com.nxnative.p3r;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import java.io.File;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.util.List;

/** Why the game or the setup ended, in words for the player, and a text about it that the player may share. Nothing is sent from here. */
final class Report {
    /** What the device's driver lacks, for the player; "" = nothing. g: Setup.graphics() */
    static String lacks(String[] g) {
        if (g.length < 4 || g[2].isEmpty()) return g.length > 3 && (g[3].startsWith("subgroups") || g[3].startsWith("converts")) ? "This GPU (" + g[0] + ") is of a kind nobody has tested. Loading takes longer and some effects may be wrong." : "";
        String s = "This device's graphics driver (" + g[0] + ", Vulkan " + g[1] + ") lacks " + g[2] + ", so the game will probably not start.";
        return g[0].contains("Adreno") ? s + " A newer driver (Turnip) can help: GPU driver, below System." : s;
    }
    /** One line of the game's log about its end, in words for the player. */
    static String plain(String fatal) {
        String f = fatal.replaceFirst("^.*FATAL ", "").replaceFirst("^\\[vk\\] ", "").trim();
        if (f.contains("Vulkan 1.3 is needed") || f.contains("the driver lacks") || f.contains("the driver cannot share")) return "The graphics driver is too old for the game (" + f + "). On a Snapdragon device a newer driver (Turnip) can help: GPU driver, below System.";
        if (f.contains("image memory refused") || f.equals("memory") || f.contains("vkAllocateMemory")) return "The game ran out of memory (" + f + "). Close other apps and choose a lower Picture.";
        if (f.contains("the GPU was lost")) return "The graphics driver stopped (" + f + "). Try Compatibility mode, or another GPU driver.";
        if (f.contains("shader library")) return "The prepared shaders are damaged. \"Finish setting up\" makes them again.";
        return "It ended with: " + f;
    }
    static String fatal(String log) { int a = log.lastIndexOf("FATAL "); if (a < 0) return null; int b = log.lastIndexOf('\n', a) + 1, e = log.indexOf('\n', a); String s = log.substring(b, e < 0 ? log.length() : e); return s.length() > 300 ? s.substring(0, 300) : s; }

    private static List<ApplicationExitInfo> exits(Context c) { try { return c.getSystemService(ActivityManager.class).getHistoricalProcessExitReasons(null, 0, 6); } catch (Exception e) { return java.util.Collections.emptyList(); } }
    static boolean bad(int reason, int status) {
        return reason == ApplicationExitInfo.REASON_CRASH || reason == ApplicationExitInfo.REASON_CRASH_NATIVE || reason == ApplicationExitInfo.REASON_LOW_MEMORY || reason == ApplicationExitInfo.REASON_ANR || reason == ApplicationExitInfo.REASON_INITIALIZATION_FAILURE
            || reason == ApplicationExitInfo.REASON_EXIT_SELF && status != 0 || reason == ApplicationExitInfo.REASON_SIGNALED && status != 9;   // 9: swiped away, or stopped by the system
    }
    /** How the game's last run ended, when badly and not said before; null = well. */
    static String last(Context c) {
        for (ApplicationExitInfo x : exits(c)) {
            if (!x.getProcessName().endsWith(":game")) continue;
            if (!bad(x.getReason(), x.getStatus()) || x.getTimestamp() <= c.getSharedPreferences("p3r", 0).getLong("seen", 0)) return null;
            String tail = " \"Report a problem\" shares the details."; if (x.getReason() == ApplicationExitInfo.REASON_LOW_MEMORY) return "Android closed it because the memory ran out. Close other apps and choose a lower Picture." + tail;
            File d = c.getExternalFilesDir(null); String f = d == null ? null : fatal(end(new File(d, "log.txt"), 400_000)); return (f == null ? "It crashed (" + why(x) + ")." : plain(f)) + tail;
        }
        return null;
    }
    /** The game's last run ended by a crash, not by being closed or for want of memory. */
    static boolean crashed(Context c) { for (ApplicationExitInfo x : exits(c)) if (x.getProcessName().endsWith(":game")) return bad(x.getReason(), x.getStatus()) && x.getReason() != ApplicationExitInfo.REASON_LOW_MEMORY; return false; }
    static void seen(Context c) { c.getSharedPreferences("p3r", 0).edit().putLong("seen", System.currentTimeMillis()).apply(); }
    private static String why(ApplicationExitInfo x) { return "reason " + x.getReason() + ", status " + x.getStatus() + (x.getDescription() == null ? "" : ", " + x.getDescription()); }

    private static String part(File f, long at, int max) { try (RandomAccessFile r = new RandomAccessFile(f, "r")) { r.seek(Math.max(0, at)); byte[] b = new byte[(int) Math.min(max, r.length() - r.getFilePointer())]; r.readFully(b); return new String(b, StandardCharsets.UTF_8); } catch (Exception e) { return ""; } }
    static String end(File f, int max) { return part(f, f.length() - max, max); }
    /** The start of a log, what went wrong in it, and its end: under 45,000 characters, as an app may not hand over much more than that. */
    static String digest(String head, String tail) {
        StringBuilder s = new StringBuilder(clip(head, 9000, true)).append("\n...\n"); int n = 0; for (String l : tail.split("\n")) if ((l.contains("[RED]") || l.contains("FATAL")) && n++ < 40) s.append(clip(l, 300, true)).append('\n');
        return s.append("...\n").append(clip(tail, 22000, false)).toString();
    }
    private static String clip(String s, int n, boolean front) { return s.length() <= n ? s : front ? s.substring(0, n) : s.substring(s.length() - n); }
    static String text(Context c, String driver, boolean safe) {
        StringBuilder s = new StringBuilder("P3R for Android"); File d = c.getExternalFilesDir(null);
        try {
            s.append(' ').append(c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionName).append("\n").append(android.os.Build.MANUFACTURER).append(' ').append(android.os.Build.MODEL).append(", Android ").append(android.os.Build.VERSION.RELEASE).append(" (").append(android.os.Build.VERSION.SDK_INT).append(")");
            if (android.os.Build.VERSION.SDK_INT >= 31) s.append(", ").append(android.os.Build.SOC_MANUFACTURER).append(' ').append(android.os.Build.SOC_MODEL);
            ActivityManager.MemoryInfo m = new ActivityManager.MemoryInfo(); c.getSystemService(ActivityManager.class).getMemoryInfo(m); s.append("\nmemory ").append(m.totalMem >> 20).append(" MB, free ").append(m.availMem >> 20).append(" MB; storage free ").append(d == null ? -1 : d.getUsableSpace() >> 20).append(" MB; memory pages of ").append(android.system.Os.sysconf(android.system.OsConstants._SC_PAGESIZE));
            s.append("\nGPU: ").append(String.join(" | ", Setup.graphics())).append("\ndriver: ").append(driver.isEmpty() ? "the device's own" : driver).append(safe ? ", compatibility mode" : "");
            if (d != null) { s.append("\nsetup:"); for (String n : new String[]{"RomFS.img", "RomFS.img.part", "mod/done", "mod/main.patched.bin", "gpu/shaders.vks", "gpu/shaders.vks.part", "companion.pack"}) { File f = new File(d, n); s.append(' ').append(n).append('=').append(f.isFile() ? f.length() : -1); } }
            android.content.SharedPreferences p = c.getSharedPreferences("p3r", 0); s.append(" chosen=").append(Setup.nup(c) != null).append(" compressed=").append(p.getBoolean("packed", false)).append(" tries=").append(p.getInt("tries2", 0));
            for (ApplicationExitInfo x : exits(c)) s.append("\nended ").append(new java.util.Date(x.getTimestamp())).append(": ").append(x.getProcessName()).append(", ").append(why(x)).append(", ").append(x.getPss() >> 10).append(" MB");
            for (ApplicationExitInfo x : exits(c)) if (x.getReason() == ApplicationExitInfo.REASON_CRASH_NATIVE) { s.append("\ntrace: ").append(trace(x)); break; }
        } catch (Exception e) { s.append("\n").append(e); }
        if (d != null) { File f = new File(d, "log.txt"); s.append("\n\nlog.txt, ").append(f.length()).append(" bytes\n").append(digest(part(f, 0, 12000), end(f, 400_000))); }
        return s.toString();
    }
    /** The readable words of a native crash's record (Android 12 and later). */
    private static String trace(ApplicationExitInfo x) {
        try (java.io.InputStream in = x.getTraceInputStream()) { if (in == null) return "none"; byte[] b = new byte[60000]; int n = 0, k; while (n < b.length && (k = in.read(b, n, b.length - n)) > 0) n += k; return clip(words(b, n), 6000, true); } catch (Exception e) { return e.toString(); }
    }
    static String words(byte[] b, int n) { StringBuilder s = new StringBuilder(); int a = 0; for (int i = 0; i <= n; i++) if (i == n || b[i] < 32 || b[i] > 126) { if (i - a >= 6) s.append(new String(b, a, i - a, StandardCharsets.US_ASCII)).append("; "); a = i + 1; } return s.toString(); }
}
