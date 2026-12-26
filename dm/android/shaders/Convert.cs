// The game's shaders from the player's own copy to the library nvn_vk.c reads, on the device or a PC: shader_index.py's index says where they lie, the translator (dmsh_xlate's, in this process) makes SPIR-V,
// Pack.cs the records. No step needs a file of its own, and a conversion that was cut off goes on where it stopped.
using Ryujinx.Graphics.Shader;
using Ryujinx.Graphics.Shader.Translation;
using System;
using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json.Nodes;
using System.Threading;

static partial class SwshXlate
{
    /// vk_shaders.py job() and Main's path for a Vulkan job
    internal static Packed ToVulkan(string stage, byte[] ctl, byte[] area)
    {
        uint U(int o) => BinaryPrimitives.ReadUInt32LittleEndian(ctl.AsSpan(o)); uint inst = U(0x38), a = U(0x40), e = U(0x44); byte[] c1 = a <= e && e <= area.Length ? area[(int)a..(int)e] : Array.Empty<byte>(), code = area[..(int)Math.Min(inst, (uint)area.Length)];
        var job = new JsonObject { ["stage"] = stage, ["c1"] = Convert.ToHexStringLower(c1), ["arch"] = "sm86", ["vulkan"] = new JsonObject { ["sb_align"] = 64 }, ["debug"] = false, ["reduced"] = true };
        if (stage == "cs")
        {
            var l = new JsonArray(); foreach (int v in new int[] { ctl[0xb1], ctl[0xb2], ctl[0xb3], ctl[0xba] | ctl[0xbb] << 8, 4 * ctl[0xa9], ctl[0xb4], ctl[0xb5] }) l.Add((JsonNode)v); for (int i = 0xaa; i < 0xb1; i++) l.Add((JsonNode)(4 * ctl[i]));
            job["nvn2_cs"] = l; job["local"] = new JsonArray((int)U(0x58), (int)U(0x5c), (int)U(0x60)); job["shared"] = (int)((U(0x64) + 15) / 16 * 16);
        }
        if (stage == "ps" && ctl[0x5b] != 0) job["early_fragment_tests"] = true;
        var p = Once(stage, code, job);
        var t = new Dictionary<(int, int), int>(); foreach (var i in p.Info.Images) if (i.ArrayLength == 1 && i.CbufSlot >= 3) t[(i.CbufSlot, i.HandleIndex)] = (int)i.Type;
        JsonObject h = null; foreach (var x in p.Info.Textures) if ((int)x.Type == 3 && t.TryGetValue((x.CbufSlot, x.HandleIndex), out int ty) && ty is 0x103 or 4 && (int)x.Type == 3) (h ??= new())[$"{x.CbufSlot}:{x.HandleIndex}"] = ty == 4 ? "3d" : "2darray";
        if (h != null) { job["handles"] = h; p = Once(stage, code, job); }   // vk_shaders.py image_types
        return Packer.Pack(p.BinaryCode, p.Info, stage, c1);
    }
    static ShaderProgram Once(string stage, byte[] code, JsonObject job)
    {
        var flags = TranslationFlags.NoInt64 | TranslationFlags.Ampere | (stage == "cs" ? TranslationFlags.Compute : 0); var options = new TranslationOptions(TargetLanguage.Spirv, TargetApi.Vulkan, flags);
        job.Remove("softfloat64"); var acc = new Accessor(code, job); var p = Translator.CreateContext(0, acc, options).Translate(false);
        Dictionary<int, SamplerType> images = null, textures = null; if (acc.ImageQueryGuessed && (images = acc.ImageTypesOf(p)).Count == 0) images = null; if ((textures = acc.TextureTypesOf(p)).Count == 0) textures = null;
        if (images != null || textures != null) p = Translator.CreateContext(0, new Accessor(code, job, images, textures), options).Translate(false);
        if (UsesFloat64(p.BinaryCode)) { job["softfloat64"] = true; p = Translator.CreateContext(0, new Accessor(code, job, images, textures), options).Translate(false); }
        return p;
    }
}

