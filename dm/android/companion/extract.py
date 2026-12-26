#!/usr/bin/env python3
"""The companion screen's art pack, made from the player's own copy of Persona 3 Reload.

  extract.py <RomFS folder or image> <ExeFS/main> <out companion.pack>

The companion draws with the game's own sprites, portraits, fonts, menu positions and texts and nothing else. None of it is in this repository or in the app: this tool takes it out of
the game's archives on the PC, and the pack goes to the device beside the RomFS image. Needs Pillow (BC7 decoding), numpy and lz4.

The pack is a zip: spr/<sheet><number>.png, the pictures (below), font/*.otf, uim/<name>.bin (the menus' water light, 30 frames of triangles), model/* (the Personas in 3D, models.py) and tab/*.tsv.
What the files look like (Unreal 4.27, NVN2 cook): textures are plain rows of BC7 blocks, not block-linear; properties are tagged, so every table reads without a schema; sprite sheets
(SprAsset) are lists of rectangles in UV; help texts are Atlus message files (MSG1, big-endian) in a byte array."""
import io, os, re, struct, sys, zipfile
HERE = os.path.dirname(os.path.abspath(__file__)); DM = os.path.dirname(os.path.dirname(HERE))
sys.path[:0] = [DM + '/gfx/tools', DM + '/tools']
import models, uepak
from PIL import Image

LANG = 'xrd777/Content/L10N/en/Xrd777/'; BASE = 'xrd777/Content/xrd777/'


class Game:
    def __init__(self, romfs, main):
        self.dir = romfs + '/xrd777/Content/Paks/'; self.files = {}; self.paks = {}
        self.key = uepak.Keys([main])(self.dir + 'pakchunk0-Sage.pak')
        for i in range(6):
            t = uepak.Toc(f'{self.dir}pakchunk{i}-Sage.utoc', self.key)
            for c, f in t.names().items(): self.files[f.lower()] = (t, c, f)
    def read(self, path): t, c, _ = self.files[path.lower()]; return t.read(c)
    def has(self, path): return path.lower() in self.files
    def find(self, rx): r = re.compile(rx, re.I); return sorted(f for _, _, f in self.files.values() if r.search(f))
    def loc(self, path): return LANG + path if self.has(LANG + path) else BASE + path   # the English file, else the common one
    def pak(self, n, path):
        if n not in self.paks: self.paks[n] = uepak.Pak(f'{self.dir}pakchunk{n}-Sage.pak', self.key)
        return self.paks[n].read(path)


# ---- packages: names, exports, tagged properties
SCALAR = {'IntProperty': '<i', 'UInt32Property': '<I', 'Int16Property': '<h', 'UInt16Property': '<H', 'Int8Property': '<b', 'ByteProperty': '<B', 'FloatProperty': '<f',
          'DoubleProperty': '<d', 'Int64Property': '<q', 'UInt64Property': '<Q', 'ObjectProperty': '<i'}
NATIVE = {'Vector2D': '<2f', 'Vector': '<3f', 'LinearColor': '<4f', 'Color': '<4B', 'IntPoint': '<2i'}


