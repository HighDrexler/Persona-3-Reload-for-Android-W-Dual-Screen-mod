#!/usr/bin/env python3
"""The buttons of other controllers for the game's four sheets of button pictures: make_pads.py <RomFS folder or image> <ExeFS/main> <out pads.bin> [<folder for pictures>]

The Switch 2 version has only Nintendo's buttons. They lie in four textures of their own (UI/KeyHelp/Platforms/_Sage), one place for each button, which every language shares. This tool draws an Xbox pad's and
a PlayStation pad's into the same places, in the game's colours, and packs them as BC7 blocks; the renderer (../pads.inc) lays them over the sheets while such a pad is in use. Everything in the file is drawn
here: of the game's sheets it holds a size and a hash, to know them by, and the places. A block that would hold a pixel of another picture of the game is an error.

pads.bin: "P3RPADS1", u32 sheets, u32 styles; for each sheet u32 width, height, places, blocks, u64 hash of the texture's bytes; its places as u16 x, y, w, h in blocks; then for each sheet and style the blocks.
Styles: 1 Xbox, A at the bottom confirms; 2 Xbox, the Switch's places (B, on the right, confirms); 3 and 4 the same for PlayStation."""
import os, struct, sys
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path[:0] = [os.path.join(HERE, '..', 'companion')]
import extract
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

SHEETS = {'00': 'Keyhelp_00', 'battle': 'Keyhelp_Battle', 'camp': 'Keyhelp_Camp', 'facility': 'Keyhelp_Facility'}; DIR = 'xrd777/Content/Xrd777/UI/KeyHelp/Platforms/_Sage/'
XB = {'L': 'LB', 'R': 'RB', 'ZL': 'LT', 'ZR': 'RT', '+': 'menu', '-': 'view'}; PS = {'L': 'L1', 'R': 'R1', 'ZL': 'L2', 'ZR': 'R2', '+': 'menu', '-': 'create'}
STYLES = [dict(XB, A='A', B='B', X='Y', Y='X'), dict(XB, A='B', B='A', X='Y', Y='X'), dict(PS, A='cross', B='circle', X='triangle', Y='square'), dict(PS, A='circle', B='cross', X='triangle', Y='square')]
NAVY, WHITE, CYAN, GREEN = (0, 0, 88), (255, 255, 255), (0, 255, 255), (33, 247, 174)
S = 8   # drawn this much larger
FONT = os.environ.get('PADS_FONT', 'C:/Windows/Fonts/arialbd.ttf')

# ---- shapes: masks of a cell, S times its size
def blank(sz): return Image.new('L', (sz[0] * S, sz[1] * S))
def grown(sz, pts, r):   # a polygon and everything within r of it
    m = blank(sz); d = ImageDraw.Draw(m); p = [(x * S, y * S) for x, y in pts]; d.polygon(p, 255)
    if r > 0:
        for a, b in zip(p, p[1:] + p[:1]): d.line([a, b], 255, round(2 * r * S))
        for x, y in p: d.ellipse([x - r * S, y - r * S, x + r * S, y + r * S], 255)
    return m
def arc(cx, cy, rx, ry, a, b, n=14): t = np.radians(np.linspace(a, b, n)); return [(cx + rx * np.cos(k), cy + ry * np.sin(k)) for k in t]
def outline(kind, box):   # clockwise, y down
    x0, y0, x1, y1 = box; w, h = x1 - x0, y1 - y0
    if kind == 'disc': return arc((x0 + x1) / 2, (y0 + y1) / 2, w / 2, h / 2, 0, 354, 60)
    if kind in ('ZL', 'ZR'): p = [(x0, y1)] + arc(x0 + .52 * w, y0 + .62 * h, .46 * w, .60 * h, 186, 262, 12) + [(x0 + .80 * w, y0), (x1, y1)]
    else: r = min(.42 * h, .3 * w); p = [(x0, y1)] + arc(x0 + r, y0 + r, r, r, 180, 270, 10) + [(x1, y0), (x1, y1)]
    return p if kind in ('L', 'ZL') else [(x0 + x1 - x, y) for x, y in p][::-1]
