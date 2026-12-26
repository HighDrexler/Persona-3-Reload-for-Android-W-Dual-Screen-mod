// The second screen's art from the player's own copy, on the device: companion/extract.py in C#, which stays the reference (check.py art compares the two packs). The index (companion/art_index.py) names the files
// extract.py reads and nothing else, so a search here finds no more than the files that were chosen there.
using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

sealed class Files
{
    readonly Store _s; readonly Dictionary<string, (int chunk, int size, string name)> _f = new();
    public Files(Store s)
    {
        _s = s; int o = 0; for (int i = 0; i < s.Chunks; i++) { int n = Store.U32(s.Tail, o), l = BinaryPrimitives.ReadUInt16LittleEndian(s.Tail.AsSpan(o + 4)); string name = Encoding.UTF8.GetString(s.Tail, o + 6, l); _f[name.ToLowerInvariant()] = (i, n, name); o += 6 + l; }
    }
    public bool Has(string p) => _f.ContainsKey(p.ToLowerInvariant());
    public byte[] Read(string p) => _f.TryGetValue(p.ToLowerInvariant(), out var f) ? _s.Read(f.chunk, 0, f.size, new()) : throw new FileNotFoundException(p);
    public string[] Find(string rx) { var r = new Regex(rx, RegexOptions.IgnoreCase | RegexOptions.CultureInvariant); return _f.Values.Select(f => f.name).Where(n => r.IsMatch(n)).OrderBy(n => n, StringComparer.Ordinal).ToArray(); }
    public string Loc(string p) => Has("xrd777/Content/L10N/en/Xrd777/" + p) ? "xrd777/Content/L10N/en/Xrd777/" + p : "xrd777/Content/xrd777/" + p;
}

/// A cooked package: names, exports, tagged properties. Values: long, double, string, byte[], List, Dictionary (a struct by name, a map by value)
sealed class Package
{
    public readonly byte[] B; public int O; public readonly List<string> Names = new(); public readonly int[] Exports;
    static readonly Encoding Latin = Encoding.Latin1;
    public Package(byte[] b)
    {
        B = b; int at = Store.U32(b, 24), n = Store.U32(b, 28); O = at;
        while (O < at + n) { int c = (b[O] & 0x7f) << 8 | b[O + 1]; bool wide = (b[O] & 0x80) != 0; O += 2; int m = wide ? 2 * c : c; Names.Add((wide ? Encoding.Unicode : Latin).GetString(b, O, m)); O += m; }
        int ea = Store.U32(b, 44), ba = Store.U32(b, 48), ga = Store.U32(b, 52), gs = Store.U32(b, 56), hdr = Store.U32(b, 20);
        Exports = Enumerable.Range(0, (ba - ea) / 72).Select(i => (int)(BinaryPrimitives.ReadInt64LittleEndian(b.AsSpan(ea + 72 * i)) - hdr + ga + gs)).ToArray();
    }
    public int I32() { O += 4; return Store.U32(B, O - 4); }
    public uint U32() => (uint)I32();
    public int U16() { O += 2; return B[O - 2] | B[O - 1] << 8; }
    public float F32() { O += 4; return BitConverter.ToSingle(B, O - 4); }
    public string Name() { int i = I32(); uint n = U32(); string t = Names[i & 0x3fffffff]; return n != 0 ? t + "_" + (n - 1) : t; }
    public string Str() { int n = I32(), m = n < 0 ? -2 * n : n; string r = (n < 0 ? Encoding.Unicode : Latin).GetString(B, O, m).TrimEnd('\0'); O += m; return r; }

