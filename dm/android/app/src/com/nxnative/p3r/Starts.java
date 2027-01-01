package com.nxnative.p3r;

import android.content.Context;
import android.content.SharedPreferences;
import java.io.File;

/** What is looked at before the game starts: its unpacked data, and starts that crash while the shaders are being prepared, which would otherwise crash again every time: a damaged file of prepared shaders, or a driver that does not survive one of them. */
final class Starts {
    static final int CLEAR = 1, LEAVE = 3;
    /** How many starts in a row crashed there. marked: the last one never got through it; crashed: it did not end by being closed. After LEAVE of them nothing is prepared, so nothing is marked: the number stays. */
    static int next(int was, boolean marked, boolean crashed) { return marked ? crashed ? was + 1 : was : was >= LEAVE ? was : 0; }
    /** In the game's process, before it starts: may the shaders be prepared? what: the driver and the app's version; another one is tried afresh. */
    static boolean prepare(Context c, File gpu, String what) {
        SharedPreferences p = c.getSharedPreferences("starts", 0); File mark = new File(gpu, "pipes.bin.start"); int n = what.equals(p.getString("what", "")) ? next(p.getInt("n", 0), mark.isFile(), Report.crashed(c)) : 0;
        p.edit().putString("what", what).putInt("n", n).commit(); if (n == 0) { mark.delete(); return true; }
        if (mark.delete() && n >= CLEAR) for (String f : new String[]{"pipes.bin", "pipes.bin.seen", "pipes.bin.seen.cs"}) new File(gpu, f).delete();   // made again by the game
        android.util.Log.w("p3r", "crashed while preparing the shaders, times in a row: " + n); return n < LEAVE;
    }
    /** The unpacked game, whole: its first bytes say how long it must be (romfs_image.h). One cut short on its way from a PC ended the game at its start. */
    static boolean image(File f) {
        if (!f.isFile()) return false;
        try (java.io.DataInputStream in = new java.io.DataInputStream(new java.io.FileInputStream(f))) {
            byte[] b = new byte[32]; in.readFully(b); java.nio.ByteBuffer h = java.nio.ByteBuffer.wrap(b).order(java.nio.ByteOrder.LITTLE_ENDIAN); if ((h.getInt(0) & 0xffffff) == 0x50554e) return true;   // a .nup of that name
            return new String(b, 0, 8, java.nio.charset.StandardCharsets.US_ASCII).equals("DMROMFS1") && h.getLong(8) >= 32 && h.getLong(16) > 0 && h.getLong(8) + h.getLong(16) == f.length();
        } catch (Exception e) { return false; }
    }
}
