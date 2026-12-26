// vk_shaders.py's packer for the setup on the device: a translated shader to its record in the library nvn_vk.c reads. The reasons for each step are in vk_shaders.py, which stays the reference:
// shaders/check.py compares the two over every shader of the game, so change both or neither.
using Ryujinx.Graphics.Shader;
using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;

struct Ins { public uint Op; public uint[] W; public Ins(uint op, params uint[] w) { Op = op; W = w; } }
sealed class Packed { public byte[] Refl, Code; public int Count; public uint Pool, Attrs, Outs; }

static class Packer
{
    const int UBO = 1, C0 = 2, C1 = 3, C2 = 4, PUSH = 5, SSBO = 6, UBO_PTR = 7, SSBO_UBO = 8, SSBO_PUSH = 9, GMAP = 10, GLOG = 11, TEX = 12, TBUF = 13, IMG = 14, IBUF = 15, SUPPORT = 16, TEXQ = 17, BufSlots = 8;
    static int Dim(int t) => t switch { 3 => 0, 0x103 => 1, 4 => 2, 5 => 3, 0x105 => 4, 2 => 5, 0x203 => 6, 1 => 7, 0x101 => 8, _ => -1 };
    static int PoolImg(int d) => d switch { 0 => 8, 1 => 9, 2 => 10, 5 => 11, _ => -1 };
    static Exception Bad(string s) => new InvalidOperationException(s);
    static int Bank(int n) => n switch { 0 => C0, 1 => C1, 2 => C2, 24 => PUSH, _ => -1 };

    static byte[] Rec(int binding, int kind, int flags = 0, int dim = 0, int ty = 0, int b0 = 0, int b1 = 0, int reg = 0, int o0 = 0, int o1 = 0)
    {
        if ((binding | o0 | o1) >> 16 != 0 || (kind | flags | dim | ty | b0 | b1 | reg) >> 8 != 0) throw Bad("a binding out of range");
        return new byte[] { (byte)binding, (byte)(binding >> 8), (byte)kind, (byte)flags, (byte)dim, (byte)ty, (byte)b0, (byte)b1, (byte)reg, 0, (byte)o0, (byte)(o0 >> 8), (byte)o1, (byte)(o1 >> 8), 0, 0 };
    }

    static void Bindings(ShaderProgramInfo r, string st, List<byte[]> rec, Dictionary<uint, int> pool, Dictionary<uint, int> num)
    {
        void Add(int binding, int kind, int flags = 0, int dim = 0, int ty = 0, int b0 = 0, int b1 = 0, int reg = 0, int o0 = 0, int o1 = 0)
        { if (!num.TryGetValue((uint)binding, out int n)) num[(uint)binding] = n = num.Count; rec.Add(Rec(n, kind, flags, dim, ty, b0, b1, reg, o0, o1)); }
        foreach (var b in r.CBuffers)
            if (Bank(b.Slot) >= 0) Add(b.Binding, Bank(b.Slot)); else if (b.Slot >= 3 && b.Slot <= 16) Add(b.Binding, UBO, reg: b.Slot - 3); else throw Bad($"constant bank {b.Slot}");
        int ssbo = st switch { "vs" => 0x110, "gs" => 0x410, "ps" => 0x510, _ => 0x310 };
        foreach (var b in r.SBuffers)
        {
            int bank = b.SbCbSlot, off = b.SbCbOffset * 4, w = (int)b.Flags & 1;
            if (bank == 0xff) Add(b.Binding, b.SbCbOffset != 0 ? GLOG : GMAP, w);
            else if (bank == 0 && ssbo <= off && off < ssbo + 256 && (off & 15) == 0) Add(b.Binding, SSBO, w, reg: (off - ssbo) / 16);
            else if (bank == 0 && st == "cs" && 0x210 <= off && off < 0x310 && (off & 15) == 0) Add(b.Binding, UBO_PTR, w, reg: (off - 0x210) / 16);
            else if (bank == 24) Add(b.Binding, SSBO_PUSH, w, o0: off);
            else if (bank >= 3 && bank <= 16) Add(b.Binding, SSBO_UBO, w, reg: bank - 3, o0: off);
            else throw Bad($"storage buffer address at c[{bank}] {off:x}");
        }
        for (int k = 0; k < 2; k++) foreach (var t in k == 0 ? r.Textures : r.Images)
        {
            bool img = k == 1; int h = t.HandleIndex, cb = t.CbufSlot, ty = (int)t.Type;
            if (ty == 0 && t.ArrayLength == 1) throw Bad("a sampler of its own");
            int dim = ty != 0 ? Dim(ty & 0x3ff) : -1; if (ty != 0 && dim < 0) throw Bad($"texture type {ty:x}");
            if (t.ArrayLength > 1)
            {
                if (h >> 28 != 4 || img && PoolImg(dim) < 0) throw Bad($"handle array {h:x} of {t.ArrayLength}");
                pool[(uint)t.Binding] = ty == 0 ? 7 : img ? PoolImg(dim) : dim; continue;
            }
            int b0 = cb >= 0 ? cb & 0xffff : 2, b1 = cb >= 0 && cb >> 16 != 0 ? (cb >> 16) - 1 : b0, ht = h >> 28; if (ht > 3) throw Bad($"handle type {ht}");
            Add(t.Binding, dim == 5 ? img ? IBUF : TBUF : img ? IMG : TEX, (img ? (int)t.Flags & 1 : 0) | ((ty & 0x400) != 0 ? 2 : 0), dim, ht, b0, b1, 0, (h & 0x3fff) * 4, (h >> 14 & 0x3fff) * (ht == 3 ? 1 : 4));
        }
        if (num.Count != rec.Count) throw Bad("two resources on one binding");
    }