def turned(m, deg, shear=0):
    if shear: w, h = m.size; m = m.transform(m.size, Image.AFFINE, (1, shear, -shear * h / 2, 0, 1, 0), Image.BICUBIC)
    return m.rotate(deg, Image.BICUBIC) if deg else m
def glyph(sz, g, c, h, wide, italic=0, tilt=0):   # a letter of the height h, or a sign, around c, no wider than wide
    m = blank(sz); d = ImageDraw.Draw(m); cx, cy = c[0] * S, c[1] * S; k = h * S
    def seg(p, w): d.line(p, 255, round(w), 'curve'); [d.ellipse([x - w / 2, y - w / 2, x + w / 2, y + w / 2], 255) for x, y in p]
    if len(g) <= 2:
        f = ImageFont.truetype(FONT, 400); b = f.getbbox(g); big = Image.new('L', (b[2] - b[0], b[3] - b[1])); ImageDraw.Draw(big).text((-b[0], -b[1]), g, 255, f)
        w = min(big.width * k / big.height, wide * S); t = big.resize((max(1, round(w)), max(1, round(k))), Image.LANCZOS); m.paste(t, (round(cx - t.width / 2), round(cy - t.height / 2)))
        return turned_at(m, cx, cy, tilt, italic)
    r = k * .56; w = k * .17
    if g == 'cross': a = r * .74; seg([(cx - a, cy - a), (cx + a, cy + a)], w); seg([(cx - a, cy + a), (cx + a, cy - a)], w)
    elif g == 'circle': a = r * .86; d.ellipse([cx - a - w / 2, cy - a - w / 2, cx + a + w / 2, cy + a + w / 2], 255); d.ellipse([cx - a + w / 2, cy - a + w / 2, cx + a - w / 2, cy + a - w / 2], 0)
    elif g == 'square': a = r * .74; seg([(cx - a, cy - a), (cx + a, cy - a), (cx + a, cy + a), (cx - a, cy + a), (cx - a, cy - a), (cx, cy - a)], w)
    elif g == 'triangle': y = cy + r * .10; p = [(cx, y - r * .95), (cx + r * .92, y + r * .62), (cx - r * .92, y + r * .62)]; seg(p + p[:1] + [((p[0][0] + p[1][0]) / 2, (p[0][1] + p[1][1]) / 2)], w)
    elif g == 'menu': [seg([(cx - r * .72, cy + y * r), (cx + r * .72, cy + y * r)], w * .95) for y in (-.56, 0, .56)]
    elif g == 'view':   # two windows, one behind the other
        a = r * .95; w *= .72; q = lambda x, y: [(x, y), (x + a, y), (x + a, y + a * .82), (x, y + a * .82), (x, y), (x + a / 2, y)]; seg(q(cx - a * .82, cy - a * .72), w); x, y = cx - a * .20, cy - a * .12
        d.rectangle([x - w * 1.4, y - w * 1.4, x + a + w * 1.4, y + a * .82 + w * 1.4], 0); seg(q(x, y), w)
    elif g == 'create': [seg([(cx + np.sin(t) * r * 1.0, cy + r * 1.05 - np.cos(t) * r * 1.0), (cx + np.sin(t) * r * 1.75, cy + r * 1.05 - np.cos(t) * r * 1.75)], w * .95) for t in (-.62, 0, .62)]
    return turned_at(m, cx, cy, tilt, italic / 2 if g in ('cross', 'square', 'triangle') else 0)
def turned_at(m, cx, cy, deg, shear):
    if shear: m = m.transform(m.size, Image.AFFINE, (1, shear, -shear * cy, 0, 1, 0), Image.BICUBIC)
    return m.rotate(deg, Image.BICUBIC, center=(cx, cy)) if deg else m
