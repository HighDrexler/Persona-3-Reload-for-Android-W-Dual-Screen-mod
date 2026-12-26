package com.nxnative.p3r;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * New versions of the app from its page on GitHub. A release there counts if it is published, not a test version, its tag is a number (v0.2.1) above this app's and it has an .apk. The request says nothing about the player:
 * no name, no device, no version. What comes is checked three times: its length and SHA-256 as GitHub lists them, that it is this app signed with this app's key, and Android's own installer, which asks the player.
 * Saves, settings and the set-up game stay, as with any update of an app. How a release is made: README.md, "Updates"
 */
final class Update {
    static final String PAGE = "https://github.com/HighDrexler/Persona-3-Reload-for-Android-W-Dual-Screen-mod", LIST = "https://api.github.com/repos/HighDrexler/Persona-3-Reload-for-Android-W-Dual-Screen-mod/releases?per_page=20";
    static final class New { String version, url, sha, notes; long size; }
    interface Step { void at(int percent); }

    // ---- What is on the page (runs on a PC too: tests/.../UpdateTest.java) ----
    static int[] numbers(String v) {   // "v0.2.1" -> 0 2 1; null: no version
        if (v == null || !v.matches("[vV]?\\d{1,6}(\\.\\d{1,6}){0,3}")) return null; String[] p = v.replaceFirst("^[vV]", "").split("\\."); int[] n = new int[4]; for (int i = 0; i < p.length; i++) n[i] = Integer.parseInt(p[i]); return n;
    }
    static boolean newer(String a, String b) { int[] x = numbers(a), y = numbers(b); if (x == null || y == null) return false; for (int i = 0; i < 4; i++) if (x[i] != y[i]) return x[i] > y[i]; return false; }
    /** The newest release above this version, or null. from: where its file must lie */
    static New pick(String json, String have, String from) throws IOException {
        Object all = new Json(json).all(); if (!(all instanceof List)) throw new IOException("no list of releases"); New best = null;
        for (Object o : (List<?>) all) {
            if (!(o instanceof Map)) continue; Map<?, ?> r = (Map<?, ?>) o; Object tag = r.get("tag_name"), files = r.get("assets"); if (!(tag instanceof String) || !(files instanceof List) || r.get("draft") != Boolean.FALSE || r.get("prerelease") != Boolean.FALSE) continue;
            String v = ((String) tag).replaceFirst("^[vV]", ""); if (!newer(v, best == null ? have : best.version)) continue;
            for (Object f : (List<?>) files) {
                if (!(f instanceof Map)) continue; Map<?, ?> a = (Map<?, ?>) f; Object name = a.get("name"), url = a.get("browser_download_url"), size = a.get("size"), sum = a.get("digest");
                if (!(name instanceof String) || !((String) name).toLowerCase(java.util.Locale.ROOT).endsWith(".apk") || !(url instanceof String) || !((String) url).startsWith(from) || !(size instanceof Double) || !"uploaded".equals(a.get("state"))) continue;
                New n = new New(); n.version = v; n.url = (String) url; n.size = ((Double) size).longValue(); n.sha = sum instanceof String && ((String) sum).startsWith("sha256:") ? ((String) sum).substring(7) : ""; Object t = r.get("body"); n.notes = t instanceof String ? ((String) t).trim() : ""; best = n; break;
            }
        }
        return best;
    }
    private static HttpURLConnection open(String url) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection(); c.setConnectTimeout(10000); c.setReadTimeout(20000); c.setRequestProperty("User-Agent", "Android"); c.setUseCaches(false); return c;
    }
    static New look(String list, String have, String from) throws IOException {
        HttpURLConnection c = open(list); c.setRequestProperty("Accept", "application/vnd.github+json");
        try {
            int code = c.getResponseCode(); if (code != 200) throw new IOException(code == 403 || code == 429 ? "GitHub wants a pause, try again in an hour" : "GitHub answers " + code);
            ByteArrayOutputStream o = new ByteArrayOutputStream(); try (InputStream i = c.getInputStream()) { byte[] b = new byte[16384]; for (int n; (n = i.read(b)) > 0; ) { o.write(b, 0, n); if (o.size() > 4 << 20) throw new IOException("the list of releases is too long"); } }
            return pick(new String(o.toByteArray(), StandardCharsets.UTF_8), have, from);
        } finally { c.disconnect(); }
    }
    /** The file, whole and with the right sum, or an exception; one that is there already is not fetched again */
    static void fetch(New n, File to, Step s) throws IOException {
        if (to.isFile() && to.length() == n.size && !n.sha.isEmpty() && n.sha.equalsIgnoreCase(sum(to))) return;
        if (n.size <= 0 || n.size > 512L << 20) throw new IOException("the file's size is not believable");
        File dir = to.getParentFile(), part = new File(dir, to.getName() + ".part"); dir.mkdirs(); if (dir.getUsableSpace() < n.size * 2 + (32 << 20)) throw new IOException("there is not enough free space (" + (n.size * 2 + (32 << 20) >> 20) + " MB needed)");
        HttpURLConnection c = open(n.url);
        try {
            int code = c.getResponseCode(); if (code != 200) throw new IOException("GitHub answers " + code); long got = 0; int told = -1;
            try (InputStream i = c.getInputStream(); FileOutputStream o = new FileOutputStream(part)) { byte[] b = new byte[65536]; for (int k; (k = i.read(b)) > 0; ) { got += k; if (got > n.size) break; o.write(b, 0, k); int p = (int) (got * 100 / n.size); if (p != told) s.at(told = p); } o.getFD().sync(); }
            if (got != n.size) throw new IOException("the download broke off"); if (!n.sha.isEmpty() && !n.sha.equalsIgnoreCase(sum(part))) throw new IOException("the file is damaged");
            to.delete(); if (!part.renameTo(to)) throw new IOException("the file could not be kept");
        } finally { c.disconnect(); part.delete(); }
    }
    static String sum(File f) throws IOException {
        try (InputStream i = new FileInputStream(f)) { java.security.MessageDigest d = java.security.MessageDigest.getInstance("SHA-256"); byte[] b = new byte[65536]; for (int n; (n = i.read(b)) > 0; ) d.update(b, 0, n); StringBuilder s = new StringBuilder(); for (byte x : d.digest()) s.append(String.format("%02x", x)); return s.toString(); }
        catch (java.security.GeneralSecurityException e) { throw new IOException(e); }
    }

    // ---- On the device ----
    static File file(Context c) { return new File(new File(c.getCacheDir(), "update"), "p3r.apk"); }
    static String version(Context c) { try { return c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionName; } catch (PackageManager.NameNotFoundException e) { return "0"; } }
    /** Is it this app, from the same maker, and not older? null: yes. Android refuses another maker's file by itself as well (some versions do not tell the signature of a file) */
    static String check(Context c, File f) {
        try {
            PackageManager m = c.getPackageManager(); PackageInfo a = m.getPackageArchiveInfo(f.getPath(), PackageManager.GET_SIGNING_CERTIFICATES), b = m.getPackageInfo(c.getPackageName(), PackageManager.GET_SIGNING_CERTIFICATES);
            if (a == null || !c.getPackageName().equals(a.packageName)) return "The download is not this app."; if (a.getLongVersionCode() < b.getLongVersionCode()) return "The download is older than what is installed.";
            if (a.signingInfo != null && b.signingInfo != null && !new HashSet<Signature>(Arrays.asList(a.signingInfo.getApkContentsSigners())).equals(new HashSet<Signature>(Arrays.asList(b.signingInfo.getApkContentsSigners())))) return "The download is not signed by the maker of this app. It was not installed.";
            return null;
        } catch (Exception e) { return "The download could not be checked: " + e.getMessage(); }
    }
    interface Done { void say(String error); }   // null: the player said no, or it is done
    /** Hands the file to Android's installer, which asks the player */
    static void install(Activity a, File f, Done d) throws IOException {
        Context c = a.getApplicationContext(); PackageInstaller pi = c.getPackageManager().getPackageInstaller(); for (PackageInstaller.SessionInfo s : pi.getMySessions()) try { pi.abandonSession(s.getSessionId()); } catch (RuntimeException e) { /* already gone */ }
        PackageInstaller.SessionParams p = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL); p.setAppPackageName(c.getPackageName()); p.setSize(f.length()); int id = pi.createSession(p); String done = c.getPackageName() + ".UPDATE" + id;
        BroadcastReceiver r = new BroadcastReceiver() { @Override public void onReceive(Context x, Intent i) {
            int st = i.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE); String m = i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE);
            if (st == PackageInstaller.STATUS_PENDING_USER_ACTION) { Intent ask = i.getParcelableExtra(Intent.EXTRA_INTENT); try { a.startActivity(ask); } catch (RuntimeException e) { d.say("Android's installer did not open: " + e.getMessage()); } return; }
            c.unregisterReceiver(this); d.say(st == PackageInstaller.STATUS_SUCCESS || st == PackageInstaller.STATUS_FAILURE_ABORTED ? null : st == PackageInstaller.STATUS_FAILURE_STORAGE ? "There is not enough free space to install the update." : "Android did not install the update" + (m == null ? "." : ": " + m));
        } };
        IntentFilter w = new IntentFilter(done); if (android.os.Build.VERSION.SDK_INT >= 33) c.registerReceiver(r, w, Context.RECEIVER_NOT_EXPORTED); else c.registerReceiver(r, w);
        try (PackageInstaller.Session s = pi.openSession(id)) {
            try (InputStream i = new FileInputStream(f); OutputStream o = s.openWrite("p3r.apk", 0, f.length())) { byte[] b = new byte[65536]; for (int n; (n = i.read(b)) > 0; ) o.write(b, 0, n); s.fsync(o); }
            s.commit(PendingIntent.getBroadcast(c, id, new Intent(done).setPackage(c.getPackageName()), PendingIntent.FLAG_UPDATE_CURRENT | (android.os.Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0)).getIntentSender());
        } catch (IOException | RuntimeException e) { c.unregisterReceiver(r); throw e; }
    }

    /** Just enough of JSON for the list: maps, lists, strings, doubles, booleans and null (Android's own reader does not run on a PC) */
    static final class Json {
        private final String s; private int o, deep; Json(String t) { s = t; }
        Object all() throws IOException { Object v = value(); gap(); if (o != s.length()) throw bad(); return v; }
        private IOException bad() { return new IOException("the list of releases is damaged at " + o); }
        private void gap() { while (o < s.length() && s.charAt(o) <= ' ') o++; }
        private char at() throws IOException { gap(); if (o >= s.length()) throw bad(); return s.charAt(o); }
        private boolean word(String w) { if (!s.startsWith(w, o)) return false; o += w.length(); return true; }
        private Object value() throws IOException {
            char c = at(); if (++deep > 40) throw bad();
            try {
                if (c == '{') { o++; Map<String, Object> m = new LinkedHashMap<>(); if (at() == '}') { o++; return m; } while (true) { if (at() != '"') throw bad(); String k = text(); if (at() != ':') throw bad(); o++; m.put(k, value()); c = at(); o++; if (c == '}') return m; if (c != ',') throw bad(); } }
                if (c == '[') { o++; List<Object> l = new ArrayList<>(); if (at() == ']') { o++; return l; } while (true) { l.add(value()); c = at(); o++; if (c == ']') return l; if (c != ',') throw bad(); } }
                if (c == '"') return text(); if (word("true")) return Boolean.TRUE; if (word("false")) return Boolean.FALSE; if (word("null")) return null;
                int b = o; while (o < s.length() && "+-0123456789.eE".indexOf(s.charAt(o)) >= 0) o++; try { return Double.valueOf(s.substring(b, o)); } catch (NumberFormatException e) { throw bad(); }
            } finally { deep--; }
        }
        private String text() throws IOException {
            StringBuilder t = new StringBuilder(); for (o++; o < s.length(); o++) { char c = s.charAt(o); if (c == '"') { o++; return t.toString(); } if (c != '\\') { t.append(c); continue; }
                if (++o >= s.length()) break; c = s.charAt(o); int k = "bfnrt".indexOf(c); if (k >= 0) t.append("\b\f\n\r\t".charAt(k)); else if (c != 'u') t.append(c); else { if (o + 5 > s.length()) break; try { t.append((char) Integer.parseInt(s.substring(o + 1, o + 5), 16)); } catch (NumberFormatException e) { throw bad(); } o += 4; } }
            throw bad();
        }
    }
}