    static bool Scalar(string t) => t is "IntProperty" or "UInt32Property" or "Int16Property" or "UInt16Property" or "Int8Property" or "ByteProperty" or "FloatProperty" or "DoubleProperty" or "Int64Property" or "UInt64Property" or "ObjectProperty";
    object Value(string t, string st)
    {
        switch (t)
        {
            case "IntProperty" or "ObjectProperty": return (long)I32();
            case "UInt32Property": return (long)U32();
            case "Int16Property": return (long)(short)U16();
            case "UInt16Property": return (long)U16();
            case "Int8Property": return (long)(sbyte)B[O++];
            case "ByteProperty": return (long)B[O++];
            case "FloatProperty": return (double)F32();
            case "DoubleProperty": O += 8; return BitConverter.ToDouble(B, O - 8);
            case "Int64Property" or "UInt64Property": O += 8; return BitConverter.ToInt64(B, O - 8);
            case "NameProperty" or "EnumProperty": return Name();
            case "StrProperty": return Str();
            case "TextProperty":
                O += 4; sbyte h = (sbyte)B[O++]; if (h == -1) return I32() != 0 ? Str() : ""; if (h != 0) throw new InvalidDataException("a text of an unknown kind"); Str(); Str(); return Str();
            case "StructProperty":
                int n = st switch { "Vector2D" => 2, "Vector" => 3, "LinearColor" => 4, _ => 0 }; if (n > 0) return Enumerable.Range(0, n).Select(_ => (object)(double)F32()).ToList();
                if (st is "Color" or "IntPoint") { O += st == "Color" ? 4 : 8; return null; }
                return Props();
            default: throw new InvalidDataException("a property of an unknown kind: " + t);
        }
    }
    public Dictionary<string, object> Props(bool skip = false)
    {
        var r = new Dictionary<string, object>();
        for (string n; (n = Name()) != "None";)
        {
            string t = Name(), st = null, it = null, kt = null; int size = I32(), idx = I32(); object v = null;
            if (t == "StructProperty") { st = Name(); O += 16; }
            else if (t == "BoolProperty") v = (long)B[O++];
            else if (t is "ByteProperty" or "EnumProperty") st = Name();
            else if (t is "ArrayProperty" or "SetProperty") it = Name();
            else if (t == "MapProperty") { kt = Name(); it = Name(); }
            if (B[O++] != 0) O += 16;
            int end = O + size; if (skip) { O = end; continue; }
            if (t == "ByteProperty") v = st != "None" ? Name() : (long)B[O++];
            else if (t == "ArrayProperty")
            {
                int c = I32(); if (it == "ByteProperty") v = B[O..(O + c)];
                else { string es = null; if (it == "StructProperty") { O += 24; es = Name(); O += 17; } var l = new List<object>(c); for (int i = 0; i < c; i++) l.Add(Value(it, es)); v = l; }
            }
            else if (t == "MapProperty") { O += 4; var m = new Dictionary<object, object>(); for (int c = I32(); c > 0; c--) { var k = Value(kt, null); m[k] = Value(it, null); } v = m; }
            else if (Scalar(t) || t is "NameProperty" or "EnumProperty" or "StrProperty" or "TextProperty" or "StructProperty") v = Value(t, st);
            O = end; r[idx != 0 ? $"{n}[{idx}]" : n] = v;
        }
        return r;
    }
    public Dictionary<string, object> Asset() { O = Exports[^1]; return Props(); }
    public List<(string, Dictionary<string, object>)> Rows() { O = Exports[^1]; Props(); O += 4; var r = new List<(string, Dictionary<string, object>)>(); for (int n = I32(); n > 0; n--) { string k = Name(); r.Add((k, Props())); } return r; }
}

static unsafe class Art
{
    const string C = "xrd777/Content/"; static readonly byte[] Pf = Encoding.ASCII.GetBytes("PF_"); static readonly Regex Breaks = new(@"\s*\n\s*");

