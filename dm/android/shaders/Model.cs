// The Personas in 3D: companion/models.py in C#, which explains the format and the layouts.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;

static class Model
{
    struct M4 { public double a, b, c, d, e, f, g, h, i, j, k, l; }   // three rows of four; the fourth is 0 0 0 1
    static M4 Mul(in M4 x, in M4 y) => new()
    {
        a = x.a * y.a + x.b * y.e + x.c * y.i, b = x.a * y.b + x.b * y.f + x.c * y.j, c = x.a * y.c + x.b * y.g + x.c * y.k, d = x.a * y.d + x.b * y.h + x.c * y.l + x.d,
        e = x.e * y.a + x.f * y.e + x.g * y.i, f = x.e * y.b + x.f * y.f + x.g * y.j, g = x.e * y.c + x.f * y.g + x.g * y.k, h = x.e * y.d + x.f * y.h + x.g * y.l + x.h,
        i = x.i * y.a + x.j * y.e + x.k * y.i, j = x.i * y.b + x.j * y.f + x.k * y.j, k = x.i * y.c + x.j * y.g + x.k * y.k, l = x.i * y.d + x.j * y.h + x.k * y.l + x.l,
    };
    static M4 Inverse(in M4 m)
    {
        double A = m.f * m.k - m.g * m.j, B = m.g * m.i - m.e * m.k, C = m.e * m.j - m.f * m.i, t = 1 / (m.a * A + m.b * B + m.c * C);
        var r = new M4 { a = A * t, b = (m.c * m.j - m.b * m.k) * t, c = (m.b * m.g - m.c * m.f) * t, e = B * t, f = (m.a * m.k - m.c * m.i) * t, g = (m.c * m.e - m.a * m.g) * t, i = C * t, j = (m.b * m.i - m.a * m.j) * t, k = (m.a * m.f - m.b * m.e) * t };
        r.d = -(r.a * m.d + r.b * m.h + r.c * m.l); r.h = -(r.e * m.d + r.f * m.h + r.g * m.l); r.l = -(r.i * m.d + r.j * m.h + r.k * m.l); return r;
    }
    static M4 Local(double[] q, double[] t, double[] s)
    {
        double x = q[0], y = q[1], z = q[2], w = q[3];
        return new M4
        {
            a = (1 - 2 * (y * y + z * z)) * s[0], b = 2 * (x * y - z * w) * s[1], c = 2 * (x * z + y * w) * s[2], d = t[0],
            e = 2 * (x * y + z * w) * s[0], f = (1 - 2 * (x * x + z * z)) * s[1], g = 2 * (y * z - x * w) * s[2], h = t[1],
            i = 2 * (x * z - y * w) * s[0], j = 2 * (y * z + x * w) * s[1], k = (1 - 2 * (x * x + y * y)) * s[2], l = t[2],
        };
    }
    sealed record Track(double[] T, double[][] V);
    static Exception Bad(string s) => new InvalidDataException(s);

    static (List<(string name, int parent)>, List<double[]>) Skeleton(Package p)
    {
        var a = new List<(string, int)>(); for (int n = p.I32(); n > 0; n--) { string s = p.Name(); a.Add((s, p.I32())); }
        var b = new List<double[]>(); for (int n = p.I32(); n > 0; n--) { var v = new double[10]; for (int i = 0; i < 10; i++) v[i] = p.F32(); b.Add(v); }
        for (int n = p.I32(); n > 0; n--) { p.Name(); p.I32(); }
        return (a, b);
    }
    static byte[] Bulk(Package p, out int e) { e = p.I32(); int n = p.I32() * e; p.O += n; return p.B[(p.O - n)..p.O]; }
    static ushort[] Shorts(Package p) { int n = p.I32(); p.O += 2 * n; return MemoryMarshal.Cast<byte, ushort>(p.B.AsSpan(p.O - 2 * n, 2 * n)).ToArray(); }