class Package:
    def __init__(self, b):
        self.b = b; at, n = struct.unpack_from('<2i', b, 24); self.o = at; self.names = []
        while self.o < at + n:
            c, wide = (b[self.o] & 0x7f) << 8 | b[self.o + 1], b[self.o] & 0x80; self.o += 2; m = c * 2 if wide else c
            self.names.append(b[self.o:self.o + m].decode('utf-16-le' if wide else 'latin1')); self.o += m
        _, ea, ba, ga, gs = struct.unpack_from('<5i', b, 40); hdr = struct.unpack_from('<I', b, 20)[0]; k = (ba - ea) // 72
        self.exports = [struct.unpack_from('<Q', b, ea + 72 * i)[0] - hdr + ga + gs for i in range(k)]
    def u(self, f): v = struct.unpack_from(f, self.b, self.o); self.o += struct.calcsize(f); return v[0] if len(v) == 1 else v
    def name(self): i, n = self.u('<2I'); t = self.names[i & 0x3fffffff]; return f'{t}_{n - 1}' if n else t
    def fstr(self):
        n = self.u('<i'); m = -2 * n if n < 0 else n; r = self.b[self.o:self.o + m].decode('utf-16-le' if n < 0 else 'latin1').rstrip('\0'); self.o += m; return r
    def value(self, t, st):
        if t in SCALAR: return self.u(SCALAR[t])
        if t in ('NameProperty', 'EnumProperty'): return self.name()
        if t == 'StrProperty': return self.fstr()
        if t == 'TextProperty':   # flags, history: -1 no key (a flag, then the text), 0 namespace, key and source
            self.o += 4; h = self.u('<b')
            if h == -1: return self.fstr() if self.u('<i') else ''
            if h == 0: self.fstr(); self.fstr(); return self.fstr()
            raise ValueError(f'text history {h}')
        if t == 'StructProperty': return self.u(NATIVE[st]) if st in NATIVE else self.props()
        raise ValueError(t)
    def props(self):
        r = {}
        while (n := self.name()) != 'None':
            t = self.name(); size, idx = self.u('<2i'); st = it = kt = None; v = None
            if t == 'StructProperty': st = self.name(); self.o += 16
            elif t == 'BoolProperty': v = self.u('<B')
            elif t in ('ByteProperty', 'EnumProperty'): st = self.name()
            elif t in ('ArrayProperty', 'SetProperty'): it = self.name()
            elif t == 'MapProperty': kt, it = self.name(), self.name()
            if self.u('<B'): self.o += 16
            end = self.o + size
            if t == 'ByteProperty': v = self.name() if st != 'None' else self.u('<B')
            elif t == 'ArrayProperty':
                c = self.u('<i')
                if it == 'ByteProperty': v = self.b[self.o:self.o + c]
                elif it == 'StructProperty': self.o += 24; es = self.name(); self.o += 17; v = [self.value(it, es) for _ in range(c)]
                else: v = [self.value(it, None) for _ in range(c)]
            elif t == 'MapProperty': self.o += 4; v = {self.value(kt, None): self.value(it, None) for _ in range(self.u('<i'))}
            elif t in SCALAR or t in ('NameProperty', 'EnumProperty', 'StrProperty', 'TextProperty', 'StructProperty'): v = self.value(t, st)
            self.o = end; r[f'{n}[{idx}]' if idx else n] = v
        return r
    def asset(self): self.o = self.exports[-1]; return self.props()
    def rows(self):   # a DataTable's rows
        self.o = self.exports[-1]; self.props(); self.o += 4; return {self.name(): self.props() for _ in range(self.u('<i'))}


# ---- textures
DXGI = {'PF_BC7': (16, 98), 'PF_DXT1': (8, 71), 'PF_DXT5': (16, 77), 'PF_BC4': (8, 80)}


def texture(g, path):
    b = g.read(path)
    for m in reversed(list(re.finditer(rb'(PF_\w+)\0', b))):
        if struct.unpack_from('<i', b, m.start() - 4)[0] == len(m[1]) + 1: break
    else: raise ValueError(f'{path}: no texture data')
    raw = m[1] == b'PF_B8G8R8A8'; size, dx = (64, 0) if raw else DXGI[m[1].decode()]; o = m.end() + 8; _, flags, _, n, at = struct.unpack_from('<IIiiq', b, o); o += 24
    if flags == 0x48: d = b[o:o + n]; o += n                        # in the package
    else: t = g.read(path[:-7] + '.ubulk'); d = t[at:at + n]        # first mip in the bulk file
    w, h = struct.unpack_from('<2i', b, o)
    if raw: return Image.frombytes('RGBA', (w, h), bytes(d[:w * h * 4]), 'raw', 'BGRA')
    bw, bh = (w + 3) // 4, (h + 3) // 4
    hd = b'DDS ' + struct.pack('<7I44x', 124, 0x81007, bh * 4, bw * 4, bw * bh * size, 1, 1) + struct.pack('<2I4s5I', 32, 4, b'DX10', 0, 0, 0, 0, 0) + struct.pack('<5I', 0x1000, 0, 0, 0, 0)
    return Image.open(io.BytesIO(hd + struct.pack('<5I', dx, 3, 0, 1, 0) + d)).convert('RGBA').crop((0, 0, w, h))