    static uint[] EntryPoint(uint[] w, HashSet<uint> gone) { int k = 2; while (w[k] >> 24 != 0) k++; return w.Take(k + 1).Concat(w.Skip(k + 1).Where(x => !gone.Contains(x))).ToArray(); }

    static void PerVertex(List<Ins> ins, uint[] head)
    {
        var member = new Dictionary<(uint, uint), uint>(); var con = new Dictionary<uint, uint>(); var ptr = new Dictionary<uint, (uint t, int k)>(); var of = new Dictionary<uint, uint>();
        foreach (var i in ins) if (i.Op == 72 && i.W[2] == 11) member[(i.W[0], i.W[1])] = i.W[3]; else if (i.Op == 43) con[i.W[1]] = i.W[2];
        var blocks = new SortedSet<uint>(member.Where(m => m.Value == 0).Select(m => m.Key.Item1));
        foreach (var i in ins)
            if (i.Op == 28 && blocks.Contains(i.W[1])) of[i.W[0]] = i.W[1];
            else if (i.Op == 32 && (blocks.Contains(i.W[2]) || of.ContainsKey(i.W[2]))) ptr[i.W[0]] = of.TryGetValue(i.W[2], out uint s) ? (s, 1) : (i.W[2], 0);
        var var = new Dictionary<uint, (uint t, int k)>(); foreach (var i in ins) if (i.Op == 59 && ptr.TryGetValue(i.W[0], out var p)) var[i.W[1]] = p;
        var most = blocks.ToDictionary(t => t, t => new Dictionary<uint, uint>()); var keep = new HashSet<uint>();
        foreach (var i in ins)
        {
            var w = i.W;
            if (i.Op is 65 or 66 && var.TryGetValue(w[2], out var v))
            {
                int n = w.Length - 3 - v.k; if (n <= 0 || !con.TryGetValue(w[3 + v.k], out uint m)) { keep.Add(v.t); continue; }
                uint c = n > 1 && con.TryGetValue(w[4 + v.k], out uint e) ? e + 1 : 8; most[v.t][m] = Math.Max(most[v.t].GetValueOrDefault(m), c);
            }
            else if (i.Op is 57 or (>= 61 and <= 64)) foreach (uint x in i.Op == 61 ? w[2..3] : i.Op is 62 or 63 ? w[..Math.Min(2, w.Length)] : w[2..]) if (var.TryGetValue(x, out var b)) keep.Add(b.t);
        }
        foreach (uint t in blocks)
        {
            if (keep.Contains(t)) continue;
            uint n = 4; while (n > 1 && !most[t].ContainsKey(n - 1)) n--;
            int i = ins.FindIndex(x => x.Op == 30 && x.W[0] == t); if (i < 0) continue;
            var w = ins[i].W;
            if (w.Length == 5)
            {
                var m = w[..(int)(n + 1)]; uint clip = most[t].GetValueOrDefault(2u); ins[i] = new Ins(30, m);
                if (n > 2 && clip < 8)
                {
                    var arr = ins.First(x => x.Op == 28 && x.W[0] == w[3]).W; uint u32 = ins.First(x => x.Op == 43 && x.W[1] == arr[2]).W[0], c = head[3]++, a = head[3]++; m[3] = a;
                    ins.InsertRange(i, new[] { new Ins(43, u32, c, Math.Max(clip, 1)), new Ins(28, a, arr[1], c) });
                }
            }
            ins.RemoveAll(x => x.Op is 6 or 72 && x.W.Length != 0 && x.W[0] == t && x.W[1] >= n);
        }
    }

