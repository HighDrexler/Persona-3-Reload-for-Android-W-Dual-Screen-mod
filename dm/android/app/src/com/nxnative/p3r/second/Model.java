package com.nxnative.p3r.second;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/** One Persona of companion.pack in 3D (companion/models.py writes the format): its mesh, and the idle animation as a matrix for every bone and frame. Drawn by Stage.java on the device and Preview.java on the PC. */
public final class Model {
    public static final int VERTEX = 32;   // bytes: f32 position[3], i8 normal[4], f32 uv[2], u8 bone[4], u8 weight[4]
    public static final int SOLID = 0, METAL = 1, LIGHT = 2, GLASS = 3;
    public final String code; public final int vertices, indices, bones, frames; public final float seconds;
    public final float[] lo = new float[3], hi = new float[3];        // over the whole animation
    public final int[][] part; public final ByteBuffer vertex, index;  // part: first index, count, kind, material
    private final ByteBuffer pose; private final float move, turn;

    public static Model load(Pack p, String code) { byte[] b = p.read("model/" + code + ".bin"); return b == null ? null : new Model(code, b); }
    private Model(String c, byte[] d) {
        ByteBuffer b = ByteBuffer.wrap(d).order(ByteOrder.LITTLE_ENDIAN); if (b.getInt() != 0x314d3350) throw new IllegalArgumentException(c + ": not a model");
        code = c; vertices = b.getInt(); indices = b.getInt(); part = new int[b.getInt()][4]; bones = b.getInt(); frames = b.getInt(); seconds = b.getFloat();
        for (int i = 0; i < 3; i++) lo[i] = b.getFloat();
        for (int i = 0; i < 3; i++) hi[i] = b.getFloat();
        move = b.getFloat() / 32767; turn = b.getFloat() / 32767; for (int[] q : part) for (int i = 0; i < 4; i++) q[i] = b.getInt();
        vertex = cut(b, vertices * VERTEX); index = cut(b, indices * 2); pose = cut(b, frames * bones * 24);
    }
    private static ByteBuffer cut(ByteBuffer b, int n) { ByteBuffer o = ByteBuffer.allocateDirect(n).order(ByteOrder.LITTLE_ENDIAN), s = b.duplicate(); s.limit(b.position() + n); o.put(s); o.flip(); b.position(b.position() + n); return o; }
    /** The bones at a time, three rows of four for each: the two frames around it, blended. */
    public void pose(float time, float[] out) {
        float f = frames < 2 ? 0 : time / seconds % 1 * (frames - 1); int a = (int) f, b = Math.min(frames - 1, a + 1), n = bones * 12; f -= a;
        for (int i = 0; i < n; i++) { float k = i % 4 == 3 ? move : turn; out[i] = (pose.getShort((a * n + i) * 2) * (1 - f) + pose.getShort((b * n + i) * 2) * f) * k; }
    }
    /** Model space to the picture, three rows: x right, y up (both -1..1 at the picture's edge) and z towards the eye. The figure stands in the middle, turned by yaw, as large as fits when it faces front. */
    public float[] view(float yaw, float aspect) {
        float cx = (lo[0] + hi[0]) / 2, cy = (lo[1] + hi[1]) / 2, cz = (lo[2] + hi[2]) / 2, k = .94f * Math.min(2 * aspect / (hi[0] - lo[0]), 2 / (hi[2] - lo[2])), c = (float) Math.cos(yaw), s = (float) Math.sin(yaw);
        return new float[]{c * k / aspect, -s * k / aspect, 0, (-c * cx + s * cy) * k / aspect, 0, 0, k, -cz * k, s * k, c * k, 0, (-s * cx - c * cy) * k};
    }
}