static unsafe class Converter
{
    const int Head = 16, Entry = 48, Mark = Entry + 8; static readonly string[] Stages = { "vs", "ps", "gs", "cs" };
    struct Shader { public ulong Key; public int Chunk, At, Stored, Raw; public byte Stage, Codec; }

    static int U32(ReadOnlySpan<byte> b, int o) => Store.U32(b, o);
    static byte[] Deflate(byte[] d) { var m = new MemoryStream(d.Length / 3); using (var s = new ZLibStream(m, CompressionLevel.Optimal, true)) s.Write(d); return m.ToArray(); }
    static byte[] Lz4(ReadOnlySpan<byte> s, int n)
    {
        var d = new byte[n]; int i = 0, o = 0;
        while (true)
        {
            int t = s[i++], l = t >> 4; if (l == 15) { int b; do l += b = s[i++]; while (b == 255); }
            s.Slice(i, l).CopyTo(d.AsSpan(o)); i += l; o += l; if (i == s.Length) break;
            int back = s[i] | s[i + 1] << 8; i += 2; int m = t & 15; if (m == 15) { int b; do m += b = s[i++]; while (b == 255); } m += 4;
            if (back == 0 || back > o || m > n - o) throw new InvalidDataException("a shader does not unpack"); for (; m > 0; m--, o++) d[o] = d[o - back];
        }
        return o == n ? d : throw new InvalidDataException("a shader does not unpack");
    }