    static Dictionary<uint, int> Buffers(List<Ins> ins, uint[] head, out bool pooled, HashSet<uint> own)
    {
        var D = new Dictionary<uint, uint[]>(); var T = new Dictionary<uint, uint>(); var names = new Dictionary<uint, uint[]>(); int atFn = -1; uint stage = ins.First(x => x.Op == 15).W[0]; pooled = false; var slot = new Dictionary<uint, int>();
        uint[] none = { 0 }; uint[] Get(uint x) => D.TryGetValue(x, out var o) ? o : none;
        for (int i = 0; i < ins.Count; i++)
        {
            uint op = ins[i].Op; var w = ins[i].W;
            if (op == 43) D[w[1]] = new[] { op, w[2] };
            else if (op is 61 or 65 or 66 or 80 or 86 or 100 or 124 or 194 or 199) { var d = new uint[w.Length - 1]; d[0] = op; Array.Copy(w, 2, d, 1, w.Length - 2); D[w[1]] = d; T[w[1]] = w[0]; }
            else if (op == 54 && atFn < 0) atFn = i;
            else if (op is 19 or 21 or 22 or 25 or 27 or 28 or 29 or 32) { var d = (uint[])w.Clone(); d[0] = op; names[w[0]] = d; }
            else if (op == 59) names[w[1]] = new[] { op, w[0], w[2] };
        }
        uint Cast(uint x) { while (Get(x)[0] == 124) x = D[x][1]; return x; }
        bool Is(uint x, uint v) => Get(x) is { Length: 2 } o && o[0] == 43 && o[1] == v;
        bool Index(uint c, out uint x, out uint ty)
        {
            x = ty = 0; var o = Get(c); if (o[0] != 80 || o.Length != 3) return false;
            uint cx = Cast(o[1]); var a = Get(cx); var b = Get(Cast(o[2])); if (a[0] != 199 || b[0] != 194 || !Is(a[2], 16383) || !Is(b[2], 14) || Cast(a[1]) != Cast(b[1])) return false;
            x = a[1]; ty = T[cx]; return true;
        }
        uint? Image(uint x) { while (Get(x)[0] is 86 or 100) x = D[x][1]; return Get(x)[0] == 61 ? D[x][1] : null; }
        var reads = new SortedDictionary<int, (uint v, uint x, uint ty)>(); var others = new HashSet<uint>();
        for (int i = 0; i < ins.Count; i++)
        {
            uint op = ins[i].Op; var w = ins[i].W;
            if (op == 95 && Index(w[3], out uint x, out uint ty) && Image(w[2]) is uint v) reads[i] = (v, x, ty);
            else if (op is >= 87 and <= 98 or >= 103 and <= 107 && Image(w[2]) is uint o) others.Add(o);
        }
        foreach (var (i, r) in reads.ToArray()) { uint d = Get(r.v)[0]; if (others.Contains(r.v) && d != 65 || d is not (0 or 65)) reads.Remove(i); }
        if (reads.Count == 0) return slot;
        uint Fresh() => head[3]++;
        bool Same(uint[] a, params uint[] b) => a.AsSpan().SequenceEqual(b);
        uint u32 = names.First(n => Same(n.Value, 21, 32, 0)).Key, f32 = names.First(n => n.Value[0] == 22 && n.Value[1] == 32).Key; var decl = new List<Ins>(); var deco = new List<Ins>(); var con = new Dictionary<uint, uint>();
        uint Const(uint n) { if (!con.TryGetValue(n, out uint c)) { con[n] = c = Fresh(); decl.Add(new Ins(43, u32, c, n)); } return c; }
        uint img = names.FirstOrDefault(n => Same(n.Value, 25, f32, 5, 0, 0, 0, 1, 0)).Key; if (img == 0) { img = Fresh(); decl.Add(new Ins(25, img, f32, 5, 0, 0, 0, 1, 0)); }
        uint pimg = Fresh(), push = 0, pu = 0, tab = 0, bias = 0, pbu = 0; decl.Add(new Ins(32, pimg, 0, img));
        var single = reads.Values.Select(r => r.v).Where(v => !D.ContainsKey(v)).Distinct().OrderBy(v => v).ToArray(); if (single.Length > BufSlots) throw Bad($"{single.Length} buffer textures in one shader");
        if (single.Length > 0)
        {
            uint st = Fresh(), pst = Fresh(); push = Fresh(); pu = Fresh(); decl.Add(new Ins(30, new[] { st }.Concat(Enumerable.Repeat(u32, single.Length)).ToArray())); decl.Add(new Ins(32, pst, 9, st)); decl.Add(new Ins(59, pst, push, 9)); decl.Add(new Ins(32, pu, 9, u32));
            deco.Add(new Ins(71, st, 2)); for (int n = 0; n < single.Length; n++) { slot[single[n]] = n; deco.Add(new Ins(72, st, (uint)n, 35, (uint)(4 * n + (stage == 4 ? 4 * BufSlots : 0)))); Const((uint)n); }
        }
        if (reads.Values.Any(r => D.ContainsKey(r.v)))
        {
            uint arr = Fresh(), parr = Fresh(); tab = Fresh(); uint ra = Fresh(), rs = Fresh(), prs = Fresh(); bias = Fresh(); pbu = Fresh(); own.Add(tab); own.Add(bias); pooled = true;
            decl.AddRange(new Ins[] { new(29, arr, img), new(32, parr, 0, arr), new(59, parr, tab, 0), new(29, ra, u32), new(30, rs, ra), new(32, prs, 12, rs), new(59, prs, bias, 12), new(32, pbu, 12, u32) }); Const(0);
            deco.AddRange(new Ins[] { new(71, tab, 34, 2), new(71, tab, 33, 12), new(71, bias, 34, 2), new(71, bias, 33, 13), new(71, ra, 6, 4), new(71, rs, 2), new(72, rs, 0, 35, 0), new(72, rs, 0, 24) });
        }
        var o2 = new List<Ins>(ins.Count + 64); var moved = new List<Ins>();
        for (int i = 0; i < ins.Count; i++)
        {
            uint op = ins[i].Op; var w = ins[i].W;
            if (i == atFn) { o2.AddRange(decl); o2.AddRange(moved); }
            if (op == 59 && slot.ContainsKey(w[1])) { moved.Add(new Ins(59, pimg, w[1], 0)); continue; }
            if (op == 61 && slot.ContainsKey(w[2])) { w = (uint[])w.Clone(); w[0] = img; }
            if (op == 100 && Image(w[2]) is uint im && slot.ContainsKey(im)) continue;
            if (reads.TryGetValue(i, out var r))
            {
                uint p = Fresh(), b = Fresh(), n = Fresh(), view;
                if (slot.TryGetValue(r.v, out int sl)) { o2.Add(new Ins(65, pu, p, push, con[(uint)sl])); o2.Add(new Ins(61, u32, b, p)); o2.Add(new Ins(128, r.ty, n, r.x, b)); view = w[2]; }
                else { uint at = D[r.v][2], q = Fresh(); view = Fresh(); o2.AddRange(new Ins[] { new(65, pbu, p, bias, con[0], at), new(61, u32, b, p), new(128, r.ty, n, r.x, b), new(65, pimg, q, tab, at), new(61, img, view, q) }); }
                while (Get(view)[0] == 100) view = D[view][1];
                w = new[] { w[0], w[1], view, n };
            }
            o2.Add(new Ins(op, w));
        }
        o2.InsertRange(o2.FindIndex(x => x.Op is >= 19 and <= 59), deco); if (!o2.Any(x => x.Op == 17 && x.W[0] == 46)) o2.Insert(o2.FindIndex(x => x.Op != 17), new Ins(17, 46));
        ins.Clear(); ins.AddRange(o2); return slot;
    }