def swell(m, r): return m.filter(ImageFilter.GaussianBlur(r * S * .62)).point(lambda v: min(255, max(0, (v - 26) * 12)))   # round corners, unlike MaxFilter

def paint(sz, layers, base):   # layers: (mask, colour), the lowest first. Transparent texels keep the lowest one's colour, so that filtering brings no other in
    a = np.zeros((sz[1] * S, sz[0] * S)); c = np.empty((sz[1] * S, sz[0] * S, 3)); c[:] = base
    for m, col in layers: k = np.asarray(m, float) / 255; c = c * (1 - k[..., None]) + np.asarray(col, float) * k[..., None]; a = a + k - a * k
    f = lambda x: x.reshape(sz[1], S, sz[0], S, -1).mean((1, 3)); al = f(a)[..., 0]; pm = f(c * a[..., None]); col = np.where(al[..., None] > 1e-3, pm / np.maximum(al[..., None], 1e-3), base)
    return np.dstack([col, al * 255]).round().clip(0, 255).astype(np.uint8)

# ---- what stands where: sprite: (button, look). ink: the box of the game's own picture in the cell
def button(sz, ink, what, g, ring=3.4, out=4.2, edge=(60, 60, 60), rim=WHITE, fill=NAVY, ink_col=WHITE, size=.37, tilt=0, drop=0):
    kind = what if what in ('L', 'R', 'ZL', 'ZR') else 'disc'; x0, y0, x1, y1 = ink; k = ring + out; y1 -= drop; box = (x0 + k, y0 + k, x1 - k, y1 - k)
    if tilt: w, h = tilt[1:]; c = ((x0 + x1) / 2, (y0 + y1) / 2); box = (c[0] - w / 2, c[1] - h / 2, c[0] + w / 2, c[1] + h / 2)
    p = outline(kind, box); deg = tilt[0] if tilt else 0; c = ((box[0] + box[2]) / 2, (box[1] + box[3]) / 2); L = []
    if deg: t = np.radians(-deg); p = [(c[0] + (x - c[0]) * np.cos(t) - (y - c[1]) * np.sin(t), c[1] + (x - c[0]) * np.sin(t) + (y - c[1]) * np.cos(t)) for x, y in p]
    if drop: L.append((ImageChops.offset(grown(sz, p, k), 0, round(drop * S)), edge))
    if out: L.append((grown(sz, p, k), edge))
    if ring: L.append((grown(sz, p, ring), rim))
    h = (y1 - y0) * size; L += [(grown(sz, p, 0), fill), (glyph(sz, g, (c[0], c[1] + (.03 * h if kind[0] == 'Z' else 0)), h, (box[2] - box[0]) * (.74 if kind[0] == 'Z' else .9), 0, deg), ink_col)]
    return paint(sz, L, edge if out or drop else rim if ring else fill)
def ringed(sz, ink, what, g, ring=3.2, size=.62, italic=.2):   # a large slanted letter in a thin ring, nothing behind it
    x0, y0, x1, y1 = ink; p = outline('disc', (x0 + ring, y0 + ring, x1 - ring, y1 - ring)); m = ImageChops.subtract(grown(sz, p, ring), grown(sz, p, 0)); c = ((x0 + x1) / 2, (y0 + y1) / 2)
    return paint(sz, [(m, WHITE), (glyph(sz, g, c, (y1 - y0) * size, (x1 - x0) * .56, italic), WHITE)], WHITE)
