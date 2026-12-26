// The game's containers through an index of shader_index.py's layout: pieces of them by place, decrypted and unpacked.
using Microsoft.Win32.SafeHandles;
using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;

sealed unsafe class Store
{
    struct Block { public long At; public int Stored, Raw; public byte How; }
    sealed class Chunk { public int File, Size, First; public Dictionary<int, Block> Blocks = new(); }
    readonly Chunk[] _chunks; readonly long[] _files; readonly SafeFileHandle _file; readonly Aes256 _aes;
    public readonly int Count, Chunks; public readonly byte[] Tail;   // what follows the chunks

    public static int U32(ReadOnlySpan<byte> b, int o) => BinaryPrimitives.ReadInt32LittleEndian(b[o..]);
    public static byte[] Inflate(ReadOnlySpan<byte> z, int n) { var o = new byte[n]; fixed (byte* p = z) using (var s = new ZLibStream(new UnmanagedMemoryStream(p, z.Length), CompressionMode.Decompress)) s.ReadExactly(o); return o; }

    /// files: each container's place in fd, in the index's order
    public Store(int fd, byte[] index, long[] files, byte[] key)
    {
        if (index.Length < 32 || !index.AsSpan(0, 8).SequenceEqual("P3RSHIDX"u8) || U32(index, 8) != files.Length) throw new InvalidDataException("the app's index is damaged");
        Chunks = U32(index, 12); Count = U32(index, 16); int o = 32; for (int i = 0; i < files.Length; i++) o += 2 + BinaryPrimitives.ReadUInt16LittleEndian(index.AsSpan(o)); var z = Inflate(index.AsSpan(o), U32(index, 20)); o = 0;
        _chunks = new Chunk[Chunks]; _files = files; _file = new SafeFileHandle(fd, false); _aes = new Aes256(key);
        for (int i = 0; i < Chunks; i++)
        {
            var c = _chunks[i] = new Chunk { File = z[o], Size = U32(z, o + 1), First = U32(z, o + 5) }; int n = U32(z, o + 9); o += 13;
            for (; n > 0; n--, o += 21) c.Blocks[U32(z, o)] = new Block { At = BinaryPrimitives.ReadInt64LittleEndian(z.AsSpan(o + 4)), Stored = U32(z, o + 12), Raw = U32(z, o + 16), How = z[o + 20] };
        }
        Tail = z[o..];
    }
    /// have: the chunk's blocks already unpacked, kept by the caller between reads of one chunk
    public byte[] Read(int chunk, int at, int size, Dictionary<int, byte[]> have)
    {
        var c = _chunks[chunk]; var r = new byte[size];
        for (int n = 0; n < size;)
        {
            int x = c.First + at + n, k = x / c.Size;
            if (!have.TryGetValue(k, out var b))
            {
                var bl = c.Blocks[k]; var d = new byte[(bl.How & 2) != 0 ? bl.Stored + 15 & ~15 : bl.Stored]; var s = d.AsSpan(); long p = _files[c.File] + bl.At;
                while (s.Length > 0) { int got = RandomAccess.Read(_file, s, p); if (got <= 0) throw new IOException("the game file ends early"); s = s[got..]; p += got; }
                if ((bl.How & 2) != 0) _aes.Decrypt(d);
                have[k] = b = (bl.How & 4) != 0 ? Inflate(d.AsSpan(0, bl.Stored), bl.Raw) : (bl.How & 1) == 0 ? d[..bl.Raw] : throw new InvalidDataException("a block of a kind this app does not read");
            }
            int f = x % c.Size, m = Math.Min(size - n, b.Length - f); Array.Copy(b, f, r, n, m); n += m;
        }
        return r;
    }
}
