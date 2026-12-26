"""Block-aligned AES decryption through the system (macOS CommonCrypto, Windows CNG), shared by archive readers."""
import ctypes, sys

_cc = None


def decrypt(key, data, iv=None):
    """AES ECB without an IV, CBC with a 16-byte IV; neither mode removes padding."""
    if len(key) not in (16, 24, 32) or len(data) % 16 or (iv is not None and len(iv) != 16):
        raise ValueError('invalid AES key, data or IV length')
    if sys.platform == 'win32': return _cng(key, data, iv)
    global _cc
    if _cc is None:
        _cc = ctypes.CDLL('/usr/lib/libSystem.B.dylib').CCCrypt
        _cc.restype = ctypes.c_int32
        _cc.argtypes = [ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_char_p, ctypes.c_size_t,
                       ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t,
                       ctypes.POINTER(ctypes.c_size_t)]
    out, moved = ctypes.create_string_buffer(len(data)), ctypes.c_size_t()
    if _cc(1, 0, 2 if iv is None else 0, key, len(key), iv, data, len(data), out, len(data), ctypes.byref(moved)):
        raise ValueError('CCCrypt failed')
    return out.raw[:moved.value]


_algs = {}


def _cng(key, data, iv):
    """decrypt on Windows: BCryptDecrypt in the same two modes"""
    if not data: return b''
    from ctypes import wintypes as w
    b, u, p = ctypes.WinDLL('bcrypt'), ctypes.c_ulong, ctypes.c_void_p
    def ok(status):
        if status: raise ValueError(f'CNG failed ({status & 0xffffffff:#x})')
    mode = 'ChainingModeECB' if iv is None else 'ChainingModeCBC'
    alg = _algs.get(mode)
    if alg is None:
        alg = p(); ok(b.BCryptOpenAlgorithmProvider(ctypes.byref(alg), w.LPCWSTR('AES'), None, u(0)))
        m = ctypes.create_unicode_buffer(mode); ok(b.BCryptSetProperty(alg, w.LPCWSTR('ChainingMode'), m, u(ctypes.sizeof(m)), u(0)))
        _algs[mode] = alg
    k = p(); ok(b.BCryptGenerateSymmetricKey(alg, ctypes.byref(k), None, u(0), key, u(len(key)), u(0)))
    try:
        v = None if iv is None else ctypes.create_string_buffer(bytes(iv), 16)
        out, n = ctypes.create_string_buffer(len(data)), u()
        ok(b.BCryptDecrypt(k, bytes(data), u(len(data)), None, v, u(0 if v is None else 16), out, u(len(data)), ctypes.byref(n), u(0)))
        return out.raw[:n.value]
    finally: b.BCryptDestroyKey(k)