def letters(sz, ink, what, g, line=3, tilt=0, hollow=0, italic=.2):   # large slanted letters
    x0, y0, x1, y1 = ink; w, h = x1 - x0, y1 - y0; c = ((x0 + x1) / 2, (y0 + y1) / 2); w = min(w * 1.25, 2 * min(c[0], sz[0] - c[0]) - 2)
    m = glyph(sz, g, c, (h - 2 * line) * (.72 if tilt else .8), w - 2 * line - .2 * h * .8, italic, tilt)
    if hollow: return paint(sz, [(ImageChops.subtract(swell(m, 1.0), m.filter(ImageFilter.MinFilter(9))), WHITE)], WHITE)
    return paint(sz, [(swell(m, line), (0, 0, 0)), (m, WHITE)], (0, 0, 0))
def disc(sz, ink, what, g, ring=0, out=4.2, edge=(60, 60, 60)): x0, y0, x1, y1 = ink; p = outline('disc', (x0 + out, y0 + out, x1 - out, y1 - out)); return paint(sz, [(grown(sz, p, out), edge), (grown(sz, p, 0), WHITE)], edge)   # what a pressed one flashes with
def glow(sz, ink, what, g):
    c = ((ink[0] + ink[2]) / 2, (ink[1] + ink[3]) / 2); m = ImageChops.lighter(grown(sz, outline('disc', (c[0] - 18, c[1] - 18, c[0] + 18, c[1] + 18)), 2), blank(sz)); f = m.filter(ImageFilter.GaussianBlur(4.5 * S)).point(lambda v: round(v * .75))
    return paint(sz, [(f, WHITE), (glyph(sz, g, c, 21, 26), WHITE)], WHITE)

DARK = dict(edge=(0, 0, 0)); PLAIN = dict(ring=0, out=0, size=.55); BARE = dict(ring=4, out=0, size=.46); WIDE = dict(size=.4)
def small(edge, first): return {8: ('Y', button, edge), 9: ('X', button, edge), 10: ('B', button, edge), 11: ('A', button, edge), 0: ('L', button, dict(edge, **WIDE)), 1: ('ZL', button, dict(edge, **WIDE)), 12: ('R', button, dict(edge, **WIDE)), 13: ('ZR', button, dict(edge, **WIDE)), 15: ('+', button, edge), 14: ('-', button, edge)} | first
TILES = {
    '00': small({}, {48: ('A', disc, {}), 50: ('A', disc, {}), 49: ('+', button, PLAIN), 47: ('Y', button, PLAIN), 203: ('+', ringed, dict(ring=2, size=.5, italic=0)), 204: ('+', glow, {}), 207: ('B', button, BARE), 208: ('A', button, BARE), 211: ('B', ringed, {}), 212: ('A', ringed, {}),
                     216: ('B', ringed, {}), 217: ('A', ringed, {}), 220: ('B', ringed, {}), 221: ('A', ringed, {}), 224: ('B', button, dict(ring=5, out=3.5, edge=(0, 0, 0), fill=(30, 30, 30), size=.46)), 225: ('A', button, dict(ring=5, out=3.5, edge=(0, 0, 0), fill=(30, 30, 30), size=.46))}),
    'battle': small(DARK, {216: ('-', button, dict(ring=3, out=0, rim=GREEN, fill=(36, 36, 36), size=.5)), 217: ('-', button, dict(ring=3, out=0, rim=GREEN, fill=(36, 36, 36), ink_col=(150, 150, 150), size=.5)), 203: ('-', button, dict(ring=4.5, out=0, edge=(0, 0, 0), size=.5, drop=4)),
                           218: ('L', letters, dict(hollow=1)), 219: ('R', letters, dict(hollow=1)), 204: ('Y', button, BARE), 205: ('X', button, BARE), 206: ('B', button, BARE), 207: ('A', button, BARE), 208: ('ZL', button, dict(ring=3.2, out=2, edge=(0, 0, 0), size=.42, drop=4)),
                           209: ('ZR', button, dict(ring=3.2, out=2, edge=(0, 0, 0), size=.42)), 230: ('B', ringed, dict(ring=4.5)), 231: ('A', ringed, dict(ring=4.5)), 212: ('L', letters, {}), 213: ('R', letters, {}), 226: ('B', ringed, dict(ring=4.5)), 227: ('A', ringed, dict(ring=4.5)),
                           222: ('B', ringed, dict(ring=4)), 223: ('A', ringed, dict(ring=4))}),
    'camp': small({}, {222: ('X', button, BARE), 203: ('L', letters, dict(tilt=12)), 204: ('R', letters, dict(tilt=12)), 207: ('L', letters, dict(tilt=12)), 208: ('R', letters, dict(tilt=12)), 218: ('L', letters, {}), 219: ('R', letters, {}),
                       52: ('ZL', button, dict(ring=3.6, out=2.6, edge=(56, 66, 84), size=.34, tilt=(13, 52, 34))), 53: ('ZR', button, dict(ring=3.6, out=2.6, edge=(56, 66, 84), size=.34, tilt=(9, 52, 34)))}),
    'facility': {10: ('B', button, dict(ring=0, out=4, size=.46)), 11: ('A', button, dict(ring=0, out=4, size=.46)), 8: ('Y', button, dict(ring=0, out=4, size=.46)), 9: ('X', button, dict(ring=0, out=4, size=.46)), 207: ('L', button, dict(ring=3, out=0, rim=CYAN, size=.52)),
                 208: ('R', button, dict(ring=3, out=0, rim=CYAN, size=.52)), 212: ('L', button, dict(ring=0, out=0, fill=WHITE, ink_col=NAVY, size=.6)), 213: ('R', button, dict(ring=0, out=0, fill=WHITE, ink_col=NAVY, size=.6)), 203: ('L', button, dict(ring=0, out=0, fill=WHITE, ink_col=NAVY, size=.6)),
                 204: ('R', button, dict(ring=0, out=0, fill=WHITE, ink_col=NAVY, size=.6)), 209: ('X', button, dict(ring=2.4, out=0, rim=CYAN, size=.5)), 252: ('ZR', button, dict(ring=2.4, out=0, rim=CYAN, size=.5))}}