    static Picture Texture(Files g, string path)
    {
        var b = g.Read(path); int o = -1; string f = null;
        for (int i = b.Length - 4; i >= 4 && o < 0; i--)
        {
            if (!b.AsSpan(i, 3).SequenceEqual(Pf)) continue;
            int e = i; while (e < b.Length && (char.IsAsciiLetterOrDigit((char)b[e]) || b[e] == '_')) e++;
            if (e < b.Length && b[e] == 0 && Store.U32(b, i - 4) == e - i + 1) { f = Encoding.ASCII.GetString(b, i, e - i); o = e + 9; }
        }
        if (o < 0) throw new InvalidDataException(path + ": no texture data");
        int flags = Store.U32(b, o + 4), n = Store.U32(b, o + 12), from = o + 24; long at = BinaryPrimitives.ReadInt64LittleEndian(b.AsSpan(o + 16)); o += 24; byte[] src = b;
        if (flags == 0x48) o += n; else { src = g.Read(path[..^7] + ".ubulk"); from = (int)at; }
        int w = Store.U32(b, o), h = Store.U32(b, o + 4); var d = src.AsSpan(from, n);
        if (f == "PF_B8G8R8A8") { var p = d[..(4 * w * h)].ToArray(); for (int i = 0; i < p.Length; i += 4) (p[i], p[i + 2]) = (p[i + 2], p[i]); return new Picture(w, h, p); }
        return Picture.Blocks(f switch { "PF_BC7" => 7, "PF_DXT1" => 1, "PF_DXT5" => 3, "PF_BC4" => 4, _ => throw new InvalidDataException(path + ": " + f) }, d, w, h);
    }

    static List<string> Messages(byte[] b)   // Atlus MSG1, big-endian; function codes left out
    {
        uint U(int o) => BinaryPrimitives.ReadUInt32BigEndian(b.AsSpan(o)); var r = new List<string>();
        for (int i = 0, n = (int)U(24); i < n; i++)
        {
            uint kind = U(32 + 8 * i); int at = (int)U(36 + 8 * i) + 32, pages = kind != 0 ? 0 : b[at + 24] << 8 | b[at + 25]; if (pages == 0) { r.Add(""); continue; }
            int o = at + 28 + 4 * pages; var t = b.AsSpan(o + 4, (int)U(o)); var s = new List<byte>();
            for (int k = 0; k < t.Length; k++) { byte c = t[k]; if (c == 0xfe) continue; if (c >= 0xf0) { k += 1 + ((c & 15) - 1) * 2; continue; } if (c != 0) s.Add(c); }
            r.Add(Breaks.Replace(Encoding.UTF8.GetString(CollectionsMarshal.AsSpan(s)), " ").Trim());
        }
        return r;
    }

    static string Text(object v)   // Python's str()
    {
        if (v is not double d) return Convert.ToString(v, CultureInfo.InvariantCulture);
        string s = d.ToString("R", CultureInfo.InvariantCulture).Replace("E", "e"); return s.Contains('.') || s.Contains('e') ? s : s + ".0";
    }
    static bool Used(object o) => o is string s && s.Length > 0 && s != "未使用" && s != "Unused";
    static double Num(object o) => o is double d ? d : (long)o;
    static List<object> L(object o) => (List<object>)o;
    static Dictionary<string, object> D(object o) => (Dictionary<string, object>)o;
    static IEnumerable<object> Arr(Dictionary<string, object> d, string k, int n) => Enumerable.Range(0, n).Select(i => d[i == 0 ? k : $"{k}[{i}]"]);
    static IEnumerable<object> Row(params object[] o) => o.SelectMany(x => x is IEnumerable<object> e ? e : new[] { x });
    static string After(string f, string s) => f[(f.LastIndexOf(s, StringComparison.Ordinal) + s.Length)..];