    /// images() of vk_shaders.py: the buffers a compute shader writes through the pool, counted from their view's start; integers' at binding 14, floats' at 11
    static uint Images(List<Ins> ins, uint[] head, HashSet<uint> own, HashSet<uint> whole)
    {
        var ty = new Dictionary<uint, uint>(); var arr = new Dictionary<uint, uint>(); var pt = new Dictionary<uint, uint>(); var var = new Dictionary<uint, uint>(); var ints = new HashSet<uint>(); var chain = new Dictionary<uint, uint>(); var ld = new Dictionary<uint, uint>(); var T = new Dictionary<uint, uint>();
        foreach (var i in ins)
        {
            var w = i.W; uint t;
            if (i.Op == 25 && w[2] == 5 && w[6] == 2) ty[w[0]] = w[1];
            else if (i.Op is 28 or 29 && ty.TryGetValue(w[1], out t)) arr[w[0]] = t;
            else if (i.Op == 32 && arr.TryGetValue(w[2], out t)) pt[w[0]] = t;
            else if (i.Op == 59 && pt.TryGetValue(w[0], out t)) var[w[1]] = t;
            else if (i.Op == 21 && w[1] == 32) ints.Add(w[0]);
            else if (i.Op is 65 or 66 && var.ContainsKey(w[2])) chain[w[1]] = w[3];
            else if (i.Op == 61 && chain.TryGetValue(w[2], out t)) ld[w[1]] = t;
            else if (i.Op == 83 && ld.TryGetValue(w[2], out t)) ld[w[1]] = t;
            if (w.Length > 1 && ints.Contains(w[0])) T[w[1]] = w[0];
        }
        if (var.Count == 0) return 0;
        foreach (var (v, t) in var) if (ints.Contains(t)) whole.Add(v);
        uint Fresh() => head[3]++;
        var decl = new List<Ins>(); uint u32 = ins.FirstOrDefault(x => x.Op == 21 && x.W[1] == 32 && x.W[2] == 0).W?[0] ?? 0; if (u32 == 0) { u32 = Fresh(); decl.Add(new Ins(21, u32, 32, 0)); }
        uint c0 = Fresh(), ra = Fresh(), rs = Fresh(), prs = Fresh(), bias = Fresh(), pbu = Fresh(); own.Add(bias);
        decl.AddRange(new Ins[] { new(43, u32, c0, 0), new(29, ra, u32), new(30, rs, ra), new(32, prs, 12, rs), new(59, prs, bias, 12), new(32, pbu, 12, u32) });
        var deco = new Ins[] { new(71, bias, 34, 2), new(71, bias, 33, 13), new(71, ra, 6, 4), new(71, rs, 2), new(72, rs, 0, 35, 0), new(72, rs, 0, 24) }; var o2 = new List<Ins>(ins.Count + 64); bool atFn = true;
        foreach (var i in ins)
        {
            uint op = i.Op; var w = i.W; if (op == 54 && atFn) { o2.AddRange(decl); atFn = false; }
            int k = op switch { 98 or 60 => 3, 99 => 1, _ => 0 };
            if (op is 103 or 104 or 106 or 107 && ld.ContainsKey(w[2])) throw Bad("the size of a written buffer texture");
            if (k != 0 && (op == 60 ? chain : ld).TryGetValue(w[k - 1], out uint at))
            {
                uint p = Fresh(), b = Fresh(), x = Fresh(); o2.Add(new Ins(65, pbu, p, bias, c0, at)); o2.Add(new Ins(61, u32, b, p)); o2.Add(new Ins(128, T[w[k]], x, w[k], b)); w = (uint[])w.Clone(); w[k] = x;
            }
            o2.Add(new Ins(op, w));
        }
        o2.InsertRange(o2.FindIndex(x => x.Op is >= 19 and <= 59), deco); ins.Clear(); ins.AddRange(o2); return 1u << 11 | 1u << 13 | (whole.Count > 0 ? 1u << 14 : 0);
    }