# ---- BC7, the modes one line of colours is enough for: 6 (colour and opacity together), 5 and 4 (opacity apart). Every block takes the one closest to it
W2, W3, W4 = (np.array(w) / 64 for w in ([0, 21, 43, 64], [0, 9, 18, 27, 37, 46, 55, 64], [0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64]))
def line(px, wt, W, q):   # px n,16,c; wt n,16. The ends (quantized by q) and each texel's step
    s = wt.sum(1, keepdims=True); mu = (px * wt[..., None]).sum(1) / s; d = px - mu[:, None]; cov = np.einsum('nk,nki,nkj->nij', wt, d, d) + 1e-6 * np.eye(px.shape[2]); ax = np.linalg.eigh(cov)[1][:, :, -1]
    t = np.einsum('nki,ni->nk', d, ax); vis = wt > .3; lo, hi = np.where(vis, t, 1e9).min(1), np.where(vis, t, -1e9).max(1); no = lo > hi; lo[no] = hi[no] = 0; best = None
    e0, e1 = mu + ax * lo[:, None], mu + ax * hi[:, None]
    for _ in range(4):
        (c0, v0), (c1, v1) = q(e0), q(e1); pal = v0[:, None] * (1 - W[None, :, None]) + v1[:, None] * W[None, :, None]; pal = np.floor(pal + .5); err = ((px[:, :, None] - pal[:, None]) ** 2).sum(3); ix = err.argmin(2); e = (err.min(2) * wt).sum(1)
        if best is None: best = [c0.copy(), c1.copy(), ix.copy(), e.copy()]
        else: b = e < best[3]; best[0][b], best[1][b], best[2][b], best[3][b] = c0[b], c1[b], ix[b], e[b]
        a = W[ix]; A = (wt * (1 - a) ** 2).sum(1); B = (wt * a * (1 - a)).sum(1); C = (wt * a * a).sum(1); X = (px * (wt * (1 - a))[..., None]).sum(1); Y = (px * (wt * a)[..., None]).sum(1); det = A * C - B * B; g = det > 1e-3; k = np.where(g, det, 1)[:, None]
        e0 = np.where(g[:, None], ((X * C[:, None] - Y * B[:, None]) / k), e0).clip(0, 255); e1 = np.where(g[:, None], ((Y * A[:, None] - X * B[:, None]) / k), e1).clip(0, 255)
    return best
