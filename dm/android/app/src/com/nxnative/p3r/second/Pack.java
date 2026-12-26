package com.nxnative.p3r.second;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/** companion.pack, made by dm/android/companion/extract.py from the player's own copy. */
public final class Pack {
    private final ZipFile z;
    public final HashMap<Integer, String[]> persona, skill, item, player, link, growth, model, enemy;
    public final HashMap<String, float[]> layout = new HashMap<>(), cursor = new HashMap<>();
    /** A place with a drawn map of its own (picture map/F&lt;its number&gt;), in the game's units: the picture's middle, what is drawn on it, and the icons that always stand there {sprite, x, y, yaw}. */
    public static final class Place { public float x, y, x0, y0, x1, y1; public final java.util.ArrayList<int[]> mark = new java.util.ArrayList<>(); }
    public final HashMap<String, Place> place = new HashMap<>();   // empty in a pack made before 21 December
    private final HashMap<String, Water> water = new HashMap<>();
    /** A menu's water light: 30 frames of triangles, the origin in the middle of a 1920x1080 screen. */
    public static final class Water { public final float[][] xy = new float[30][]; public final short[][] index = new short[30][]; }

    public Pack(String path) throws IOException {
        z = new ZipFile(path); persona = ints("persona"); skill = ints("skill"); item = ints("item"); player = ints("player"); link = ints("link"); growth = ints("growth"); model = ints("model"); enemy = ints("enemy");
        floats("layout", layout); floats("cursor", cursor);
        for (String l : lines("place")) {
            String[] c = l.split("\t"); if (c.length < 7) continue;
            Place p = new Place(); float k = 1 / .065f; p.x = Float.parseFloat(c[1]); p.y = Float.parseFloat(c[2]); p.x0 = p.x + k * Float.parseFloat(c[3]); p.y0 = p.y + k * Float.parseFloat(c[4]); p.x1 = p.x + k * Float.parseFloat(c[5]); p.y1 = p.y + k * Float.parseFloat(c[6]);
            for (int i = 7; i < c.length; i++) { String[] m = c[i].split(":"); int n = Integer.parseInt(m[0]); if (n != 11 && n != 12) p.mark.add(new int[]{n, Math.round(p.x + k * Integer.parseInt(m[1])), Math.round(p.y + k * Integer.parseInt(m[2])), Integer.parseInt(m[3])}); }   // not the words UP and DOWN: the stairs have their arrow
            place.put(c[0], p);
        }
    }
    public synchronized byte[] read(String name) {
        ZipEntry e = z.getEntry(name); if (e == null) return null;
        try (InputStream i = z.getInputStream(e)) {
            ByteArrayOutputStream o = new ByteArrayOutputStream((int) Math.max(64, e.getSize())); byte[] b = new byte[65536]; int n;
            while ((n = i.read(b)) > 0) o.write(b, 0, n);
            return o.toByteArray();
        } catch (IOException x) { return null; }
    }
    private String[] lines(String t) { byte[] b = read("tab/" + t + ".tsv"); return b == null ? new String[0] : new String(b, StandardCharsets.UTF_8).split("\n"); }
    private HashMap<Integer, String[]> ints(String t) {
        HashMap<Integer, String[]> m = new HashMap<>();
        for (String l : lines(t)) { String[] c = l.split("\t", -1); if (c.length > 1) m.put(Integer.parseInt(c[0]), c); }
        return m;
    }
    private void floats(String t, HashMap<String, float[]> m) {
        for (String l : lines(t)) { String[] c = l.split("\t"); float[] v = new float[c.length - 1]; for (int i = 0; i < v.length; i++) v[i] = Float.parseFloat(c[i + 1]); m.put(c[0], v); }
    }
    public synchronized Water water(String name) {
        Water w = water.get(name); if (w != null) return w;
        byte[] b = read("uim/" + name + ".bin"); w = new Water(); water.put(name, w); if (b == null) return w;
        ByteBuffer d = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN);
        for (int k = 0; k < 30 && d.remaining() >= 4; k++) {
            int n = d.getShort() & 0xffff, m = d.getShort() & 0xffff; float[] v = new float[2 * n]; short[] i = new short[m];
            for (int j = 0; j < v.length; j++) v[j] = d.getShort() / 2f;
            for (int j = 0; j < m; j++) i[j] = d.getShort();
            w.xy[k] = v; w.index[k] = i;
        }
        return w;
    }
}