    static uint Wave((uint, uint) k) => k switch { (12, 38) => 354, (12, 41) => 357, (197, 0) => 360, (128, 0) => 349, _ => 0 };
    static bool Pure(uint op) => op is 12 or 61 or 65 or 80 or 81 or 83 or 124 or 126 or 127 or 128 or 130 or (>= 168 and <= 171) or (>= 194 and <= 200) or 339 or 345;
    static void Waves(List<Ins> ins, uint[] head)
    {
        if (ins.Count(x => x.Op == 345) < 32) return;
        var con = new Dictionary<uint, uint>(); var D = new Dictionary<uint, uint[]>(); var sts = new Dictionary<uint, List<uint>>(); uint[] none = { 0 };
        foreach (var i in ins)
        {
            var w = i.W;
            if (i.Op == 43) con[w[1]] = w[2];
            else if (i.Op == 62) { if (!sts.TryGetValue(w[0], out var l)) sts[w[0]] = l = new(); l.Add(w[1]); }
            else if (i.Op is 12 or 61 or 65 or 81 or 83 or 124 or 128 or 169 or 171 or 194 or 197 or 199 or 339 or 345) { var d = new uint[w.Length - 1]; d[0] = i.Op; Array.Copy(w, 2, d, 1, w.Length - 2); D[w[1]] = d; }
        }
        uint[] Get(uint x) => D.TryGetValue(x, out var o) ? o : none; long Con(uint x) => con.TryGetValue(x, out uint v) ? v : -1;
        uint See(uint x)
        {
            while (D.TryGetValue(x, out var o))
                if (o[0] is 83 or 124) x = o[1]; else if (o[0] == 61 && sts.TryGetValue(o[1], out var l) && l.Count == 1 && !D.ContainsKey(o[1])) x = l[0]; else break;
            return x;
        }
        bool Bit(uint x, out uint ballot, out long k)
        {
            ballot = 0; k = -1; var o = Get(See(x)); if (o[0] != 171 || Con(o[2]) != 0) return false;
            var a = Get(See(o[1])); if (a[0] != 199 || Con(a[2]) != 1) return false;
            var s = Get(See(a[1])); uint v = a[1]; k = 0; if (s[0] == 194) { k = Con(s[2]); v = s[1]; }
            ballot = See(v); var c = Get(ballot); return c[0] == 81 && c[2] == 0 && Get(c[1])[0] == 339;
        }
        var done = new Dictionary<uint, (uint s31, uint t, (uint, uint) how)>();
        foreach (var (r, o) in D)
        {
            if (o[0] != 169 || !Bit(o[1], out uint ballot, out long k0) || k0 != 31) continue;
            uint x = r, s31 = 0, tt = 0; int k = 31; uint? p = null; (uint, uint) how = default;
            while (k >= 0)
            {
                var s = Get(See(x)); if (s[0] != 169 || !Bit(s[1], out uint b, out long kb) || b != ballot || kb != k) break;
                uint t = s[2], acc = 0;
                if (k != 0)
                {
                    var q = Get(See(s[2])); (uint, uint) h; if (q[0] == 12 && q.Length == 5) { h = (12, q[2]); acc = q[3]; t = q[4]; } else if (q[0] is 128 or 197) { h = (q[0], 0); acc = q[1]; t = q[2]; } else break;
                    if (Wave(h) == 0 || how != default && h != how) break;
                    how = h; if (See(acc) != See(s[3])) break;
                }
                uint lx = See(t); var l = Get(lx); if (l[0] != 345 || Con(l[3]) != k || p != null && See(l[2]) != p) break;
                p = See(l[2]); if (k == 31) { s31 = lx; tt = t; }
                if (k == 0 && Con(See(s[3])) != (how == (12u, 38u) ? 0xffffffffL : 0)) break;
                x = acc; k--;
            }
            if (k < 0) done[r] = (s31, tt, how);
        }
        if (done.Count == 0) return;
        var T = new Dictionary<uint, uint>(); foreach (var i in ins) if (i.Op is 12 or 61 or 81 or 83 or 124 or 128 or 169 or 194 or 197 or 199 or 345) T[i.W[1]] = i.W[0];
        uint u32 = ins.First(x => x.Op == 21 && x.W[1] == 32 && x.W[2] == 0).W[0]; uint Fresh() => head[3]++;
        uint c32 = ins.FirstOrDefault(x => x.Op == 43 && x.W[0] == u32 && x.W[2] == 32).W?[1] ?? 0, fresh = 0; if (c32 == 0) c32 = fresh = Fresh(); var heads = new Dictionary<uint, (uint, uint)>();
        foreach (var d in done.Values) if (heads.TryAdd(d.s31, d.how) ? false : heads[d.s31] != d.how) throw Bad("two reductions over one value");
        var o2 = new List<Ins>(ins.Count);
        foreach (var i in ins)
        {
            uint op = i.Op; var w = i.W;
            if (op == 54 && fresh != 0) { o2.Add(new Ins(43, u32, fresh, 32)); fresh = 0; }
            if (op == 345 && heads.TryGetValue(w[1], out var how))
            {
                uint u = w[3], g = Fresh(); if (w[0] != u32) { u = Fresh(); o2.Add(new Ins(124, u32, u, w[3])); }
                o2.Add(new Ins(Wave(how), u32, g, w[2], 3, u, c32)); o2.Add(new Ins(w[0] != u32 ? 124u : 83u, w[0], w[1], g)); continue;
            }
            if (op == 169 && done.TryGetValue(w[1], out var dn)) { op = T[dn.t] == w[0] ? 83u : 124u; w = new[] { w[0], w[1], dn.t }; }
            o2.Add(new Ins(op, w));
        }
        var local = o2.Where(x => x.Op == 59 && x.W[2] == 7).Select(x => x.W[1]).ToHashSet(); var use = new HashSet<uint>();
        while (true)
        {
            use.Clear();
            foreach (var i in o2)
            {
                uint op = i.Op; var w = i.W; if (op is 5 or 6 or 10 or 11 or 14 or 15 or 16 or 17 or 43 or 71 or 72 or (>= 19 and <= 33)) continue;
                if (op == 62) { use.Add(w[1]); if (!local.Contains(w[0])) use.Add(w[0]); continue; }
                if (op == 59) { for (int k = 3; k < w.Length; k++) use.Add(w[k]); continue; }
                if (op == 12 || op is >= 349 and <= 361) { use.Add(w[2]); for (int k = 4; k < w.Length; k++) use.Add(w[k]); }
                else if (op == 81) use.Add(w[2]);
                else for (int k = Pure(op) ? 2 : op is 245 or 246 or 248 ? 1 : 0; k < w.Length; k++) use.Add(w[k]);
            }
            if (o2.RemoveAll(x => Pure(x.Op) && !use.Contains(x.W[1]) || x.Op == 62 && local.Contains(x.W[0]) && !use.Contains(x.W[0]) || x.Op == 59 && local.Contains(x.W[1]) && !use.Contains(x.W[1])) == 0) break;
        }
        var have = o2.Where(x => Pure(x.Op) || x.Op == 59).Select(x => x.W[1]).ToHashSet(); var gone = ins.Where(x => Pure(x.Op) || x.Op == 59).Select(x => x.W[1]).Where(x => !have.Contains(x)).ToHashSet();
        o2.RemoveAll(x => x.Op is 5 or 71 && gone.Contains(x.W[0])); ins.Clear(); ins.Add(new Ins(17, 67)); ins.AddRange(o2);
    }