def bits(n):
    def f(v): c = (v * ((1 << n) - 1) / 255).round().clip(0, (1 << n) - 1).astype(int); x = c << (8 - n); return c, (x | x >> n).astype(float)
    return f
def seven_p(v):   # seven bits each and one for all four
    out = []
    for p in (0, 1): c = ((v - p) / 2).round().clip(0, 127).astype(int); out.append((c, (c * 2 + p).astype(float), p))
    e = [((v - o[1]) ** 2).sum(1) for o in out]; k = (e[1] < e[0])[:, None]; return np.concatenate([np.where(k, out[1][0], out[0][0]), k.astype(int)], 1), np.where(k, out[1][1], out[0][1])
def pack(fields):   # (values, bits) from the lowest bit up
    n = len(fields[0][0]); r = [0] * n; at = 0
    for v, b in fields:
        for i, x in enumerate(v): r[i] |= int(x) << at
        at += b
    assert at == 128, at; return [x.to_bytes(16, 'little') for x in r]
def index(ix, b, c0, c1):   # the first texel's top bit is not stored: the ends change places where it is set
    f = ix[:, 0] >> (b - 1) == 1; ix = np.where(f[:, None], (1 << b) - 1 - ix, ix); a, z = np.where(f[:, None], c1, c0), np.where(f[:, None], c0, c1); return a, z, [(ix[:, k], b - (k == 0)) for k in range(16)]
def encode(B):   # n,16,4 of uint8
    B = B.astype(float); n = len(B); al = B[..., 3] / 255; wc = .04 + .96 * al; one = np.full(n, 1); zero = np.zeros(n, int); un = np.ones((n, 16))
    w6 = np.sqrt(wc); a, z, ix, _ = line(B, w6, W4, seven_p); a, z, t6 = index(ix, 4, a, z)
    m6 = pack([(one * 64, 7)] + [(e[:, c], 7) for c in range(4) for e in (a, z)] + [(a[:, 4], 1), (z[:, 4], 1)] + t6); out = [m6]
    def apart(mode, cb, ab, ci, ai, head):
        W = {2: W2, 3: W3}; a, z, ix, _ = line(B[..., :3], wc, W[ci], bits(cb)); a, z, ti = index(ix, ci, a, z); p, r, jx, _ = line(B[..., 3:], un, W[ai], bits(ab)); p, r, tj = index(jx, ai, p, r)
        return pack(head + [(e[:, c], cb) for c in range(3) for e in (a, z)] + [(p[:, 0], ab), (r[:, 0], ab)] + (ti + tj if ci <= ai else tj + ti))
    out += [apart(5, 7, 8, 2, 2, [(one * 32, 6), (zero, 2)]), apart(4, 5, 6, 2, 3, [(one * 16, 5), (zero, 2), (zero, 1)]), apart(4, 5, 6, 3, 2, [(one * 16, 5), (zero, 2), (one, 1)])]
    err = []
    for o in out: d = decode(b''.join(o), n); err.append((((d[..., :3] - B[..., :3]) ** 2).sum(2) * wc + (d[..., 3] - B[..., 3]) ** 2 * 1.5).sum(1))
    k = np.argmin(err, 0); return [out[k[i]][i] for i in range(n)], np.min(err, 0)