    public static string Run(Store store, string output, int threads, int* progress)
    {
        var g = new Files(store); string part = output + ".part", error = null; var gate = new object(); var jobs = new List<Action>();
        using (var file = new FileStream(part, FileMode.Create, FileAccess.Write)) using (var zip = new ZipArchive(file, ZipArchiveMode.Create))
        {
            void Put(string name, byte[] d, bool pack) { lock (gate) { using var s = zip.CreateEntry(name, pack ? CompressionLevel.Optimal : CompressionLevel.NoCompression).Open(); s.Write(d); } }
            void Pic(string name, Picture p, int big = 0, bool box = false) { if (box) p = p.Trim(8); if (big != 0) p = p.Fit(big, false); Put(name + ".png", p.Png(), false); }
            Package Pk(string p) => new(g.Read(p));
            Dictionary<int, Picture> Sheet(string tag, string path, Func<int, bool> keep)
            {
                var p = Pk(path); var a = p.Asset(); var ims = new Dictionary<long, Picture>(); var cut = new Dictionary<int, Picture>(); var tex = new Dictionary<long, string>(); var list = L(D(L(a["SprDatas"] is Dictionary<object, object> sd ? new List<object> { sd[0L] } : a["SprDatas"])[0])["SprDatas"]);
                foreach (var (r, n) in (a["mTexArray"] is Dictionary<object, object> tm ? tm.Keys : (IEnumerable<object>)L(a["mTexArray"])).Zip(p.Names.Where(x => x.StartsWith("/Game/") && After(x, "/").StartsWith("T_")))) tex[(long)r] = C + n[6..] + ".uasset";
                for (int i = 0; i < list.Count; i++)
                {
                    var s = D(list[i]); long t = (long)s["Texture"]; if (Num(s["Width"]) < 1 || !tex.ContainsKey(t) || keep != null && !keep(i)) continue;
                    if (!ims.TryGetValue(t, out var im)) ims[t] = im = Texture(g, tex[t]);
                    int R(string k, int n) => (int)Math.Round(Num(s[k]) * n); int x0 = R("U0", im.W), y0 = R("V0", im.H), x1 = R("U1", im.W), y1 = R("V1", im.H);
                    if (x1 > x0 && y1 > y0) { cut[i] = im.Crop(x0, y0, x1, y1); if (tag != null) Pic($"spr/{tag}{i}", cut[i]); }
                }
                return cut;
            }
            void Sprites(string tag, string path, Func<int, bool> keep = null) => jobs.Add(() => Sheet(tag, path, keep));
            void One(string name, string path, int big = 0, bool box = false) => jobs.Add(() => Pic(name, Texture(g, path), big, box));
            Sprites("m", g.Loc("UI/Camp/Root/Texture/SPR_UI_Camp.uasset"), i => i < 1000 && !(i >= 140 && i < 160)); Sprites("f", g.Loc("UI/PartyPanel/SPR_UI_Field_PartyPanel.uasset")); Sprites("h", g.Loc("UI/PartyPanel/SPR_UI_Camp_PartyPanel.uasset"));
            Sprites("i", g.Find(@"L10N/en/Xrd777/UI/common/ItemIcon/.*SPR_UI_ItemIcon_00\.uasset|Content/xrd777/UI/common/ItemIcon/.*SPR_UI_ItemIcon_00\.uasset")[0]);
            Sprites("b", g.Loc("Battle/UI/Sprite/SPR_UI_Battle.uasset"), i => i is 62 or 97 or 200 or 255 or 256 or 257 or 278 or 282 or (>= 114 and <= 119) or 125 or (>= 261 and <= 276) or (>= 285 and <= 287) or (>= 289 and <= 291));
            Sprites("p", g.Loc("UI/PartyPanel/SPR_UI_Battle_PartyPanel.uasset"), i => i >= 80 && i < 280 && (i % 20) is 0 or 1 or 5 or 6);
            Sprites("mi", g.Loc("UI/MiniMap/SPR_UI_MiniMap_Icon_01.uasset")); Sprites("mj", g.Loc("UI/MiniMap/SPR_UI_MiniMap_Icon_00.uasset"), i => i == 0 || i >= 36);
            Sprites("w", g.Loc("UI/MiniMap/SPR_UI_MiniMap_Place_00.uasset"), i => i >= 14 && i <= 18); Sprites("w", "xrd777/Content/L10N/en/Astrea/UI/MiniMap/SPR_UI_MiniMap_Place_00.uasset", i => i == 19); Sprites("t", g.Loc("UI/TartarusMap/Texture/SPR_UI_TartarusMap_00.uasset"));
            jobs.Add(() =>   // the words MAP and HOME, from the letters of SELECT MAP and SHORTCUT
            {
                var k = Sheet(null, g.Loc("UI/MiniMap/SPR_UI_MiniMap_00.uasset"), i => i is 17 or 38); Picture sel = k[17], cut = k[38], w = sel.Crop(362, 0, 558, sel.H); int y = w.Top() + 6; bool On(int x) => w.D[4 * (y * w.W + x) + 3] > 90;
                var runs = Enumerable.Range(1, w.W - 1).Where(i => On(i) != On(i - 1)).ToArray(); var m = w.Crop(0, 0, runs[1] > 50 ? runs[1] : runs[3], w.H); var home = new Picture(300, sel.H); int x = 0;
                foreach (var c in new[] { cut.Crop(145, 0, 206, cut.H), cut.Crop(206, 0, 274, cut.H), m, sel.Crop(74, 0, 128, sel.H) }) { var l = c.Trim(0); home.Paste(l, x, (int)Math.Floor((100 - l.H) / 2.0)); x += l.W + 3; }
                Pic("spr/map", w, 0, true); Pic("spr/home", home, 0, true);
            });
            foreach (string n in new[] { "Tower_00", "Tower_01", "Tower_02", "Moon_00", "Cloud_00", "Cloud_01", "Sky_01" }) One("bg/" + n.ToLowerInvariant(), g.Loc($"UI/TartarusMap/Texture/T_UI_TartarusMapBG_{n}_texture.uasset"), 1000);
            foreach (string f in g.Find(@"UI/MiniMap/BG/Tartarus/\d+/T_BP_DPART_\w+\.uasset")) One("map/" + After(f, "DPART_")[..^7], f);
            foreach (string f in g.Find(@"UI/MiniMap/BG/AbyssOfTime/\d+/T_BP_DPART_\w+\.uasset")) One("map/x" + f.Split('/')[^2] + "_" + After(f, "DPART_")[..^7], f);
            // the places with a drawn map of their own: extract.py's tab/place.tsv
            One("spr/mi200", g.Loc("UI/MiniMap/T_UI_MiniMap_Icon_02.uasset"));
            jobs.Add(() =>
            {
                IEnumerable<Dictionary<string, object>> Table(string f) => Pk(f).Asset().TryGetValue("Data", out var d) ? L(d).Select(D) : Array.Empty<Dictionary<string, object>>(); long Whole(object v) => (long)Math.Round(Num(v)); bool None(object v) => Text(v) == "";
                var far = new Dictionary<string, (object, object)>(); foreach (string f in g.Find(@"UI/Tables/MiniMap/MiniMapOffsetDataAsset\.uasset")) foreach (var r in Table(f)) far[Text(r["FieldID"])] = (r["OffsetX"], r["OffsetY"]);
                var icons = new Dictionary<string, object[]>(); foreach (string f in g.Find(@"UI/Tables/MiniMapIcon/DatMiniMapIcon_[234]\d\d_\d+_\d+\.uasset"))
                    icons[f[^18..^7]] = Table(f).Where(r => (long)r["SprType"] is 0 or 1 or 10 && None(r["VisibleFlag"]) && None(r["DisableFlag"]) && Math.Abs(Num(r["X"])) < 9999).Select(r => (object)$"{((long)r["SprType"] == 0 ? 100 : (long)r["SprType"] == 1 ? 0 : 196) + (long)r["SprNo"]}:{Whole(r["X"])}:{Whole(r["Y"])}:{Whole(r["DegreeAngle"])}").ToArray();
                var maps = new SortedDictionary<string, IEnumerable<object>>(StringComparer.Ordinal);
                foreach (string f in g.Find(@"UI/MiniMap/BG/F[234]\d\d/T_UI_MiniMap_F\d+_\d+_\d+_BG\.uasset"))
                {
                    var im = Texture(g, f); string k = f[^21..^10]; int x0 = im.W, y0 = im.H, x1 = 0, y1 = 0;
                    for (int y = 0; y < im.H; y++) for (int x = 0; x < im.W; x++) if (im.D[4 * (y * im.W + x) + 3] > 8) { x0 = Math.Min(x0, x); x1 = Math.Max(x1, x + 1); y0 = Math.Min(y0, y); y1 = y + 1; }
                    if (x1 == 0) continue; Pic("map/F" + k, im); var o = far.TryGetValue(k, out var v) ? v : ((object)0L, (object)0L); int w = im.W / 2, h = im.H / 2;
                    maps[k] = Row(k, o.Item1, o.Item2, (long)(x0 - w), (long)(y0 - h), (long)(x1 - w), (long)(y1 - h), icons.TryGetValue(k, out var i) ? i : (object)Array.Empty<object>());
                }
                Tsv("place", maps.Values);
            });
            foreach (string f in g.Find(@"Content/Xrd777/UI/Camp/Status/Textures/T_UI_Camp_Status_Character_\w+\.uasset"))
            {
                var k = Regex.Match(f, @"Character_(Glass_|Shadow_)?0*(\d+)"); string t = k.Groups[1].Value; One("pc/" + (t == "" ? "c" : t == "Glass_" ? "g" : "s") + k.Groups[2].Value, f, 1000, t != "Glass_");
            }
            foreach (string f in g.Find(@"Content/Xrd777/UI/Camp/Commu/Textures/T_UI_Camp_Commu_Bustup_\d+\.uasset")) One("link/" + f[^11..^7], f, 1000, true);
            foreach (string f in g.Find(@"Content/Xrd777/Battle/UI/Texture/Persona/T_UI_Battle_Persona_\d+_1\.uasset")) One("ps/" + Regex.Match(f, @"_(\d+)_1\.").Groups[1].Value, f, 800, true);
            foreach (string f in g.Find(@"Content/Xrd777/UI/Camp/Persona/Textures/T_Camp_ArcanaWord_\d+\.uasset")) One("word/" + int.Parse(f[^10..^7]), f, 0, true);
            foreach (var (name, d) in new[] { ("top", "Root/Uim/UIM_UI_Camp_Top"), ("link", "Commu/Uim/UIM_UI_Camp_Commu"), ("persona", "Persona/Uim/UIM_UI_Camp_PersonaStatus"), ("status", "Status/Uim/UIM_UI_Camp_Status"), ("item", "Item/Uim/UIM_UI_Camp_Item"), ("skill", "Skill/Uim/UIM_UI_Camp_Skill") })
                foreach (char ab in "ab") jobs.Add(() =>
                {
                    var o = new MemoryStream(); var w = new BinaryWriter(o);
                    for (int k = 0; k < 30; k++)
                    {
                        var u = D(Pk(g.Find(Regex.Escape($"{d}_WaterLight_{ab}_{k:00}.uasset"))[0]).Asset()["UimData"]); var I = L(u["Indices"]); var V = L(u["p2DGeomVertex"]); int n = Math.Min((int)I.Max(i => (long)i) + 1, V.Count); w.Write((ushort)n); w.Write((ushort)I.Count);
                        for (int i = 0; i < n; i++) foreach (string c in new[] { "x", "y" }) w.Write((short)Math.Clamp(Math.Round(Num(D(V[i])[c]) * 2), -32768, 32767));
                        foreach (var i in I) w.Write((ushort)(long)i);
                    }
                    Put($"uim/{name}_{ab}.bin", o.ToArray(), true);
                });
            jobs.Add(() => Put("font/text.otf", g.Read("pak1:Font/Amrys-Medium.ufont"), false)); jobs.Add(() => Put("font/bold.otf", g.Read("pak0:xrd777/Content/Xrd777/Font/Font_FOT-SkipStd-E.ufont"), false));

            void Tsv(string name, IEnumerable<IEnumerable<object>> rows) => Put($"tab/{name}.tsv", Encoding.UTF8.GetBytes(string.Concat(rows.Select(r => string.Join('\t', r.Select(c => Text(c).Replace('\t', ' '))) + "\n"))), true);
            List<object> Data(string p) => L(Pk(g.Loc(p + ".uasset")).Asset()["Data"]);
            List<string> Help(string p) { var m = Pk(g.Loc($"Help/BMD_{p}Help.uasset")).Asset()["mBuf"]; return Messages(m as byte[] ?? L(m).Select(c => (byte)(long)c).ToArray()); }
            jobs.Add(() => Tsv("layout", new[] { "CampRoot", "CampOthers", "PersonaStatus" }.SelectMany(f => Pk(g.Loc($"UI/Camp/Layout/DT_UILayout_{f}.uasset")).Rows()).Select(r => Row(r.Item1, r.Item2["X"], r.Item2["Y"], r.Item2["Angle"], r.Item2["Scale"]))));
            jobs.Add(() => Tsv("cursor", Pk(g.Loc("UI/Camp/Layout/DT_UITriangularCursor_CampRoot.uasset")).Rows().Select(r => Row(r.Item1, r.Item2["X0"], r.Item2["Y0"], r.Item2["X1"], r.Item2["Y1"], r.Item2["X2"], r.Item2["Y2"]))));
            jobs.Add(() =>
            {
                var pn = Data("Blueprints/Common/Names/DatPersonaNameDataAsset"); var pd = Data("Battle/Tables/DatPersonaDataAsset"); var pa = Data("Battle/Tables/DatPersonaAffinityDataAsset"); var pg = Data("Battle/Tables/DatPersonaGrowthDataAsset");
                Tsv("persona", Enumerable.Range(0, Math.Min(pn.Count, Math.Min(pd.Count, pa.Count))).Where(i => Used(D(pn[i])["Name"])).Select(i => Row((long)i, D(pn[i])["Name"], D(pd[i])["race"], D(pd[i])["level"], Arr(D(pd[i]), "params", 5), Arr(D(pa[i]), "attr", 9))));
                Tsv("growth", pg.Select((d, i) => Row((long)i, D(d).Where(s => s.Key.StartsWith("skillEvent") && Num(D(s.Value)["skillId"]) != 0).Select(s => (object)$"{Text(D(s.Value)["level"])}:{Text(D(s.Value)["skillId"])}"))));
            });
            jobs.Add(() =>
            {
                var sn = Data("Blueprints/Common/Names/DatSkillNameDataAsset"); var sd = Data("Battle/Tables/DatSkillDataAsset"); var sk = Data("Battle/Tables/DatSkillNormalDataAsset"); var sh = Help("Skill"); string[] ks = { "use", "costtype", "cost", "hptype", "hpn", "targettype", "targetarea" };
                Tsv("skill", Enumerable.Range(0, sn.Count).Where(i => Used(sn[i])).Select(i => Row((long)i, sn[i], D(sd[i])["attr"], D(sd[i])["type"], ks.Select(k => i < sk.Count ? D(sk[i])[k] : 0L), i < sh.Count ? sh[i] : "")));
                var cn = Data("UI/Tables/DatItemCommonNameDataAsset"); var cd = Data("UI/Tables/DatItemCommonDataAsset"); var ch = Help("ItemCommon"); string[] kc = { "SortNum", "ItemType", "UsePlaceID", "HP", "SP", "SkillID" };
                Tsv("item", Enumerable.Range(0, cn.Count).Where(i => Used(cn[i]) && i < ch.Count && Used(ch[i])).Select(i => Row((long)i, cn[i], kc.Select(k => D(cd[i])[k]), ch[i])));
                Tsv("player", Data("Blueprints/Common/Names/DatPlayerFirstNameDataAsset").Select(D).Where(p => Used(p["mName"])).Select(p => Row(p["mPlayerID"], p["mName"])));
                Tsv("enemy", Data("Blueprints/Common/Names/DatEnemyNameDataAsset").Select((n, i) => (n: D(n)["Name"], i)).Where(x => Used(x.n)).Select(x => Row((long)x.i, x.n)));
                Tsv("link", Data("Blueprints/Common/Names/DatRaceDataAsset").Select((r, i) => (r: D(r), i)).Where(x => Used(x.r["Race"])).Select(x => Row((long)x.i, x.r["Race"], x.r["Community"])));
            });

            // the Personas in 3D: {Persona: code} from the status screen's actors, then each code's model
            var ids = new SortedDictionary<int, string>(); var good = new HashSet<string>();
            foreach (string f in g.Find(@"Blueprints/UI/Personas/BP_UIPs\d+\.uasset$"))
            {
                var c = Pk(f).Names.Select(n => Regex.Match(n, @"^BP_(Ps\d{4}_\d{3})_C$")).Where(m => m.Success).Select(m => m.Groups[1].Value).Distinct().ToArray();
                if (c.Length == 1) ids[int.Parse(Regex.Match(f, @"UIPs(\d+)").Groups[1].Value)] = c[0];
            }
            foreach (string code in ids.Values.Distinct()) jobs.Add(() =>
            {
                string d = $"Characters/Persona/{code}/"; Package P(string rx) => Pk(g.Find(d + rx)[0]); byte[] b; List<string> mats;
                try { b = Model.Bake(P($@"Models/SK_{code}\.uasset$"), P($@"SKEL_{code}\.uasset$"), P(@"AnmBattle/.*BTL0001_BASE_Idle\.uasset$"), out mats); } catch (InvalidDataException) { return; }   // its Personas stay flat
                for (int k = 0; k < mats.Count; k++)
                {
                    var n = Regex.Match(mats[k], @"^M_(\d+)_([A-Za-z]+)"); if (!n.Success) continue; string want = (n.Groups[2].Value + ".uasset").ToLowerInvariant();
                    int Alike(string f) { string s = After(f, "_").ToLowerInvariant(); int i = 0; while (i < s.Length && i < want.Length && s[i] == want[i]) i++; return i; }
                    string mi = g.Find($@"{d}Models/MI_.*_{n.Groups[1].Value}_Si[A-Za-z]+\.uasset$").OrderByDescending(Alike).FirstOrDefault(); if (mi == null) continue; var names = Pk(mi).Names;
                    foreach (var (t, s, big) in new[] { ("c", "Col", 1024), ("s", "ShC", 512), ("m", "MkA", 512) })
                    {
                        string f = names.FirstOrDefault(x => Regex.IsMatch(x, $@"/T_Ps\w+_{s}$")); if (f == null) continue;
                        var im = Texture(g, g.Find(f[(f.IndexOf("/Game/") + 6)..] + @"\.uasset$")[0]); for (int i = 3; i < im.D.Length; i += 4) im.D[i] = 255;
                        Put($"model/{code}_{k}{t}.jpg", im.Fit(big, true).Jpeg(92), false);
                    }
                }
                Put($"model/{code}.bin", b, true); lock (good) good.Add(code);
            });

            progress[0] = 0; progress[1] = jobs.Count + 1; int next = -1;
            void Work()
            {
                for (int i; error == null && Volatile.Read(ref progress[2]) == 0 && (i = Interlocked.Increment(ref next)) < jobs.Count; Interlocked.Increment(ref progress[0]))
                    try { jobs[i](); } catch (Exception x) { lock (gate) error ??= $"second screen, step {i}: {x.GetType().Name}: {x.Message.Split('\n')[0]}" + (Environment.GetEnvironmentVariable("DMSH_STACK") != null ? x.StackTrace : ""); }
            }
            var ts = Enumerable.Range(0, Math.Max(1, threads)).Select(_ => new Thread(Work, 4 << 20)).ToArray(); foreach (var t in ts) t.Start(); foreach (var t in ts) t.Join();
            if (error == null && progress[2] != 0) error = "stopped"; if (error == null) Tsv("model", ids.Where(x => good.Contains(x.Value)).Select(x => Row((long)x.Key, x.Value)));
        }
        if (error != null) { File.Delete(part); return error; }
        File.Move(part, output, true); progress[0]++; return null;
    }
}