# ---- help texts
def messages(b):
    """Atlus MSG1 (big-endian): number -> text; function codes (a lead byte F0-FF with its arguments) left out"""
    n = struct.unpack_from('>I', b, 24)[0]; out = []
    for i in range(n):
        kind, at = struct.unpack_from('>2I', b, 32 + 8 * i); at += 32
        if kind: out.append(''); continue
        pages = struct.unpack_from('>H', b, at + 24)[0]
        if not pages: out.append(''); continue
        o = at + 28 + 4 * pages; size = struct.unpack_from('>I', b, o)[0]; t = b[o + 4:o + 4 + size]; r = bytearray(); k = 0
        while k < len(t):
            c = t[k]
            if c == 0xfe: k += 1; continue                         # announces a code
            if c >= 0xf0: k += 2 + ((c & 0xf) - 1) * 2; continue   # F<n> <function>, then n-1 pairs
            if c: r.append(c)
            k += 1
        out.append(re.sub(r'\s*\n\s*', ' ', r.decode('utf-8', 'replace')).strip())
    return out


def build(g, out):
    z = zipfile.ZipFile(out, 'w', zipfile.ZIP_STORED); count = 0
    def put(name, im, big=0, box=False):
        nonlocal count
        if box: bb = im.getchannel('A').point(lambda v: 255 if v > 8 else 0).getbbox(); im = im.crop(bb) if bb else im
        if big and max(im.size) > big: im.thumbnail((big, big), Image.LANCZOS)
        f = io.BytesIO(); im.save(f, 'PNG'); z.writestr(name + '.png', f.getvalue()); count += 1
    def sheet(tag, path, keep=lambda i: True):
        p = Package(g.read(path)); a = p.asset(); tn = [x for x in p.names if x.startswith('/Game/') and x.rsplit('/', 1)[1].startswith('T_')]
        tex = {i: 'xrd777/Content/' + n[6:] + '.uasset' for i, n in zip(a['mTexArray'], tn)}; ims = {}; cut = {}
        for i, s in enumerate(a['SprDatas'][0]['SprDatas']):
            if s['Width'] < 1 or s['Texture'] not in tex or not keep(i): continue
            if s['Texture'] not in ims: ims[s['Texture']] = texture(g, tex[s['Texture']])
            im = ims[s['Texture']]; W, H = im.size; r = [round(s['U0'] * W), round(s['V0'] * H), round(s['U1'] * W), round(s['V1'] * H)]
            if r[2] > r[0] and r[3] > r[1]: cut[i] = im.crop(r); (tag and put(f'spr/{tag}{i}', cut[i]))
        return cut
    # the menus' sprites; 140-159 are the water splash frames of the title wipe, large and unused here
    sheet('m', g.loc('UI/Camp/Root/Texture/SPR_UI_Camp.uasset'), lambda i: i < 1000 and not 140 <= i < 160)
    sheet('f', g.loc('UI/PartyPanel/SPR_UI_Field_PartyPanel.uasset')); sheet('h', g.loc('UI/PartyPanel/SPR_UI_Camp_PartyPanel.uasset'))
    sheet('i', g.find(r'L10N/en/Xrd777/UI/common/ItemIcon/.*SPR_UI_ItemIcon_00\.uasset|Content/xrd777/UI/common/ItemIcon/.*SPR_UI_ItemIcon_00\.uasset')[0])
    # a battle: the command menu's words, ailments, boosts and prompts, and the party panel's faces (20 numbers each from 80: well, hurt, .. 5 frozen, 6 down)
    sheet('b', g.loc('Battle/UI/Sprite/SPR_UI_Battle.uasset'), lambda i: i in (62, 97, 200, 255, 256, 257, 278, 282) or 114 <= i <= 119 or i == 125 or 261 <= i <= 276 or 285 <= i <= 287 or 289 <= i <= 291)
    sheet('p', g.loc('UI/PartyPanel/SPR_UI_Battle_PartyPanel.uasset'), lambda i: 80 <= i < 280 and i % 20 in (0, 1, 5, 6))
    # Tartarus: the minimap's icons and place names, the terminal's lettering, its Dark Hour sky and tower, and every kind of room as the minimap draws it (1 pixel = 1 / 0.065 units)
    sheet('mi', g.loc('UI/MiniMap/SPR_UI_MiniMap_Icon_01.uasset')); sheet('mj', g.loc('UI/MiniMap/SPR_UI_MiniMap_Icon_00.uasset'), lambda i: i == 0 or i >= 36)
    sheet('w', g.loc('UI/MiniMap/SPR_UI_MiniMap_Place_00.uasset'), lambda i: 14 <= i <= 18); sheet('w', 'xrd777/Content/L10N/en/Astrea/UI/MiniMap/SPR_UI_MiniMap_Place_00.uasset', lambda i: i == 19)
    sheet('t', g.loc('UI/TartarusMap/Texture/SPR_UI_TartarusMap_00.uasset'))
    # the words MAP and HOME, from the letters of the minimap's SELECT MAP and SHORTCUT
    k = sheet('', g.loc('UI/MiniMap/SPR_UI_MiniMap_00.uasset'), lambda i: i in (17, 38)); sel, cut = k[17], k[38]; w = sel.crop((362, 0, 558, sel.height)); row = [w.getpixel((x, w.getbbox()[1] + 6))[3] > 90 for x in range(w.width)]
    runs = [x for x in range(1, w.width) if row[x] != row[x - 1]]; m = w.crop((0, 0, runs[1] if runs[1] > 50 else runs[3], w.height)); home = Image.new('RGBA', (300, sel.height)); x = 0
    for l in (cut.crop((145, 0, 206, cut.height)), cut.crop((206, 0, 274, cut.height)), m, sel.crop((74, 0, 128, sel.height))): l = l.crop(l.getbbox()); home.paste(l, (x, (100 - l.height) // 2)); x += l.width + 3
    put('spr/map', w, 0, True); put('spr/home', home, 0, True)
    for n in ('Tower_00', 'Tower_01', 'Tower_02', 'Moon_00', 'Cloud_00', 'Cloud_01', 'Sky_01'): put('bg/' + n.lower(), texture(g, g.loc(f'UI/TartarusMap/Texture/T_UI_TartarusMapBG_{n}_texture.uasset')), 1000)
    for f in g.find(r'UI/MiniMap/BG/Tartarus/\d+/T_BP_DPART_\w+\.uasset'): put('map/' + f.rsplit('DPART_', 1)[1][:-7], texture(g, f))
    for f in g.find(r'UI/MiniMap/BG/AbyssOfTime/\d+/T_BP_DPART_\w+\.uasset'): put('map/x' + f.split('/')[-2] + '_' + f.rsplit('DPART_', 1)[1][:-7], texture(g, f))
    # the places with a drawn map of their own (the entrance hall, the blocks' fixed floors, where the full moon leads, Episode Aigis' halls), as the game's own minimap has them: the picture's middle lies
    # at an offset in the game's units, its icons (sprite as in second.c, 200 the Velvet Room) in pixels from there. An icon with a flag of the story is left out: only the game knows whether it shows
    put('spr/mi200', texture(g, g.loc('UI/MiniMap/T_UI_MiniMap_Icon_02.uasset'))); table = lambda f: Package(g.read(f)).asset().get('Data', []); maps = {}; far = {}; icons = {}
    for f in g.find(r'UI/Tables/MiniMap/MiniMapOffsetDataAsset\.uasset'): far.update({r['FieldID']: (r['OffsetX'], r['OffsetY']) for r in table(f)})
    for f in g.find(r'UI/Tables/MiniMapIcon/DatMiniMapIcon_[234]\d\d_\d+_\d+\.uasset'):
        icons[f[-18:-7]] = [':'.join(str(round(v)) for v in ({0: 100, 1: 0, 10: 196}[r['SprType']] + r['SprNo'], r['X'], r['Y'], r['DegreeAngle'])) for r in table(f) if r['SprType'] in (0, 1, 10) and not r['VisibleFlag'] and not r['DisableFlag'] and abs(r['X']) < 9999]
    for f in g.find(r'UI/MiniMap/BG/F[234]\d\d/T_UI_MiniMap_F\d+_\d+_\d+_BG\.uasset'):
        im, k = texture(g, f), f[-21:-10]; bb = im.getchannel('A').point(lambda v: 255 if v > 8 else 0).getbbox(); w, h = im.size
        if bb: put('map/F' + k, im); maps[k] = (k, *far.get(k, (0, 0)), bb[0] - w // 2, bb[1] - h // 2, bb[2] - w // 2, bb[3] - h // 2, *icons.get(k, []))
    # portraits: the status screen's characters with their colour shadow and eye strip, the social links' people, the personas' silhouettes, the arcana mottos
    for f in g.find(r'Content/Xrd777/UI/Camp/Status/Textures/T_UI_Camp_Status_Character_\w+\.uasset'):
        k = re.search(r'Character_(Glass_|Shadow_)?0*(\d+)', f); put('pc/' + {None: 'c', 'Glass_': 'g', 'Shadow_': 's'}[k[1]] + k[2], texture(g, f), 1000, k[1] != 'Glass_')
    for f in g.find(r'Content/Xrd777/UI/Camp/Commu/Textures/T_UI_Camp_Commu_Bustup_\d+\.uasset'): put('link/' + f[-11:-7], texture(g, f), 1000, True)
    for f in g.find(r'Content/Xrd777/Battle/UI/Texture/Persona/T_UI_Battle_Persona_\d+_1\.uasset'): put('ps/' + re.search(r'_(\d+)_1\.', f)[1], texture(g, f), 800, True)
    for f in g.find(r'Content/Xrd777/UI/Camp/Persona/Textures/T_Camp_ArcanaWord_\d+\.uasset'): put('word/' + str(int(f[-10:-7])), texture(g, f), 0, True)
    # water light: per frame vertex count, index count, int16 x and y in half pixels, uint16 indices
    for name, d in (('top', 'Root/Uim/UIM_UI_Camp_Top'), ('link', 'Commu/Uim/UIM_UI_Camp_Commu'), ('persona', 'Persona/Uim/UIM_UI_Camp_PersonaStatus'), ('status', 'Status/Uim/UIM_UI_Camp_Status'), ('item', 'Item/Uim/UIM_UI_Camp_Item'), ('skill', 'Skill/Uim/UIM_UI_Camp_Skill')):
        for ab in 'ab':
            o = bytearray()
            for k in range(30):
                u = Package(g.read(g.find(re.escape(d + f'_WaterLight_{ab}_{k:02d}.uasset'))[0])).asset()['UimData']; I = u['Indices']; V = u['p2DGeomVertex'][:max(I) + 1]
                o += struct.pack('<2H', len(V), len(I)) + b''.join(struct.pack('<2h', *(max(-32768, min(32767, round(v[c] * 2))) for c in 'xy')) for v in V) + struct.pack(f'<{len(I)}H', *I)
            z.writestr(f'uim/{name}_{ab}.bin', bytes(o), zipfile.ZIP_DEFLATED)
    z.writestr('font/text.otf', g.pak(1, 'Font/Amrys-Medium.ufont')); z.writestr('font/bold.otf', g.pak(0, 'xrd777/Content/Xrd777/Font/Font_FOT-SkipStd-E.ufont'))
    def tsv(name, rows): z.writestr(f'tab/{name}.tsv', ''.join('\t'.join(str(c).replace('\t', ' ') for c in r) + '\n' for r in rows).encode(), zipfile.ZIP_DEFLATED)
    data = lambda p: Package(g.read(g.loc(p + '.uasset'))).asset()['Data']; helps = lambda p: messages(bytes(c & 255 for c in Package(g.read(g.loc(f'Help/BMD_{p}Help.uasset'))).asset()['mBuf']))
    arr = lambda d, k, n: [d[k]] + [d[f'{k}[{i}]'] for i in range(1, n)]; used = lambda s: s and s not in ('未使用', 'Unused')
    tsv('layout', [(k, v['X'], v['Y'], v['Angle'], v['Scale']) for f in ('CampRoot', 'CampOthers', 'PersonaStatus') for k, v in Package(g.read(g.loc(f'UI/Camp/Layout/DT_UILayout_{f}.uasset'))).rows().items()])
    tsv('place', [maps[k] for k in sorted(maps)])
    tsv('cursor', [(k, *(v[c] for c in ('X0', 'Y0', 'X1', 'Y1', 'X2', 'Y2'))) for k, v in Package(g.read(g.loc('UI/Camp/Layout/DT_UITriangularCursor_CampRoot.uasset'))).rows().items()])
    pn, pd, pa, pg = data('Blueprints/Common/Names/DatPersonaNameDataAsset'), data('Battle/Tables/DatPersonaDataAsset'), data('Battle/Tables/DatPersonaAffinityDataAsset'), data('Battle/Tables/DatPersonaGrowthDataAsset')
    tsv('persona', [(i, n['Name'], d['race'], d['level'], *arr(d, 'params', 5), *arr(a, 'attr', 9)) for i, (n, d, a) in enumerate(zip(pn, pd, pa)) if used(n['Name'])])
    sn, sd, sk, sh = data('Blueprints/Common/Names/DatSkillNameDataAsset'), data('Battle/Tables/DatSkillDataAsset'), data('Battle/Tables/DatSkillNormalDataAsset'), helps('Skill')
    tsv('skill', [(i, n, sd[i]['attr'], sd[i]['type'], *((sk[i][k] for k in ('use', 'costtype', 'cost', 'hptype', 'hpn', 'targettype', 'targetarea')) if i < len(sk) else (0,) * 7), sh[i] if i < len(sh) else '') for i, n in enumerate(sn) if used(n)])
    cn, cd, ch = data('UI/Tables/DatItemCommonNameDataAsset'), data('UI/Tables/DatItemCommonDataAsset'), helps('ItemCommon')
    tsv('item', [(i, n, cd[i]['SortNum'], cd[i]['ItemType'], cd[i]['UsePlaceID'], cd[i]['HP'], cd[i]['SP'], cd[i]['SkillID'], ch[i] if i < len(ch) else '') for i, n in enumerate(cn) if used(n) and used(ch[i])])
    tsv('player', [(p['mPlayerID'], p['mName']) for p in data('Blueprints/Common/Names/DatPlayerFirstNameDataAsset') if used(p['mName'])])
    tsv('enemy', [(i, n['Name']) for i, n in enumerate(data('Blueprints/Common/Names/DatEnemyNameDataAsset')) if used(n['Name'])])
    tsv('link', [(i, r['Race'], r['Community']) for i, r in enumerate(data('Blueprints/Common/Names/DatRaceDataAsset')) if used(r['Race'])])
    tsv('growth', [(i, *(f"{s['level']}:{s['skillId']}" for k, s in d.items() if k.startswith('skillEvent') and s['skillId'])) for i, d in enumerate(pg)])
    tsv('model', models.pack(g, Package, texture, lambda n, b: z.writestr(n, b, zipfile.ZIP_DEFLATED if n.endswith('.bin') else zipfile.ZIP_STORED)))
    z.close(); print(f'{out}: {count} pictures, {os.path.getsize(out) / 1e6:.1f} MB')


if __name__ == '__main__':
    if len(sys.argv) != 4: sys.exit(__doc__)
    build(Game(sys.argv[1].rstrip('/\\'), sys.argv[2]), sys.argv[3])
