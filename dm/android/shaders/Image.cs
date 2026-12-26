// Pictures for Art.cs: RGBA, 8 bits. What extract.py does with Pillow.
using System;
using System.Buffers.Binary;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;

sealed unsafe class Picture
{
    [DllImport("p3rimage")] static extern void p3rimage_blocks(int kind, byte* src, int w, int h, byte* dst);
    [DllImport("p3rimage")] static extern int p3rimage_jpeg(byte* rgba, int w, int h, int quality, byte* dst, int cap);
    public readonly int W, H; public readonly byte[] D;
    public Picture(int w, int h, byte[] d = null) { W = w; H = h; D = d ?? new byte[4 * w * h]; }

    public static Picture Blocks(int kind, ReadOnlySpan<byte> src, int w, int h)
    {
        if (src.Length < (w + 3) / 4 * ((h + 3) / 4) * (kind is 1 or 4 ? 8 : 16)) throw new InvalidDataException("a texture ends early");
        var p = new Picture(w, h); fixed (byte* s = src, d = p.D) p3rimage_blocks(kind, s, w, h, d); return p;
    }
    public Picture Crop(int x0, int y0, int x1, int y1)   // outside the picture: transparent
    {
        var p = new Picture(Math.Max(0, x1 - x0), Math.Max(0, y1 - y0)); int a = Math.Max(0, x0), b = Math.Min(W, x1); if (b > a) for (int y = Math.Max(0, y0); y < Math.Min(H, y1); y++) Array.Copy(D, 4 * (y * W + a), p.D, 4 * ((y - y0) * p.W + a - x0), 4 * (b - a)); return p;
    }
    public Picture Trim(int over)   // to where alpha is more than over
    {
        int l = W, t = H, r = 0, b = 0; for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (D[4 * (y * W + x) + 3] > over) { l = Math.Min(l, x); r = Math.Max(r, x + 1); t = Math.Min(t, y); b = y + 1; }
        return r == 0 ? this : Crop(l, t, r, b);
    }
    public int Top() { for (int i = 0; i < W * H; i++) if (D[4 * i + 3] != 0) return i / W; return 0; }
    public void Paste(Picture p, int x, int y) { for (int j = Math.Max(0, -y); j < p.H && y + j < H; j++) { int n = Math.Min(p.W, W - x); if (n > 0) Array.Copy(p.D, 4 * j * p.W, D, 4 * ((y + j) * W + x), 4 * n); } }

    /// Pillow's thumbnail: into a square, never larger. cubic: its bicubic filter, else Lanczos
    public Picture Fit(int big, bool cubic)
    {
        if (W <= big && H <= big) return this;
        double aspect = (double)W / H; int w = big, h = big;
        static int Near(double n, Func<int, double> key) { int a = (int)Math.Floor(n), b = (int)Math.Ceiling(n); return Math.Max(key(b) < key(a) ? b : a, 1); }
        if ((double)big / big >= aspect) w = Near(big * aspect, n => Math.Abs(aspect - (double)n / big)); else h = Near(big / aspect, n => n == 0 ? 0 : Math.Abs(aspect - (double)big / n));
        var f = new float[4 * W * H]; for (int i = 0; i < f.Length; i += 4) { float a = D[i + 3] / 255f; f[i] = D[i] * a; f[i + 1] = D[i + 1] * a; f[i + 2] = D[i + 2] * a; f[i + 3] = D[i + 3]; }
        f = Across(f, W, H, w, cubic); f = Across(f, H, w, h, cubic);   // each pass turns the picture on its side
        var o = new Picture(w, h); static byte B(float v) => (byte)Math.Clamp((int)MathF.Round(v), 0, 255);
        for (int i = 0; i < f.Length; i += 4) { float a = f[i + 3] / 255f; o.D[i + 3] = B(f[i + 3]); if (o.D[i + 3] != 0) for (int c = 0; c < 3; c++) o.D[i + c] = B(f[i + c] / a); }
        return o;
    }
    static float[] Across(float[] s, int w, int h, int to, bool cubic)   // w x h -> h x to
    {
        static double Sinc(double x) => x == 0 ? 1 : Math.Sin(Math.PI * x) / (Math.PI * x);
        double Filter(double x) { x = Math.Abs(x); return !cubic ? x < 3 ? Sinc(x) * Sinc(x / 3) : 0 : x < 1 ? (1.5 * x - 2.5) * x * x + 1 : x < 2 ? ((-0.5 * x + 2.5) * x - 4) * x + 2 : 0; }
        double scale = (double)w / to, sup = (cubic ? 2 : 3) * Math.Max(1, scale), inv = 1 / Math.Max(1, scale); var r = new float[4 * h * to];
        for (int i = 0; i < to; i++)
        {
            double c = (i + 0.5) * scale; int a = Math.Max(0, (int)(c - sup + 0.5)), b = Math.Min(w, (int)(c + sup + 0.5)); var k = new float[b - a]; double sum = 0; for (int x = a; x < b; x++) sum += Filter((x - c + 0.5) * inv); for (int x = a; x < b; x++) k[x - a] = (float)(Filter((x - c + 0.5) * inv) / sum);
            for (int y = 0; y < h; y++) { float p0 = 0, p1 = 0, p2 = 0, p3 = 0; int q = 4 * (y * w + a); foreach (float v in k) { p0 += s[q] * v; p1 += s[q + 1] * v; p2 += s[q + 2] * v; p3 += s[q + 3] * v; q += 4; } q = 4 * (i * h + y); r[q] = p0; r[q + 1] = p1; r[q + 2] = p2; r[q + 3] = p3; }
        }
        return r;
    }