    static Track Read(ReadOnlySpan<byte> d, ref int o, int frames, bool turn)
    {
        uint h = (uint)Store.U32(d, o); int n = (int)(h & 0xffffff), fl = (int)(h >> 24 & 15), kf = (int)(h >> 28), mask = (fl & 7) != 0 ? fl & 7 : 7; o += 4; var on = Enumerable.Range(0, 3).Where(i => (mask >> i & 1) != 0).ToArray(); var v = new double[n][]; for (int i = 0; i < n; i++) v[i] = new double[3];
        if (kf == 1) { for (int i = 0; i < n; i++) foreach (int j in on) { v[i][j] = BitConverter.ToSingle(d[o..]); o += 4; } }
        else if (kf == 2) { for (int i = 0; i < n; i++) foreach (int j in on) { double q = d[o] | d[o + 1] << 8; v[i][j] = turn ? (q - 32767) / 32767 : q - 255; o += 2; } }
        else if (kf == 3)
        {
            var lo = new double[3]; var ext = new double[3]; foreach (int j in on) { lo[j] = BitConverter.ToSingle(d[o..]); ext[j] = BitConverter.ToSingle(d[(o + 4)..]); o += 8; }
            for (int i = 0; i < n; i++, o += 4)
            {
                uint u = (uint)Store.U32(d, o); foreach (int j in on) { int part = turn ? j : 2 - j; double c = part == 0 ? u >> 21 : part == 1 ? u >> 10 & 2047 : u & 1023, mid = part == 2 ? 511 : 1023; v[i][j] = (c - mid) / mid * ext[j] + lo[j]; }
            }
        }
        else if (kf != 6) throw Bad($"key format {kf}");
        var t = new double[Math.Max(1, n)]; if (n > 1) for (int i = 0; i < n; i++) t[i] = i == n - 1 ? frames - 1 : i * ((frames - 1) / (double)(n - 1));
        if ((fl & 8) != 0) { o = o + 3 & ~3; t = new double[n]; for (int i = 0; i < n; i++) if (frames <= 256) t[i] = d[o++]; else { t[i] = d[o] | d[o + 1] << 8; o += 2; } }
        o = o + 3 & ~3; return new Track(t, v);
    }
    static double[] At(Track k, int f, bool turn)
    {
        double[] V(int n) { var v = k.V[n]; return turn ? new[] { v[0], v[1], v[2], Math.Sqrt(Math.Max(0, 1 - (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]))) } : v; }
        if (k.T.Length == 1) return V(0);
        int i = 0; while (i < k.T.Length && k.T[i] <= f) i++; i = Math.Clamp(i - 1, 0, k.T.Length - 2); double a = Math.Clamp((f - k.T[i]) / (k.T[i + 1] - k.T[i]), 0, 1); double[] x = V(i), y = V(i + 1), r = new double[x.Length]; double sign = 1;
        if (turn) { double dot = 0; for (int c = 0; c < 4; c++) dot += x[c] * y[c]; if (dot < 0) sign = -1; }
        for (int c = 0; c < r.Length; c++) r[c] = x[c] + (sign * y[c] - x[c]) * a;
        if (turn) { double l = Math.Sqrt(r.Sum(c => c * c)); for (int c = 0; c < 4; c++) r[c] /= l; }
        return r;
    }
    static int Kind(string m) => m.Contains("SiMe") ? 1 : m.Contains("SiBaAd") ? 2 : m.Contains("SiGl") ? 3 : 0;

    public static byte[] Bake(Package p, Package skel, Package idle, out List<string> mats)
    {
        // the mesh
        p.O = p.Exports[^1]; p.Props(true); p.O += 34; mats = new(); for (int n = p.I32(); n > 0; n--) { p.O += 4; mats.Add(p.Name()); p.O += 4 + 24; }
        var (info, pose) = Skeleton(p); int cooked = p.I32(); p.I32(); p.O += 2; int outside = p.I32(), inline = p.I32(); Shorts(p); if (cooked != 1 || outside != 0 || inline == 0) throw Bad("an unknown mesh layout");
        var secs = new List<(int mat, int first, int tris, int at, int n, ushort[] bones)>();
        for (int s = p.I32(); s > 0; s--)
        {
            p.O += 2; int mat = p.U16(), first = p.I32(), tris = p.I32(); p.O += 9; int at = p.I32(), cloth = p.I32(); var bones = Shorts(p); int n = p.I32(); p.I32(); p.O += 22; int k = p.I32(); p.O += 4 * k; k = p.I32(); p.O += 8 * k; int off = p.I32();
            if (cloth != 0) throw Bad("cloth"); if (off == 0) secs.Add((mat, first, tris, at, n, bones));
        }
        Shorts(p); p.O += 7; var ib = Bulk(p, out int isz); var idx = new int[ib.Length / isz]; for (int i = 0; i < idx.Length; i++) idx[i] = isz == 2 ? ib[2 * i] | ib[2 * i + 1] << 8 : Store.U32(ib, 4 * i);
        p.O += 8; var pos = MemoryMarshal.Cast<byte, float>(Bulk(p, out _)).ToArray(); int count = pos.Length / 3; p.O += 2; int ntc = p.I32(), nv = p.I32(), full = p.I32(), hi = p.I32(); var tan = Bulk(p, out _); var uvb = Bulk(p, out _);
        p.O += 2; int vari = p.I32(), inf = p.I32(); p.O += 8; int wide = p.I32(); var wb = Bulk(p, out _);
        if (hi != 0 || vari != 0 || wide != 0 || nv != count || wb.Length != 2 * inf * nv) throw Bad("an unknown vertex layout"); int tst = tan.Length / nv, ust = (full != 0 ? 8 : 4) * ntc;
        skel.O = skel.Exports[^1]; skel.Props(true); skel.O += 4; var (sinfo, _) = Skeleton(skel); var where = new Dictionary<string, int>(); for (int i = 0; i < info.Count; i++) where[info[i].name] = i;

        // the animation
        double sec = (double)idle.Asset()["SequenceLength"]; idle.O += 30; var tb = new int[idle.I32()]; for (int i = 0; i < tb.Length; i++) tb[i] = idle.I32(); for (int n = idle.I32(); n > 0; n--) idle.Name(); int nb = idle.I32(); if (idle.I32() != 0) throw Bad("an unknown animation layout");
        var d = idle.B.AsSpan(idle.O, nb); idle.O += nb; string codec = idle.Str(); idle.Str(); int more = idle.I32(); idle.O += more; int nf = idle.I32(), fmt = idle.I32(), size = idle.I32(), nt = idle.I32(), ns = idle.I32(), strip = idle.I32(), start = 4 * (nt + ns);
        if (fmt != 0x06060602 || !codec.Contains("PerTrack")) throw Bad("codec " + codec);
        var rest = pose.Select(r => new[] { r[..4], r[4..7], r[7..] }).ToArray(); M4[] Rest() => rest.Select(r => Local(r[0], r[1], r[2])).ToArray(); var loc = new M4[nf][]; for (int f = 0; f < nf; f++) loc[f] = Rest(); var ends = new List<(int, int)>();
        for (int i = 0; i < tb.Length; i++)
        {
            var tr = new Track[3]; for (int k = 0; k < 3; k++) { int o = k < 2 ? Store.U32(d, 4 * (2 * i + k)) : ns != 0 ? Store.U32(d, 4 * (nt + i * strip)) : -1; if (o < 0) continue; int e = start + o; tr[k] = Read(d, ref e, nf, k == 1); ends.Add((o, e - start)); }
            if (!where.TryGetValue(sinfo[tb[i]].name, out int b)) continue;
            for (int f = 0; f < nf; f++) loc[f][b] = Local(tr[1] != null ? At(tr[1], f, true) : rest[b][0], tr[0] != null ? At(tr[0], f, false) : rest[b][1], tr[2] != null ? At(tr[2], f, false) : rest[b][2]);
        }
        ends.Sort(); for (int i = 1; i < ends.Count; i++) if (ends[i - 1].Item2 != ends[i].Item1) throw Bad("the tracks do not fill the data"); if (ends[^1].Item2 != size) throw Bad("the tracks do not fill the data");
        M4[] Chain(M4[] l) { var g = new M4[l.Length]; for (int i = 0; i < l.Length; i++) g[i] = info[i].parent < 0 ? l[i] : Mul(g[info[i].parent], l[i]); return g; }
        var inv = Chain(Rest()).Select(m => Inverse(m)).ToArray(); for (int f = 0; f < nf; f++) { var g = Chain(loc[f]); for (int i = 0; i < g.Length; i++) g[i] = Mul(g[i], inv[i]); loc[f] = g; }

        // each vertex's bones: the four heaviest, numbered among those in use
        var bone = new int[4 * count]; var bw = new int[4 * count]; var weight = new double[4 * count]; var use = new SortedSet<int>();
        foreach (var s in secs) for (int v = s.at; v < s.at + s.n; v++)
        {
            int w0 = 2 * inf * v; var ord = Enumerable.Range(0, inf); if (inf > 4) ord = ord.OrderByDescending(i => wb[w0 + inf + i]); int k = 4 * v; foreach (int i in ord.Take(4)) { bone[k] = s.bones[Math.Min(wb[w0 + i], s.bones.Length - 1)]; bw[k++] = wb[w0 + inf + i]; }
        }
        for (int v = 0; v < count; v++) { int sum = Math.Max(1, bw[4 * v] + bw[4 * v + 1] + bw[4 * v + 2] + bw[4 * v + 3]); for (int i = 4 * v; i < 4 * v + 4; i++) { weight[i] = bw[i] / (double)sum; if (bw[i] > 0) use.Add(bone[i]); } }
        var used = use.ToArray(); if (used.Length > 255) throw Bad($"{used.Length} bones"); var place = new int[info.Count]; for (int i = 0; i < used.Length; i++) place[used[i]] = i; for (int i = 0; i < bone.Length; i++) bone[i] = bw[i] > 0 ? place[bone[i]] : 0;
        var mx = loc.Select(g => used.Select(b => g[b]).ToArray()).ToArray();

        // where it moves, without a second form that waits far below the floor
        var drawn = new bool[count]; foreach (var s in secs) for (int i = s.first; i < s.first + 3 * s.tris; i++) drawn[idx[i]] = true;
        var top = new double[count]; Array.Fill(top, double.MinValue); var lo = new double[3 * count]; var up = new double[3 * count]; Array.Fill(lo, double.MaxValue); Array.Fill(up, double.MinValue);
        for (int f = 0; f < nf; f += 6) for (int v = 0; v < count; v++)
        {
            double x = 0, y = 0, z = 0, a = pos[3 * v], b = pos[3 * v + 1], c = pos[3 * v + 2];
            for (int i = 4 * v; i < 4 * v + 4; i++) { double w = weight[i]; if (w == 0) continue; ref M4 t = ref mx[f][bone[i]]; x += w * (t.a * a + t.b * b + t.c * c + t.d); y += w * (t.e * a + t.f * b + t.g * c + t.h); z += w * (t.i * a + t.j * b + t.k * c + t.l); }
            top[v] = Math.Max(top[v], z); int q = 3 * v; lo[q] = Math.Min(lo[q], x); lo[q + 1] = Math.Min(lo[q + 1], y); lo[q + 2] = Math.Min(lo[q + 2], z); up[q] = Math.Max(up[q], x); up[q + 1] = Math.Max(up[q + 1], y); up[q + 2] = Math.Max(up[q + 2], z);
        }
        double[] low = { double.MaxValue, double.MaxValue, double.MaxValue }, high = { double.MinValue, double.MinValue, double.MinValue }; for (int v = 0; v < count; v++) if (drawn[v] && top[v] > -400) for (int c = 0; c < 3; c++) { low[c] = Math.Min(low[c], lo[3 * v + c]); high[c] = Math.Max(high[c], up[3 * v + c]); }
        var names = mats; var parts = secs.Select(s =>
        {
            var l = new List<int>(); for (int i = s.first; i < s.first + 3 * s.tris; i += 3) if (top[idx[i]] > -400 || top[idx[i + 1]] > -400 || top[idx[i + 2]] > -400) { l.Add(idx[i]); l.Add(idx[i + 1]); l.Add(idx[i + 2]); }
            return (kind: Kind(names[s.mat]), s.mat, l);
        }).OrderBy(x => x.kind).ToArray();
        double move = 1e-6, turn = 1e-6; foreach (var g in mx) foreach (var t in g) { foreach (double x in new[] { t.d, t.h, t.l }) move = Math.Max(move, Math.Abs(x)); foreach (double x in new[] { t.a, t.b, t.c, t.e, t.f, t.g, t.i, t.j, t.k }) turn = Math.Max(turn, Math.Abs(x)); }

        var o2 = new MemoryStream(); var o3 = new BinaryWriter(o2); o3.Write("P3M1"u8); foreach (int x in new[] { count, parts.Sum(x => x.l.Count), parts.Length, used.Length, nf }) o3.Write(x);
        o3.Write((float)sec); foreach (double x in low.Concat(high)) o3.Write((float)x); o3.Write((float)move); o3.Write((float)turn);
        int from = 0; foreach (var (k, mat, l) in parts) { o3.Write(from); o3.Write(l.Count); o3.Write(k); o3.Write(mat); from += l.Count; }
        for (int v = 0; v < count; v++)
        {
            for (int c = 0; c < 3; c++) o3.Write(pos[3 * v + c]); o3.Write(tan.AsSpan(v * tst + 4, 3)); o3.Write((byte)0);
            for (int c = 0; c < 2; c++) o3.Write(full != 0 ? BitConverter.ToSingle(uvb, v * ust + 4 * c) : (float)BitConverter.ToHalf(uvb, v * ust + 2 * c));
            var w = new int[4]; int best = 0, sum = 0; for (int i = 0; i < 4; i++) { o3.Write((byte)bone[4 * v + i]); w[i] = (int)Math.Round(weight[4 * v + i] * 255); sum += w[i]; if (w[i] > w[best]) best = i; }
            w[best] += 255 - sum; foreach (int x in w) o3.Write((byte)x);
        }
        foreach (var x in parts) foreach (int i in x.l) o3.Write((ushort)i);
        void Q(double x, double s) => o3.Write((short)Math.Round(x / s * 32767));
        foreach (var g in mx) foreach (var t in g) { Q(t.a, turn); Q(t.b, turn); Q(t.c, turn); Q(t.d, move); Q(t.e, turn); Q(t.f, turn); Q(t.g, turn); Q(t.h, move); Q(t.i, turn); Q(t.j, turn); Q(t.k, turn); Q(t.l, move); }
        return o2.ToArray();
    }
}