    /// files: each container's place in fd, in the index's order. null = done, else what went wrong. progress[0] = shaders done, [1] = all, [2] set from outside = stop
    public static string Run(int fd, byte[] index, long[] files, byte[] key, string output, int threads, int* progress)
    {
        var store = new Store(fd, index, files, key); var z = store.Tail; int ns = store.Count, o = 0;
        var all = new Shader[ns]; for (int i = 0; i < ns; i++, o += 26) all[i] = new Shader { Key = BinaryPrimitives.ReadUInt64LittleEndian(z.AsSpan(o)), Chunk = U32(z, o + 8), At = U32(z, o + 12), Stored = U32(z, o + 16), Raw = U32(z, o + 20), Stage = z[o + 24], Codec = z[o + 25] };

        // <output>.part: the library with its table still empty; <output>.log: the table's entries, each written after its shader. A log for another index, or cut off in an entry, starts again from what holds
        string part = output + ".part", log = output + ".log"; byte[] id = Sha256.Hash(index, default)[..8]; long first = Head + (long)Entry * ns, at = first; var done = new Dictionary<ulong, byte[]>();
        if (File.Exists(log) && File.Exists(part))
        {
            var l = File.ReadAllBytes(log); long have = new FileInfo(part).Length;
            for (int i = 8; l.AsSpan(0, Math.Min(8, l.Length)).SequenceEqual(id) && i + Mark <= l.Length; i += Mark)
            {
                var e = l[i..(i + Entry)]; long end = BinaryPrimitives.ReadInt64LittleEndian(l.AsSpan(i + Entry)); if (end > have || end <= at) break;
                done[BinaryPrimitives.ReadUInt64LittleEndian(e)] = e; at = end;
            }
        }
        using var fs = new FileStream(part, FileMode.OpenOrCreate, FileAccess.Write, FileShare.Read, 1 << 20); using var ls = new FileStream(log, FileMode.Create, FileAccess.Write, FileShare.Read, 1);
        fs.SetLength(at); fs.Position = at; { var m = new MemoryStream(); m.Write(id); long end = first; foreach (var e in done.Values) { end = (long)BinaryPrimitives.ReadUInt32LittleEndian(e.AsSpan(12)) + (U32(e, 16) + 7 & ~7); m.Write(e); m.Write(BitConverter.GetBytes(end)); } ls.Write(m.ToArray()); ls.Flush(); }
        progress[1] = ns; progress[0] = done.Count;

        var groups = new ConcurrentQueue<Shader[]>(); foreach (var g in all.Where(s => !done.ContainsKey(s.Key)).GroupBy(s => s.Chunk).OrderByDescending(g => g.Count())) foreach (var part64 in g.Chunk(48)) groups.Enqueue(part64);
        string error = null; var gate = new object();
        void Work()
        {
            var have = new Dictionary<int, byte[]>();
            while (error == null && Volatile.Read(ref progress[2]) == 0 && groups.TryDequeue(out var g))
            {
                have.Clear();
                foreach (var s in g)
                {
                    if (error != null || Volatile.Read(ref progress[2]) != 0) return;
                    try
                    {
                        var src = store.Read(s.Chunk, s.At, s.Stored, have);
                        var v = s.Codec == 0 ? src : s.Codec == 1 ? Lz4(src, s.Raw) : throw new InvalidDataException("a shader of a kind this app does not read");
                        // uepak.sage_record: ..., u32 code length, the code area, u32 control length, the control section
                        int q = v.AsSpan().IndexOf(new byte[] { 0x34, 0x12, 0x76, 0x98, 0xc9, 0, 0, 0 }); int nctl = q < 12 ? -1 : U32(v, q - 4), ncode = q < 12 ? -1 : U32(v, q + 0x44), cc = q - 4 - ncode;
                        if (nctl < 0xc8 || ncode < 0 || cc < 4 || U32(v, cc - 4) != ncode || q + nctl > v.Length) throw new InvalidDataException("a shader record is damaged");
                        byte[] ctl = v[q..(q + nctl)], code = v[cc..(cc + ncode)], kc = ctl[..Math.Min(nctl, KeyCtl)]; kc.AsSpan(0x30, 4).Clear();
                        if (BinaryPrimitives.ReadUInt64BigEndian(Sha256.Hash(kc, code)) != s.Key) throw new InvalidDataException("a shader is not the one the app expects");
                        var p = SwshXlate.ToVulkan(Stages[s.Stage], ctl, code); var body = Deflate(p.Code); int pad = -body.Length & 7; var e = new byte[Mark]; var w = e.AsSpan();
                        lock (gate)
                        {
                            BinaryPrimitives.WriteUInt64LittleEndian(w, s.Key); BinaryPrimitives.WriteUInt32LittleEndian(w[8..], checked((uint)at)); BinaryPrimitives.WriteUInt32LittleEndian(w[12..], checked((uint)(at + p.Refl.Length)));
                            BinaryPrimitives.WriteInt32LittleEndian(w[16..], body.Length); BinaryPrimitives.WriteInt32LittleEndian(w[20..], p.Code.Length); w[24] = s.Stage; w[25] = checked((byte)p.Count); BinaryPrimitives.WriteUInt16LittleEndian(w[26..], (ushort)C1(ctl, ncode));
                            BinaryPrimitives.WriteUInt32LittleEndian(w[28..], p.Pool); BinaryPrimitives.WriteUInt32LittleEndian(w[32..], p.Attrs); BinaryPrimitives.WriteUInt32LittleEndian(w[36..], p.Outs);
                            fs.Write(p.Refl); fs.Write(body); fs.Write(new byte[pad]); at += p.Refl.Length + body.Length + pad; BinaryPrimitives.WriteInt64LittleEndian(w[Entry..], at); fs.Flush(); ls.Write(e); done[s.Key] = e[..Entry]; progress[0] = done.Count;
                        }
                    }
                    catch (Exception x) { lock (gate) error ??= $"shader {s.Key:x16}: {x.GetType().Name}: {x.Message.Split('\n')[0]}" + (Environment.GetEnvironmentVariable("DMSH_STACK") != null ? x.StackTrace : ""); return; }
                }
            }
        }
        var ts = Enumerable.Range(0, Math.Max(1, threads)).Select(_ => new Thread(Work, 16 << 20)).ToArray(); foreach (var t in ts) t.Start(); foreach (var t in ts) t.Join();
        if (error != null) return error; if (done.Count != ns) return "stopped";
        var head = new byte[first]; BinaryPrimitives.WriteUInt32LittleEndian(head, 0x31534b56); BinaryPrimitives.WriteInt32LittleEndian(head.AsSpan(4), ns); BinaryPrimitives.WriteInt32LittleEndian(head.AsSpan(8), 64); BinaryPrimitives.WriteInt32LittleEndian(head.AsSpan(12), 1);   // version 1: Packer.Images
        int row = 0; foreach (var e in done.OrderBy(x => x.Key)) e.Value.CopyTo(head, Head + Entry * row++);
        fs.Position = 0; fs.Write(head); fs.Flush(true); fs.Dispose(); ls.Dispose(); File.Move(part, output, true); File.Delete(log); return null;
    }
    static int C1(byte[] ctl, int ncode) { uint a = BinaryPrimitives.ReadUInt32LittleEndian(ctl.AsSpan(0x40)), e = BinaryPrimitives.ReadUInt32LittleEndian(ctl.AsSpan(0x44)); return a <= e && e <= ncode ? (int)(e - a) : 0; }
    const int KeyCtl = 0x48;