    static readonly uint[] Crc = MakeCrc(); static uint[] MakeCrc() { var t = new uint[256]; for (uint i = 0; i < 256; i++) { uint c = i; for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? c >> 1 ^ 0xedb88320 : c >> 1; t[i] = c; } return t; }
    public byte[] Png()
    {
        var raw = new byte[H * (4 * W + 1)]; var row = new byte[5][]; for (int f = 0; f < 5; f++) row[f] = new byte[4 * W];
        for (int y = 0; y < H; y++)
        {
            int at = 4 * W * y, best = 0; long low = long.MaxValue;
            for (int f = 0; f < 5; f++)
            {
                long sum = 0; var o = row[f];
                for (int x = 0; x < 4 * W; x++)
                {
                    int a = x >= 4 ? D[at + x - 4] : 0, b = y > 0 ? D[at + x - 4 * W] : 0, c = x >= 4 && y > 0 ? D[at + x - 4 * W - 4] : 0, p = a + b - c, pa = Math.Abs(p - a), pb = Math.Abs(p - b), pc = Math.Abs(p - c);
                    o[x] = (byte)(D[at + x] - (f == 0 ? 0 : f == 1 ? a : f == 2 ? b : f == 3 ? a + b >> 1 : pa <= pb && pa <= pc ? a : pb <= pc ? b : c)); sum += Math.Abs((int)(sbyte)o[x]);
                }
                if (sum < low) { low = sum; best = f; }
            }
            raw[y * (4 * W + 1)] = (byte)best; row[best].CopyTo(raw, y * (4 * W + 1) + 1);
        }
        var m = new MemoryStream(); m.Write(new byte[] { 0x89, 0x50, 0x4e, 0x47, 13, 10, 26, 10 });
        void Part(string n, byte[] d) { var b = new byte[d.Length + 12]; BinaryPrimitives.WriteInt32BigEndian(b, d.Length); for (int i = 0; i < 4; i++) b[4 + i] = (byte)n[i]; d.CopyTo(b, 8); uint c = ~0u; for (int i = 4; i < b.Length - 4; i++) c = Crc[(c ^ b[i]) & 255] ^ c >> 8; BinaryPrimitives.WriteUInt32BigEndian(b.AsSpan(b.Length - 4), ~c); m.Write(b); }
        var h = new byte[13]; BinaryPrimitives.WriteInt32BigEndian(h, W); BinaryPrimitives.WriteInt32BigEndian(h.AsSpan(4), H); h[8] = 8; h[9] = 6; Part("IHDR", h);
        var z = new MemoryStream(); using (var s = new ZLibStream(z, CompressionLevel.Optimal, true)) s.Write(raw); Part("IDAT", z.ToArray()); Part("IEND", Array.Empty<byte>()); return m.ToArray();
    }
    public byte[] Jpeg(int quality) { var o = new byte[W * H * 4 + 4096]; int n; fixed (byte* s = D, d = o) n = p3rimage_jpeg(s, W, H, quality, d, o.Length); return n > 0 ? o[..n] : throw new InvalidDataException("a picture does not pack"); }
}