def decode(d, n):
    hd = b'DDS ' + struct.pack('<7I44x', 124, 0x81007, 4, 4 * n, 16 * n, 1, 1) + struct.pack('<2I4s5I', 32, 4, b'DX10', 0, 0, 0, 0, 0) + struct.pack('<5I', 0x1000, 0, 0, 0, 0) + struct.pack('<5I', 98, 3, 0, 1, 0); out = np.empty((n, 16, 4))
    import io
    im = np.asarray(Image.open(io.BytesIO(hd + d)).convert('RGBA')).astype(float); return im.reshape(4, n, 4, 4).transpose(1, 0, 2, 3).reshape(n, 16, 4)
DIST = np.array([[(a % 4 - b % 4) ** 2 + (a // 4 - b // 4) ** 2 for b in range(16)] for a in range(16)], float)
def edges(B):   # a texel nothing is seen of takes the colour of the closest one that is seen: filtering mixes it in, and the block has a colour less to hold
    seen = B[..., 3] > 8; k = (DIST[None] + np.where(seen, 0, 1e6)[:, None]).argmin(2); C = np.take_along_axis(B[..., :3], k[..., None], 1); off = ~seen & seen.any(1)[:, None]; B = B.copy(); B[..., :3] = np.where(off[..., None], C, B[..., :3]); B[~seen.any(1)] = 0; return B
def fnv(b):
    h = 0x9e3779b97f4a7c15; M = (1 << 64) - 1
    for v in struct.unpack(f'<{len(b) // 8}Q', b): h = ((h ^ v) * 0xff51afd7ed558ccd) & M; h ^= h >> 32
    return h

def raw(g, path):   # the texture's bytes as the game loads them
    b = g.read(path); import re
    m = [m for m in re.finditer(rb'(PF_\w+)\0', b) if struct.unpack_from('<i', b, m.start() - 4)[0] == len(m[1]) + 1][-1]; assert m[1] == b'PF_BC7'; o = m.end() + 8; _, flags, _, n, at = struct.unpack_from('<IIiiq', b, o); return b[o + 24:o + 24 + n] if flags == 0x48 else g.read(path[:-7] + '.ubulk')[at:at + n]

def sheet(name, root, nso, show):
    g = extract.Game(root, nso); stem = SHEETS[name]; data = b''; worst = far = 0
    tp = f'{DIR}T_UI_{stem}_Button_00_texture.uasset'; own = np.asarray(extract.texture(g, tp).convert('RGBA')); H, W = own.shape[:2]; spr = extract.Package(g.read(f'{DIR}SPR_UI_{stem}_Button.uasset')).asset()['SprDatas'][0]['SprDatas']
    cells, taken = {}, np.zeros((H, W), bool)
    for i, t in TILES[name].items():
        q = spr[i]; r = [round(q['U0'] * W), round(q['V0'] * H), round(q['U1'] * W), round(q['V1'] * H)]; c = own[r[1]:r[3], r[0]:r[2]]; ys, xs = np.where(c[..., 3] > 8); assert len(xs), (name, i, 'is empty'); cells[i] = r, (xs.min(), ys.min(), xs.max() + 1, ys.max() + 1); taken[r[1]:r[3], r[0]:r[2]] = True
    others = np.zeros((H, W), bool)
    for i, q in enumerate(spr):
        if i not in TILES[name]: others[round(q['V0'] * H):round(q['V1'] * H), round(q['U0'] * W):round(q['U1'] * W)] = True
    e = np.pad(taken, 1); taken = taken | (e[:-2, 1:-1] | e[2:, 1:-1] | e[1:-1, :-2] | e[1:-1, 2:]) & (own[..., 3] > 8) & ~others   # the soft edge of some goes a texel past its place
    sheets = []
    for st in STYLES:
        im = np.where(taken[..., None], 0, own).astype(np.uint8)
        for i, (what, fn, kw) in TILES[name].items(): r, ink = cells[i]; im[r[1]:r[3], r[0]:r[2]] = fn((r[2] - r[0], r[3] - r[1]), ink, what, st[what], **kw)
        sheets.append(im)
    blk = lambda a: a.reshape(H // 4, 4, W // 4, 4, -1).transpose(0, 2, 1, 3, 4).reshape(H // 4, W // 4, 16, -1); area = taken & ((own[..., 3] > 8) | np.any([x[..., 3] > 0 for x in sheets], 0)); hit = blk(area).any((2, 3)); free = ~((blk(own)[..., 3] > 8) & ~blk(taken)[..., 0]).any(2)
    for r, _ in cells.values():   # a whole rectangle for each, where nothing else stands in it
        y, x = np.where(blk(area[..., None] & np.pad(np.ones((r[3] - r[1], r[2] - r[0], 1), bool), ((r[1], H - r[3]), (r[0], W - r[2]), (0, 0)))).any((2, 3))); b = np.s_[y.min():y.max() + 1, x.min():x.max() + 1]; hit[b] |= free[b].all()
    mixed = (blk(own)[..., 3] > 8) & ~blk(taken)[..., 0] & hit[..., None]
    assert not mixed.any(), f'{name}: blocks with pixels of other pictures at {np.argwhere(mixed.any(2))[:5].tolist()}'
    rects, left = [], hit.copy()   # the blocks as rectangles that do not overlap
    while left.any():
        y, x = np.argwhere(left)[0]; x1 = x
        while x1 < W // 4 and left[y, x1]: x1 += 1
        y1 = y + 1
        while y1 < H // 4 and left[y1, x:x1].all() and not (x and left[y1, x - 1]) and not (x1 < W // 4 and left[y1, x1]): y1 += 1
        left[y:y1, x:x1] = False; rects.append((x, y, x1 - x, y1 - y))
    n = int(hit.sum()); head = struct.pack('<4IQ', W, H, len(rects), n, fnv(raw(g, tp))); places = b''.join(struct.pack('<4H', *map(int, r)) for r in rects)
    for k, im in enumerate(sheets):
        b = blk(im * taken[..., None]); B = np.concatenate([b[y:y + h, x:x + w].reshape(-1, 16, 4) for x, y, w, h in rects]); u, inv = np.unique(edges(B).reshape(n, -1), axis=0, return_inverse=True); e, err = encode(u.reshape(-1, 16, 4)); data += b''.join(e[j] for j in inv.ravel()); worst = max(worst, float(err.max())); far += int((err[inv.ravel()] > 16 * 24 ** 2).sum())
        if show:
            d = decode(b''.join(e[j] for j in inv.ravel()), n); o = blk(np.where(taken[..., None], 0, own).astype(np.uint8)).copy(); at = 0
            for x, y, w, h in rects: o[y:y + h, x:x + w] = d[at:at + w * h].reshape(h, w, 16, 4); at += w * h
            Image.fromarray(o.reshape(H // 4, W // 4, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(H, W, 4)).save(f'{show}/{name}_{k + 1}.png')
    return head, places, data, worst, f'{name}: {len(TILES[name])} pictures, {len(rects)} places, {n} blocks, {far} of {4 * n} more than 24 off'
def main(root, nso, out, show=None):
    from concurrent.futures import ProcessPoolExecutor
    with ProcessPoolExecutor(len(SHEETS)) as e: r = list(e.map(sheet, SHEETS, *([x] * len(SHEETS) for x in (root, nso, show))))
    with open(out, 'wb') as f: f.write(b'P3RPADS1' + struct.pack('<2I', len(SHEETS), len(STYLES)) + b''.join(x[0] for x in r) + b''.join(x[1] for x in r) + b''.join(x[2] for x in r))
    print(*(x[4] for x in r), sep='\n'); print(os.path.getsize(out), 'bytes, the block furthest off:', round((max(x[3] for x in r) / 16) ** .5, 1), 'of 255 a texel')
if __name__ == '__main__': main(*sys.argv[1:5])