    static string Name(Dictionary<uint, uint[]> names, uint v) { if (!names.TryGetValue(v, out var w)) return ""; var b = MemoryMarshal.AsBytes(w.AsSpan(1)); int n = b.IndexOf((byte)0); return Encoding.UTF8.GetString(n < 0 ? b : b[..n]); }
    static bool BankName(string s, out int n) { n = 0; return s.Length > 4 && "vfgc".Contains(s[0]) && s.AsSpan(1, 3).SequenceEqual("p_c") && int.TryParse(s.AsSpan(4), out n); }

    public static Packed Pack(byte[] spv, ShaderProgramInfo info, string stage, byte[] c1)
    {
        var rec = new List<byte[]>(); var pool = new Dictionary<uint, int>(); var num = new Dictionary<uint, int>(); Bindings(info, stage, rec, pool, num);
        var s = MemoryMarshal.Cast<byte, uint>(spv).ToArray(); var ins = new List<Ins>(); for (int i = 5; i < s.Length;) { int n = (int)(s[i] >> 16); ins.Add(new Ins(s[i] & 0xffff, s[(i + 1)..(i + n)])); i += n; }
        var own = new HashSet<uint>(); PerVertex(ins, s); if (stage == "cs") Waves(ins, s); var slot = Buffers(ins, s, out bool pooled, own); var whole = new HashSet<uint>(); uint more = stage == "cs" ? Images(ins, s, own, whole) : 0;
        var dec = new Dictionary<uint, uint>(); var ptr = new Dictionary<uint, uint>(); var loc = new Dictionary<uint, uint>(); var var = new Dictionary<uint, (uint pt, uint cls)>(); var names = new Dictionary<uint, uint[]>(); var used = new HashSet<uint>(); var uses = new HashSet<uint>();
        foreach (var i in ins)
        {
            uint op = i.Op; var w = i.W; used.Add(op); if (op is not (5 or 15 or 59 or 71)) foreach (uint x in w) uses.Add(x);
            if (op == 5) names[w[0]] = w;
            if (op == 71 && own.Contains(w[0])) continue;
            if (op == 71 && w[1] == 33) dec[w[0]] = w[2]; else if (op == 71 && w[1] == 30) loc[w[0]] = w[2]; else if (op == 32) ptr[w[0]] = w[2]; else if (op == 59) var[w[1]] = (w[0], w[2]);
        }
        var arrays = new HashSet<uint>(); var move = new Dictionary<uint, uint>(); var fresh = new Dictionary<uint, uint>(); var gone = new HashSet<uint>(); var dead = new HashSet<uint>(); var extra = new List<byte[]>();
        foreach (var (v, (pt, cls)) in var)
        {
            if (!dec.TryGetValue(v, out uint b)) continue;
            if (!uses.Contains(v)) { gone.Add(v); dead.Add(b); continue; }
            if (cls == 0 && whole.Contains(v)) { move[v] = 14; arrays.Add(ptr[pt]); }
            else if (cls == 0 && pool.TryGetValue(b, out int pb)) { move[v] = (uint)pb; arrays.Add(ptr[pt]); }
            else
            {
                if (!num.TryGetValue(b, out int n))
                {
                    string nm = Name(names, v); int kind, reg = 0;
                    if (nm == "support_buffer") kind = SUPPORT; else if (nm == "nvn_texture_query") kind = TEXQ;
                    else if (BankName(nm, out int bank) && Bank(bank) >= 0) kind = Bank(bank); else if (BankName(nm, out bank) && bank >= 3 && bank <= 16) { kind = UBO; reg = bank - 3; }
                    else throw Bad($"binding {b} ({nm}) has no record");
                    num[b] = n = num.Count; extra.Add(Rec(n, kind, reg: reg));
                }
                fresh[v] = (uint)n;
            }
        }
        bool clip = ins.Any(x => x.Op == 72 && x.W[2] == 11 && x.W[3] == 3), wide = ins.Any(x => x.Op == 22 && x.W[1] == 64), groups = used.Any(o => o is >= 333 and <= 366);
        bool Drop(uint c) => !groups && c is >= 62 and <= 65 || !wide && c == 10;
        var caps = new List<uint>(); if (arrays.Count > 0) caps.Add(5302); if (clip) caps.Add(32);
        if (!groups && ins.Any(x => x.Op == 71 && x.W[1] == 11 && x.W[2] is >= 36 and <= 41)) caps.Add(61);
        if (ins.Any(x => x.Op == 25 && x.W[6] == 2 && x.W[7] == 0)) { if (used.Contains(98)) caps.Add(55); if (used.Contains(99)) caps.Add(56); }
        var o2 = new List<uint>(s.Length) { s[0], s[1], s[2], s[3], s[4] }; bool capsDone = caps.Count == 0, extDone = arrays.Count == 0;
        foreach (var i in ins)
        {
            uint op = i.Op; var w = i.W;
            if (op is (>= 3 and <= 8) or 317 or 330 || op == 17 && Drop(w[0])) continue;
            if (op == 59 && gone.Contains(w[1]) || op == 71 && gone.Contains(w[0])) continue;
            if (op == 15) w = EntryPoint(w, gone);
            if (op == 17 && !capsDone) { capsDone = true; foreach (uint c in caps) { o2.Add(2 << 16 | 17); o2.Add(c); } }
            if (op != 17 && !extDone) { extDone = true; var e = MemoryMarshal.Cast<byte, uint>("SPV_EXT_descriptor_indexing\0"u8); o2.Add((uint)(e.Length + 1) << 16 | 10); foreach (uint x in e) o2.Add(x); }
            if (op == 28 && arrays.Contains(w[0])) { op = 29; w = w[..2]; }
            if (op == 71 && w[1] is 33 or 34 && op == 71) { if (move.TryGetValue(w[0], out uint m)) w = new[] { w[0], w[1], w[1] == 33 ? m : 2 }; else if (fresh.TryGetValue(w[0], out uint f)) w = new[] { w[0], w[1], w[1] == 33 ? f : stage == "ps" ? 1u : 0 }; }
            o2.Add((uint)(w.Length + 1) << 16 | op); o2.AddRange(w);
        }
        o2[3] = s[3];
        uint Bits(uint cls) { uint m = 0; foreach (var (v, l) in loc) if (l < 32 && var.TryGetValue(v, out var x) && x.cls == cls) m |= 1u << (int)l; return m; }
        var gb = dead.Where(num.ContainsKey).Select(b => num[b]).ToHashSet(); var bufs = slot.ToDictionary(x => (int)fresh[x.Key], x => x.Value); uint pools = more | (pooled ? 3u << 12 : 0); foreach (var (b, p) in pool) if (!dead.Contains(b)) pools |= 1u << p;
        var all = new List<byte[]>();
        foreach (var x in rec) { int n = x[0] | x[1] << 8; if (gb.Contains(n)) continue; if (bufs.TryGetValue(n, out int sl)) { x[2] = TBUF; x[4] = 5; x[9] = (byte)(sl + 1); } all.Add(x); }
        all.AddRange(extra); int len = all.Count * 16 + c1.Length; var refl = new byte[len + 7 & ~7]; for (int i = 0; i < all.Count; i++) all[i].CopyTo(refl, 16 * i); c1.CopyTo(refl, 16 * all.Count);
        return new Packed { Refl = refl, Count = all.Count, Code = MemoryMarshal.AsBytes(CollectionsMarshal.AsSpan(o2)).ToArray(), Pool = pools, Attrs = stage == "vs" ? Bits(1) : 0, Outs = stage == "ps" ? Bits(3) : 0 };
    }
}
