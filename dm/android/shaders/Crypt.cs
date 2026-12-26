// SHA-256 and AES-256 (ECB, decryption) in plain C#: the runtime's own need OpenSSL on Android, which an app does not have.
using System;
using System.Buffers.Binary;
using System.Linq;
using System.Numerics;

static class Sha256
{
    static readonly uint[] K = Roots(3, 64), H0 = Roots(2, 8);
    static uint[] Roots(int n, int count)   // the fractions of the first primes' roots, as the standard defines both tables
    {
        var r = new uint[count]; int k = 0;
        for (int p = 2; k < count; p++)
        {
            bool prime = true; for (int d = 2; d * d <= p; d++) if (p % d == 0) prime = false; if (!prime) continue;
            BigInteger v = new BigInteger(p) << (32 * n), lo = 0, hi = BigInteger.One << 40; while (hi - lo > 1) { var m = (lo + hi) >> 1; if (BigInteger.Pow(m, n) <= v) lo = m; else hi = m; }
            r[k++] = (uint)(lo & 0xffffffff);
        }
        return r;
    }
    public static byte[] Hash(ReadOnlySpan<byte> a, ReadOnlySpan<byte> b)
    {
        int n = a.Length + b.Length; var d = new byte[(n + 9 + 63) / 64 * 64]; a.CopyTo(d); b.CopyTo(d.AsSpan(a.Length)); d[n] = 0x80; BinaryPrimitives.WriteInt64BigEndian(d.AsSpan(d.Length - 8), 8L * n);
        Span<uint> w = stackalloc uint[64], h = stackalloc uint[8]; H0.CopyTo(h);
        for (int o = 0; o < d.Length; o += 64)
        {
            for (int i = 0; i < 16; i++) w[i] = BinaryPrimitives.ReadUInt32BigEndian(d.AsSpan(o + 4 * i));
            for (int i = 16; i < 64; i++) { uint x = w[i - 15], y = w[i - 2]; w[i] = w[i - 16] + w[i - 7] + (BitOperations.RotateRight(x, 7) ^ BitOperations.RotateRight(x, 18) ^ x >> 3) + (BitOperations.RotateRight(y, 17) ^ BitOperations.RotateRight(y, 19) ^ y >> 10); }
            uint A = h[0], B = h[1], C = h[2], D = h[3], E = h[4], F = h[5], G = h[6], H = h[7];
            for (int i = 0; i < 64; i++)
            {
                uint t = H + (BitOperations.RotateRight(E, 6) ^ BitOperations.RotateRight(E, 11) ^ BitOperations.RotateRight(E, 25)) + (E & F ^ ~E & G) + K[i] + w[i], u = (BitOperations.RotateRight(A, 2) ^ BitOperations.RotateRight(A, 13) ^ BitOperations.RotateRight(A, 22)) + (A & B ^ A & C ^ B & C);
                H = G; G = F; F = E; E = D + t; D = C; C = B; B = A; A = t + u;
            }
            h[0] += A; h[1] += B; h[2] += C; h[3] += D; h[4] += E; h[5] += F; h[6] += G; h[7] += H;
        }
        var r = new byte[32]; for (int i = 0; i < 8; i++) BinaryPrimitives.WriteUInt32BigEndian(r.AsSpan(4 * i), h[i]); return r;
    }
}

sealed class Aes256
{
    static readonly byte[] S = new byte[256], I = new byte[256]; static readonly uint[] T = new uint[256];
    static byte Mul(int a, int b) { int r = 0; for (; b != 0; b >>= 1, a = a << 1 ^ ((a & 0x80) != 0 ? 0x11b : 0)) if ((b & 1) != 0) r ^= a; return (byte)r; }
    static Aes256()
    {
        for (int p = 1, q = 1, i = 0; i < 255; i++) { p = Mul(p, 3); q = Mul(q, 0xf6); int x = q ^ (q << 1 | q >> 7) ^ (q << 2 | q >> 6) ^ (q << 3 | q >> 5) ^ (q << 4 | q >> 4); S[p] = (byte)(x ^ 0x63); }
        S[0] = 0x63; for (int i = 0; i < 256; i++) I[S[i]] = (byte)i;
        for (int i = 0; i < 256; i++) T[i] = Mix(I[i]);
    }
    static uint Mix(int x) => (uint)(Mul(x, 14) | Mul(x, 9) << 8 | Mul(x, 13) << 16 | Mul(x, 11) << 24);
    readonly uint[] _k = new uint[60];
    public Aes256(byte[] key)
    {
        for (int i = 0; i < 8; i++) _k[i] = BinaryPrimitives.ReadUInt32LittleEndian(key.AsSpan(4 * i)); int rc = 1;
        static uint Sub(uint x) => (uint)(S[x & 255] | S[x >> 8 & 255] << 8 | S[x >> 16 & 255] << 16 | S[x >> 24] << 24);
        for (int i = 8; i < 60; i++) { uint t = _k[i - 1]; if (i % 8 == 0) { t = Sub(BitOperations.RotateRight(t, 8)) ^ (uint)rc; rc = Mul(rc, 2); } else if (i % 8 == 4) t = Sub(t); _k[i] = _k[i - 8] ^ t; }
        for (int i = 4; i < 56; i++) { uint x = _k[i]; _k[i] = Mix((int)(x & 255)) ^ BitOperations.RotateLeft(Mix((int)(x >> 8 & 255)), 8) ^ BitOperations.RotateLeft(Mix((int)(x >> 16 & 255)), 16) ^ BitOperations.RotateLeft(Mix((int)(x >> 24)), 24); }
    }
    public void Decrypt(Span<byte> d)
    {
        Span<uint> s = stackalloc uint[4], n = stackalloc uint[4]; var k = _k; var t = T; var v = I;
        for (; d.Length >= 16; d = d[16..])
        {
            for (int i = 0; i < 4; i++) s[i] = BinaryPrimitives.ReadUInt32LittleEndian(d[(4 * i)..]) ^ k[56 + i];
            for (int r = 13; r > 0; r--)
            {
                for (int i = 0; i < 4; i++) n[i] = t[s[i] & 255] ^ BitOperations.RotateLeft(t[s[i + 3 & 3] >> 8 & 255], 8) ^ BitOperations.RotateLeft(t[s[i + 2 & 3] >> 16 & 255], 16) ^ BitOperations.RotateLeft(t[s[i + 1 & 3] >> 24], 24) ^ k[4 * r + i];
                n.CopyTo(s);
            }
            for (int i = 0; i < 4; i++) BinaryPrimitives.WriteUInt32LittleEndian(d[(4 * i)..], (uint)(v[s[i] & 255] | v[s[i + 3 & 3] >> 8 & 255] << 8 | v[s[i + 2 & 3] >> 16 & 255] << 16 | v[s[i + 1 & 3] >> 24] << 24) ^ k[i]);
        }
    }
}