    /// setup.c: 0 = done, 1 = err says why not
    [UnmanagedCallersOnly(EntryPoint = "p3r_shaders")]
    static int Export(int fd, byte* index, int indexSize, long* files, int nfiles, byte* key, byte* output, int threads, int* progress, byte* err, int errSize)
    {
        string e; try { e = Run(fd, new Span<byte>(index, indexSize).ToArray(), new Span<long>(files, nfiles).ToArray(), new Span<byte>(key, 32).ToArray(), Marshal.PtrToStringUTF8((nint)output), threads, progress); } catch (Exception x) { e = $"{x.GetType().Name}: {x.Message.Split('\n')[0]}"; }
        return Say(e, err, errSize);
    }

    /// the second screen's art (Art.cs), into output
    [UnmanagedCallersOnly(EntryPoint = "p3r_art")]
    static int ExportArt(int fd, byte* index, int indexSize, long* files, int nfiles, byte* key, byte* output, int threads, int* progress, byte* err, int errSize)
    {
        string e; try { e = Art.Run(new Store(fd, new Span<byte>(index, indexSize).ToArray(), new Span<long>(files, nfiles).ToArray(), new Span<byte>(key, 32).ToArray()), Marshal.PtrToStringUTF8((nint)output), threads, progress); } catch (Exception x) { e = $"{x.GetType().Name}: {x.Message.Split('\n')[0]}"; }
        return Say(e, err, errSize);
    }
    static int Say(string e, byte* err, int errSize) { if (e == null) return 0; var b = Encoding.UTF8.GetBytes(e); int n = Math.Min(b.Length, errSize - 1); b.AsSpan(0, n).CopyTo(new Span<byte>(err, errSize)); err[n] = 0; return 1; }

    /// On a PC: <game image> <index> <main.patched.bin> <out> <threads> <place of each container in the image ...>   (check.py calls it)
    static int Main(string[] a)
    {
        using var f = File.OpenHandle(a[0]); var index = File.ReadAllBytes(a[1]); var key = new byte[32]; using (var m = File.OpenRead(a[2])) for (int i = 0; i < 2; i++) { m.Position = U32(index, 24 + 4 * i); m.ReadExactly(key, 16 * i, 16); }
        int* p = stackalloc int[3]; p[0] = p[1] = p[2] = 0; nint at = (nint)p; var t0 = Environment.TickCount64; bool over = false;
        var say = new Thread(() => { while (!over) { Thread.Sleep(5000); Console.WriteLine($"{(Environment.TickCount64 - t0) / 1000} s: {((int*)at)[0]} of {((int*)at)[1]}, {GC.GetTotalMemory(false) >> 20} MB"); } }) { IsBackground = true }; say.Start();
        int fd = (int)f.DangerousGetHandle(); var places = a[5..].Select(long.Parse).ToArray();
        string e = a[3].EndsWith(".pack") ? Art.Run(new Store(fd, index, places, key), a[3], int.Parse(a[4]), p) : Run(fd, index, places, key, a[3], int.Parse(a[4]), p); over = true;
        Console.WriteLine(e ?? $"done in {(Environment.TickCount64 - t0) / 1000.0:F0} s"); return e == null ? 0 : 1;
    }
}
