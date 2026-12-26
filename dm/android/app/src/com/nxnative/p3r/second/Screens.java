package com.nxnative.p3r.second;

import java.util.ArrayList;
import java.util.HashMap;

/** The companion's screens, 1240x1080 (the Thor's lower screen). What is drawn is the game's: its menu sprites (mN = number N of SPR_UI_Camp, iN item icons), portraits, fonts, water light and menu
 *  positions; the slabs and slashes between them follow its menus (white slab, red edge, black strip). Town: START (the game's own menu, at its own angles) and SOCIAL LINK. Tartarus: HOME (party and a small map), MAP, STATS, PERSONA, ITEM, SKILL; the first two in the green of
 *  the Dark Hour, from the game's own terminal screen. In a battle: BATTLE (foes, turns, party) and COMMAND (choosing a move), with bN = number N of SPR_UI_Battle and pN of its party panel; they come and go with it. */
public final class Screens {
    public static final int W = 1240, H = 1080;
    /** What a touch asks of the game: menu (word), persona (id, place in the stock), item (id, -, member), skill (id, caster, member); member 0 = the whole party. */
    public interface Act { void run(String what, int a, int b, int c); }
    static final int START = 0, LINK = 1, STATS = 2, PERSONA = 3, ITEM = 4, SKILL = 5, HOME = 6, MAP = 7, BATTLE = 8, COMMAND = 9;
    static final int WHITE = 0xffffffff, BLACK = 0xff000000, RED = 0xffff0a3c, CYAN = 0xff5cf6ff, ICE = 0xffa8f2ff, SKY = 0xff1ea0ff, BLUE = 0xff0a2be0, DEEP = 0xff02087a, NIGHT = 0xff01023c, GHOST = 0xffbfc6da, YELLOW = 0xffe6ee1e, HOUR = 0xff15ff8c, MOSS = 0xff04140c;
    static final int[] COLOR = {0, 0xff0f9be6, 0xffe61ed2, 0xff1e32e6, 0xff8c8c82, 0xffc8143c, 0xff14c88c, 0xffd2be14, 0xfff07814, 0xffb4b4be, 0xff961428};   // each member's, from their shadow picture
    static final int[] STRIP = {0, 0, 1, 2, 3, 4, 9, 7, 5, 6, 8};                                                                                              // member -> party strip sprite
    static final String[] TOP = {"SKILL", "ITEM", "EQUIP", "PERSONA", "STATUS", "QUEST", "COMMU", "CALENDAR", "SYSTEM"};
    static final int[] NAME = {0, 0, 835, 836, 837, 838, 839, 841, 842, 843, 844, 845, 846, 847, 848, 849, 850, 851, 852, 853, 854, 0, 855};                     // arcana -> the person's name sprite
    static final int MENU = 15, HELP = 32, ARCANA = 755, ROMAN = 725, NONE = 436;

    private final Pack pack; private final Act act; private Gfx g; private State s = new State(); private float t;
    public int screen = START;
    private int mode = -1, top = 6, link, persona, item, skill, target; private float scroll, dragX, dragY, downX, downY, shown; private boolean moved;
    private static final class Hit { float x, y, w, h; Runnable r; }
    private final ArrayList<Hit> hits = new ArrayList<>();

    public Screens(Pack p, Act a) { pack = p; act = a; }
    public synchronized void state(State n) {
        boolean was = s.battle != null, mine = was && s.battle.choosing(); s = n;
        if (n.battle != null) {   // the fight has the screen: its state, and the commands whenever one of the party is to choose
            boolean now = n.battle.choosing(); if (was && n.battle.refused != refused) nope = t; refused = n.battle.refused; if (!was) { mode = n.mode; persona = 0; for (int i = 0; i < n.stock.size(); i++) if (n.stock.get(i).slot == n.equipped) persona = i; }
            if (now && !mine) { command = 0; pick = 0; take = 0; go(COMMAND); } else if (!was || (!now && screen == COMMAND)) go(BATTLE);
            return;
        }
        if (was) { mode = n.mode == State.NONE ? mode : n.mode; go(mode == State.TARTARUS ? HOME : START); return; }
        if (n.mode == mode || n.mode == State.NONE) return;
        mode = n.mode; persona = 0; for (int i = 0; i < n.stock.size(); i++) if (n.stock.get(i).slot == n.equipped) persona = i; go(mode == State.TARTARUS ? HOME : START);
    }
    private boolean figure, spin; private float yaw;
    /** A Persona is standing on the screen. */
    synchronized boolean figure() { return screen == PERSONA && figure; }
    /** The map is up and follows the player, or a battle is on: the game is asked more often. */
    synchronized boolean roams() { return screen == HOME || screen == MAP || s.battle != null; }
    /** A screen is still coming in. */
    synchronized boolean entering(float now) { return now - shown < .9f; }
    void go(int n) { screen = n; scroll = panX = panY = 0; close = false; view = null; shown = t; }

    // ---- helpers
    private static float[] P(float... v) { return v; }
    private static String m(int i) { return "spr/m" + i; }
    private static float ease(float x) { x = Math.max(0, Math.min(1, x)); return 1 - (1 - x) * (1 - x) * (1 - x); }
    private float in(float delay) { return ease((t - shown - delay) / .28f); }   // 0 -> 1 as a screen comes in
    private float spr(String n, float x, float y, float k, int tint) { float w = g.w(n) * k; if (w > 0) g.pic(n, x, y, w, g.h(n) * k, tint); return w; }
    private void mid(String n, float x, float y, float deg, float k, int tint) { g.push(); g.move(x, y); g.turn(deg); spr(n, -g.w(n) * k / 2, -g.h(n) * k / 2, k, tint); g.pop(); }
    /** A number in one of the menu's digit sets, its leading zeros faint as the game writes them. */
    private float num(int set, int v, int digits, float x, float y, float k, int c, int faint) {
        String d = String.valueOf(Math.max(0, v)); int lead = Math.max(0, digits - d.length()); float x0 = x, adv = g.w(m(set + 8)) * k * .96f;
        for (int i = 0; i < lead + d.length(); i++) { String p = m(set + (i < lead ? 0 : d.charAt(i - lead) - '0')); spr(p, x + (adv - g.w(p) * k) / 2, y, k, i < lead ? faint : c); x += adv; }
        return x - x0;
    }
    private void hit(float x, float y, float w, float h, Runnable r) { Hit b = new Hit(); b.x = x; b.y = y; b.w = w; b.h = h; b.r = r; hits.add(b); }
    private static String cell(HashMap<Integer, String[]> tab, int id, int col) { String[] r = tab.get(id); return r == null || col >= r.length ? "" : r[col]; }
    private static int val(HashMap<Integer, String[]> tab, int id, int col) { try { return Integer.parseInt(cell(tab, id, col)); } catch (NumberFormatException e) { return 0; } }
    /** The size at which a text fits. */
    private float fit(String str, int font, float size, float room) { float w = g.width(str, font, size); return w > room ? size * room / w : size; }
    /** A member's name; the hero's is the player's own. */
    private String name(State.Member p) { return p.id == 1 && !s.name.isEmpty() ? s.name : cell(pack.player, p.id, 1); }
    private void wrap(String str, float x, float y, float width, float size, float lead, int c) {
        StringBuilder l = new StringBuilder();
        for (String w : str.split(" ")) {
            if (l.length() > 0 && g.width(l + " " + w, 0, size) > width) { g.text(l.toString(), 0, size, x, y, c, 0); y += lead; l.setLength(0); }
            if (l.length() > 0) l.append(' ');
            l.append(w);
        }
        g.text(l.toString(), 0, size, x, y, c, 0);
    }
    /** Deep water with the menu's own light on it. */
    private void sea(String water, int up, int down) {
        g.fade(P(0, 0, W, 0, W, H, 0, H), 0, 0, up, 0, 820, down);
        for (int ab = 1; ab >= 0; ab--) {
            Pack.Water w = pack.water(water + (ab == 0 ? "_a" : "_b")); int f = (int) (t * 15) % 30; if (w.xy[f] == null) continue;
            g.push(); g.move(W / 2f, 540); g.mesh(w.xy[f], w.index[f], w.index[f].length, ab == 0 ? 0x66c8fbff : 0x80e6ffff); g.pop();
        }
    }
    /** The game's info line: its pill, then the text. */
    private void info(String text, float x, float y, float w, int c) {
        if (text.isEmpty()) return;
        float k = 1.1f, p = g.w(m(193)) * k; spr(m(193), x, y - 25, k, c); wrap(text, x + p + 16, y, w - p - 16, 33, 41, c);
    }
    /** The prompt at the foot; width = its distance from the right edge on the game's own 1920 screen. */
    private void guide(int sprite, float width) {
        float x = W - width, y = 892; g.poly(P(x - 70, y - 8, W, y - 14, W, y + 52, x - 88, y + 58), 0xd0000014); spr(m(sprite), x, y - 6, 1, WHITE);
        g.poly(P(x - 20, y + 43, W, y + 41, W, y + 44, x - 21, y + 46), WHITE); spr(m(176), x - 72, y + 26, 1, CYAN);
    }
    private void empty(float x, float y, float k) { mid(m(NONE), x, y, -8, k, 0x88ffffff); }

    public synchronized void draw(Gfx gfx, float time) {
        g = gfx; t = time; hits.clear();
        switch (screen) {
            case LINK: link(); break;
            case STATS: stats(); break;
            case PERSONA: persona(); break;
            case ITEM: goods(true); break;
            case SKILL: goods(false); break;
            case HOME: home(); break;
            case MAP: map(); break;
            case BATTLE: battle(); break;
            case COMMAND: command(); break;
            default: start();
        }
        bar();
    }

    // ---- the strip of screens at the foot
    private void bar() {
        int[] on = s.battle != null ? new int[]{BATTLE, COMMAND, PERSONA} : mode == State.TARTARUS ? new int[]{HOME, MAP, STATS, PERSONA, ITEM, SKILL} : new int[]{START, LINK}, word = {28, 21, 19, 18, 16, 15, 0, 0, 19, 0};
        g.poly(P(0, 976, W, 952, W, 965, 0, 989), RED); g.poly(P(0, 982, W, 958, W, H, 0, H), BLACK); float cw = (float) W / on.length;
        for (int i = 0; i < on.length; i++) {
            int n = on[i]; boolean sel = n == screen; float cx = cw * (i + .5f), cy = 1026 - cx * .012f, q = Math.min(230, cw * .46f);
            if (sel) { g.poly(P(cx - q, cy + 34, cx + q + 8, cy - 64, cx + q * .74f, cy + 50), RED); g.poly(P(cx - q + 14, cy + 22, cx + q - 8, cy - 68, cx + q * .7f, cy + 40), WHITE); }
            hit(cx - cw / 2, 958, cw, 122, () -> go(n)); if (n == HOME || n == MAP) { String b = n == HOME ? "spr/home" : "spr/map"; g.push(); g.move(cx, cy - (sel ? 4 : 0)); g.turn(sel ? -5 : -1.2f); g.lean(-.24f); float bk = Math.min(56 / Math.max(1, g.h(b)), cw * .7f / Math.max(1, g.w(b))); spr(b, -g.w(b) * bk / 2, -28, bk, sel ? NIGHT : 0xff8fa4d8); g.pop(); continue; }   // no such word among the menu's: the minimap's letters, slanted as these are
            String p = n == COMMAND ? "spr/b125" : m(word[n]); float k = Math.min(n == START ? 44 / Math.max(1, g.h(p)) : 62f / 100, cw * (on.length > 4 ? .74f : .6f) / Math.max(1, g.w(p)));
            mid(p, cx, cy - (sel ? 4 : 0), sel ? -5 : -1.2f, k, sel ? NIGHT : 0xff8fa4d8);
        }
    }
    /** An outline of this width, inside the polygon. */
    private void edge(float[] v, float w, int c) { float mx = 0, my = 0; int n = v.length; for (int i = 0; i < n; i += 2) { mx += v[i] * 2 / n; my += v[i + 1] * 2 / n; } for (int i = 0; i < n; i += 2) { int j = (i + 2) % n; float dx = v[j] - v[i], dy = v[j + 1] - v[i + 1], l = (float) Math.hypot(dx, dy), a = -dy / l * w, b = dx / l * w; g.poly(P(v[i], v[i + 1], v[j], v[j + 1], v[j] + a, v[j + 1] + b, v[i] + a, v[i + 1] + b), c); } }

    // ---- START: the game's pause menu, word by word at the positions, angles and sizes of its own layout table
    private void start() {
        sea("top", SKY, DEEP); float a = in(0);
        g.push(); g.clip(P(700, 0, W, 0, W, 980, 420, 980)); spr("pc/s1", W - g.w("pc/s1") * 1.32f + 190 - 60 * a, 1000 - g.h("pc/s1") * 1.32f, 1.32f, 0xaaffffff);
        float ck = 1000 / Math.max(1, g.h("pc/c1")); spr("pc/c1", W - g.w("pc/c1") * ck + 170 + 90 * (1 - a), 70, ck, WHITE); g.pop();
        if (s.money >= 0) {
            g.poly(P(W - 520, 0, W, 0, W, 74, W - 490, 60), BLACK); spr(m(12), W - 480, 14, 1.2f, WHITE); String v = String.valueOf(s.money); float x = W - 40;
            for (int i = v.length() - 1, n = 0; i >= 0; i--, n++) { if (n > 0 && n % 3 == 0) { x -= 12; spr(m(10), x, 20, 1.15f, WHITE); } x -= 27; spr(m(v.charAt(i) - '0'), x, 20, 1.15f, WHITE); }
            spr(m(11), x - 38, 18, 1.15f, WHITE);
        }
        float k = 1.62f, ox = 250, oy = 122;
        for (int pass = 0; pass < 2; pass++) for (int i = 0; i < TOP.length; i++) {   // the chosen word over the others
            float[] l = pack.layout.get("TOP_ITEM_" + TOP[i]); if (l == null || (i == top) != (pass == 1)) continue;
            float x = ox + l[0] * k - 500 * (1 - in(i * .03f)), y = oy + l[1] * k;
            if (i == top) for (int c = 0; c < 2; c++) {
                float[] v = pack.cursor.get("TOP_" + TOP[i] + (c == 0 ? "_R" : "_W")); if (v == null) continue;
                float b = k * (.97f + .02f * (float) Math.sin(t * 4 + c)); g.poly(P(x + v[0] * b, y + v[1] * b, x + v[2] * b, y + v[3] * b, x + v[4] * b, y + v[5] * b), c == 0 ? RED : WHITE);
            }
            mid(m(MENU + i), x, y, l[2], l[3] * k, i == top ? NIGHT : ICE); final int n = i;
            hit(x - 210, y - 45, 420, 90, () -> { if (top != n) top = n; else if (n == 6) go(LINK); else if (s.quiet && s.mode == State.TOWN) act.run("menu", n, 0, 0); });
        }
        float[] help = pack.layout.get("TOP_HELP_" + TOP[top]); guide(HELP + 2 * top, 1920 - (help == null ? 1400 : help[0]));
    }

    // ---- SOCIAL LINK
    private String bust(int arcana, int rank) { return "link/" + (arcana == 1 ? "010" + Math.min(5, rank / 2) : arcana == 6 ? "0600" : String.format("%02d00", arcana)); }
    private void name(int arcana, float x, float y, float k, int c) { if (NAME[arcana] > 0) spr(m(NAME[arcana]), x, y, k, c); else g.text(cell(pack.link, arcana, 2), 0, 64 * k, x + 4, y + 62 * k, c, 0); }
    private void link() {
        sea("link", 0xff39b4ff, 0xff0514b4);
        ArrayList<Integer> ids = new ArrayList<>(s.link.keySet()); if (link >= ids.size()) link = 0;
        int cur = ids.isEmpty() ? 0 : ids.get(link), rank = cur == 0 ? 0 : s.link.get(cur); float a = in(.05f);
        g.poly(P(610, 0, W, 0, W, 980, 890, 980), WHITE); g.push(); g.clip(P(618, 0, W, 0, W, 980, 898, 980)); mid(m(21), 1120, 440, 74, 2.7f, 0xffdde2f0); g.pop();
        if (cur > 0) {
            String b = bust(cur, rank); float k = Math.min(640 / Math.max(1, g.w(b)), 700 / Math.max(1, g.h(b))); spr(b, W - g.w(b) * k - 8 + 120 * (1 - a), 706 - g.h(b) * k, k, WHITE);
            g.poly(P(640, 712, W, 660, W, 940, 700, 940), RED); g.poly(P(652, 716, W, 668, W, 946, 712, 946), BLACK);
            g.push(); g.move(700, 750); g.turn(-4.8f); spr(m(ROMAN + cur - 1), 0, -16, 1.25f, 0xff3cc8ff); spr(m(ARCANA + cur - 1), 112, -34, 1.02f, WHITE); name(cur, 10, 64, .72f, CYAN); spr(m(780), 12, 142, 1, WHITE);
            if (rank >= 10) spr(m(805), 140, 108, 1.15f, YELLOW); else if (rank > 0) spr(m(790 + rank), 112, 88, .66f, WHITE);
            if (rank < 10) for (int i = 0; i < 10; i++) spr(m(822), 258 + i * 27, 146, .66f, i < rank ? CYAN : 0x55ffffff);
            g.pop();
        } else empty(1000, 420, 2);
        float y0 = 122, rh = 106, max = Math.max(0, ids.size() * rh - 780); scroll = Math.max(0, Math.min(max, scroll)); g.push(); g.clip(P(0, 92, 900, 92, 900, 962, 0, 976));
        for (int i = 0; i < ids.size(); i++) {
            int id = ids.get(i), r = s.link.get(id); float y = y0 + i * rh - scroll; if (y < -20 || y > 980) continue;
            boolean sel = i == link; float x = (sel ? 0 : -14) - 600 * (1 - in(Math.min(9, (y - y0) / rh) * .025f)), w = sel ? 700 : 600; int c = sel ? BLACK : WHITE, c2 = sel ? BLUE : ICE;
            if (sel) { g.poly(P(x, y + 4, x + w + 18, y - 22, x + w - 8, y + 92, x, y + 102), RED); g.poly(P(x, y + 8, x + w, y - 14, x + w - 24, y + 82, x, y + 94), WHITE); } else g.poly(P(x, y + 10, x + w, y - 8, x + w - 24, y + 76, x, y + 90), 0xe0000a50);
            g.push(); g.move(x, y + 44); g.turn(-1.8f); String rn = m(ROMAN + id - 1); float rk = Math.min(.95f, 78 / Math.max(1, g.w(rn))); spr(rn, 62 - g.w(rn) * rk / 2, -g.h(rn) * rk / 2, rk, sel ? BLUE : CYAN);
            spr(m(ARCANA + id - 1), 118, -46, .62f, c); name(id, 124, 8, .42f, c2);
            if (r >= 10) mid(m(821), w - 112, 2, 0, 1.15f, WHITE); else if (r > 0) { spr(m(780), w - 212, 12, .6f, c); String d = m(780 + r); spr(d, w - 160, -g.h(d) * .25f - 2, .5f, c); }
            g.pop(); final int n = i; if (y > 60) hit(0, y, w, rh, () -> link = n);
        }
        g.pop(); g.poly(P(0, 92, 640, 72, 638, 79, 0, 99), RED); g.poly(P(0, 0, 660, 0, 640, 72, 0, 92), BLACK); mid(m(21), 262, 42, -1.8f, .6f, WHITE); spr(m(824), 505, 28, 1.1f, CYAN);
    }

    // ---- the Dark Hour: MAP, and HOME with the party beside a small one
    private static final class View { float x, y, z, px, py, yaw; int floor, screen; String place; }
    /** The place's drawn map, where it has no rooms. */
    private Pack.Place drawn() { return s.room.isEmpty() && s.place != null ? pack.place.get(s.place) : null; }
    private View view; private float panX, panY, last; private boolean close;
    /** The terminal's night sky: its moon, tower and clouds. */
    private void night(float towerX, float k, int tower) {
        g.still("night " + towerX + ' ' + k + ' ' + tower, () -> {
        g.fade(P(0, 0, W, 0, W, H, 0, H), 0, 0, 0xff030806, 0, 1000, 0xff1f5a1c); float mk = 760 / Math.max(1, g.w("bg/moon_00")); spr("bg/moon_00", W - 560, 0, mk, 0xccffffff);
        spr("bg/sky_01", 0, 470, W / Math.max(1, g.w("bg/sky_01")), 0x99ffffff);
        String tw = "bg/tower_01"; float w = g.w(tw) * k, h = g.h(tw) * k; g.push(); g.move(towerX, 980 - h); g.pic(tw, -w + 1, 0, w, h, tower); g.scale(-1, 1); g.pic(tw, -w + 1, 0, w, h, tower); g.pop(); });   // the game has its left half and mirrors it
        float cw = g.w("bg/cloud_00"); for (int i = 0; i < 2; i++) spr("bg/cloud_00", (t * (9 + 5 * i) + i * 900) % (W + cw * 1.5f) - cw * 1.4f, -60 + i * 330, 1 + i * .4f, i == 0 ? 0x66ffffff : 0x40ffffff);
    }
    private static float near(float a, float b, float f) { return a + (b - a) * f; }
    /** The floor as the game's own map draws it, world point (v.x, v.y) at (cx, cy), v.z screen pixels to a pixel of its pictures. */
    private void chart(View v, float cx, float cy) {
        Pack.Place at = drawn(); float u = .065f * v.z; if (at != null) for (int pass = 0; pass < 2; pass++) mid("map/F" + s.place, cx + (at.x - v.x) * u + 9 * v.z * (1 - pass), cy + (at.y - v.y) * u + 15 * v.z * (1 - pass), 0, v.z, pass == 0 ? 0xc0000000 : WHITE);
        String set = s.answer ? "map/x" + s.design : "map/" + two(s.area);
        for (int pass = 0; pass < 2; pass++) for (int[] r : s.room) {
            String n = set + "_" + two(r[0]) + "_" + two(r[1]); if (g.w(n) == 0) n = set + "_" + two(r[0]) + "_01";
            float x = cx + (r[2] - v.x) * u, y = cy + (r[3] - v.y) * u, d = 190 * v.z; if (x < -d || y < -d || x > W + d || y > H + d) continue;
            if (pass == 0) { mid(n, x + 9 * v.z, y + 15 * v.z, r[4], v.z, 0xc0000000); continue; }
            mid(n, x, y, r[4], v.z, WHITE); for (int i = 5; i < r.length; i++) mid(set + "_WALL", x, y, r[i], v.z, WHITE);   // the pack keeps the game's own name, T_BP_DPART_01_WALL
        }
        float q = Math.max(.95f, v.z * 1.25f), beat = .5f + .5f * (float) Math.sin(t * 5);
        ArrayList<int[]> marks = s.mark; if (at != null) { marks = new ArrayList<>(at.mark); marks.addAll(s.mark); }
        for (int[] k : marks) {
            float x = cx + (k[1] - v.x) * u, y = cy + (k[2] - v.y) * u; int i = k[0]; String n = i >= 100 && i < 200 ? "spr/mj" + (i - 100) : "spr/mi" + i;
            if (i == 144) { float by = y - beat * 6 * q; mid("spr/t40", x, by, 99, .4f * q * .62f, MOSS); mid("spr/t40", x, by, 99, .25f * q * .62f, HOUR); continue; }                    // the way up, in the terminal's green
            if (i == 28) mid("spr/mi10", x, y, 0, q * (.3f + .12f * beat), 0xd0ffffff);
            mid(i == 18 && beat > .5f ? "spr/mi20" : n, x, y, i == 24 || i == 100 || i == 145 ? k[3] : 0, q * (i == 28 || i == 9 ? 1.2f + .4f * beat : 1), WHITE);
        }
        if (s.you != null) { float x = cx + (v.px - v.x) * u, y = cy + (v.py - v.y) * u; mid("spr/mi8", x, y, 0, q * (6 + 1.6f * beat), 0x55ffffff); mid("spr/mi0", x, y, v.yaw + 90, q * 2, WHITE); }   // its arrow points up, the player along x
    }
    private static String two(int i) { return i < 10 ? "0" + i : String.valueOf(i); }
    /** Where the map looks: the whole floor while it fits, else (or after a tap) the player; it glides there. */
    private View look(float w, float h, float least, float most, boolean follow) {
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f; for (int[] r : s.room) { x0 = Math.min(x0, r[2] - 1700); x1 = Math.max(x1, r[2] + 1700); y0 = Math.min(y0, r[3] - 1700); y1 = Math.max(y1, r[3] + 1700); }
        Pack.Place at = drawn(); if (at != null) { x0 = at.x0 - 400; y0 = at.y0 - 400; x1 = at.x1 + 400; y1 = at.y1 + 400; }
        int[] me = s.you != null ? s.you : new int[]{(int) ((x0 + x1) / 2), (int) ((y0 + y1) / 2), 0}; float fit = Math.min(w / ((x1 - x0) * .065f), h / ((y1 - y0) * .065f)); boolean all = !follow && fit >= least;
        float z = follow ? most : Math.max(least, Math.min(most, fit)), x = all ? (x0 + x1) / 2 : me[0], y = all ? (y0 + y1) / 2 : me[1]; View v = view; float dt = Math.max(0, Math.min(.2f, t - last)), f = Math.min(1, dt * 7), f2 = Math.min(1, dt * 12); last = t;
        if (v == null || v.floor != s.floor || v.screen != screen || !java.util.Objects.equals(v.place, s.place)) { v = view = new View(); v.floor = s.floor; v.place = s.place; v.screen = screen; v.px = me[0]; v.py = me[1]; v.yaw = me[2]; v.x = x; v.y = y; v.z = z; panX = panY = 0; }
        v.px = near(v.px, me[0], f2); v.py = near(v.py, me[1], f2); v.yaw += (((me[2] - v.yaw) % 360 + 540) % 360 - 180) * f2; v.x = near(v.x, x, f); v.y = near(v.y, y, f); v.z = near(v.z, z, f); return v;
    }
    /** The block's name and the floor, in the terminal's lettering. */
    private void place(float x, float y, float k) {
        int full = s.place == null ? 0 : s.place.startsWith("302") ? 15 : s.place.startsWith("304") ? 16 : s.place.startsWith("305") ? 18 : s.place.startsWith("308") ? 17 : 0;   // where the full moon leads: MONORAIL, HOTEL, MILITARY BASE, BRIDGE
        String n = full > 0 && g.w("spr/w" + full) > 0 ? "spr/w" + full : s.answer ? "spr/w19" : s.area >= 1 && s.area <= 6 && s.floor > 0 ? "spr/t" + (20 + s.area) : "spr/w14"; boolean plain = n.charAt(4) == 'w'; float nk = plain ? Math.min((s.floor > 0 ? 300 : 560) * k / Math.max(1, g.w(n)), 112 * k / Math.max(1, g.h(n))) : k;
        if (plain) spr(n, x, y + 34 * k - g.h(n) * nk / 2, nk, BLACK); else spr(n, x, y, nk, WHITE);
        if (s.floor > 0) { String d = String.valueOf(s.floor); float dx = x + g.w(n) * nk + 34 * k; for (int i = 0; i < d.length(); i++) { String p = "spr/t" + (2 + d.charAt(i) - '0'); spr(p, dx, y - 2 * k, k * 1.28f, BLACK); dx += g.w(p) * k * 1.28f * .94f; } spr("spr/t12", dx + 6, y + 40 * k, k * 1.3f, 0xff0a9a56); }
    }
    private void map() {
        night(1010, 1.02f, 0x8cffffff); g.poly(P(0, 0, W, 0, W, 980, 0, 980), 0x55000a06); float a = in(0);
        if (s.room.isEmpty() && drawn() == null) empty(W / 2f, 560, 3);
        else { View v = look(1080, 700, .52f, close ? 1.5f : 1.05f, close); g.push(); g.clip(P(0, 0, W, 0, W, 960, 0, 980)); chart(v, W / 2f + panX, 572 + panY + 60 * (1 - a)); g.pop(); hit(0, 190, W, 760, () -> { close = !close; panX = panY = 0; }); }
        g.push(); g.move(-900 * (1 - a), 0); g.poly(P(0, 0, 880, 0, 800, 148, 0, 196), HOUR); g.poly(P(0, 0, 862, 0, 788, 138, 0, 185), WHITE); g.push(); g.move(34, 48); g.turn(-3.4f); place(0, 0, 1.12f); g.pop(); g.pop();
    }
    private void home() {
        night(1040, .8f, 0xffffffff); int n = s.party.size(); float a = in(0);
        float[] out = P(560, 150, W, 58, W, 742, 640, 800, 600, 560), in = P(574, 160, W, 70, W, 730, 651, 786, 613, 560); g.push(); g.move(720 * (1 - a), 0); g.poly(out, HOUR); g.poly(in, 0xff03130c); g.push(); g.clip(in);
        g.fade(P(560, 60, W, 60, W, 800, 560, 800), 0, 60, 0xff04160e, 0, 800, 0xff0d3d22); if (s.room.isEmpty() && drawn() == null) empty(925, 430, 1.7f); else chart(look(600, 600, .6f, .6f, true), 925, 438); g.pop(); edge(in, 5, HOUR); g.pop(); hit(570, 130, 670, 650, () -> go(MAP));
        g.push(); g.move(-900 * (1 - a), 0); g.poly(P(0, 0, 780, 0, 712, 152, 0, 206), HOUR); g.poly(P(0, 0, 764, 0, 700, 141, 0, 194), WHITE); g.push(); g.move(26, 54); g.turn(-4); place(0, 0, .98f); g.pop(); g.pop();
        for (int i = 0; i < n; i++) { float y = 258 + i * 168; final int k = i; strip(i, -30 - 640 * (1 - in(.05f + i * .04f)), y, 1.06f, false); hit(0, y, 560, 150, () -> { target = k; go(ITEM); }); }   // straight to what heals them
        State.Stock e = null; for (State.Stock p : s.stock) if (p.slot == s.equipped) e = p;
        if (e != null) {   // who the leader carries
            final int at = s.stock.indexOf(e); float x = 690 + 600 * (1 - in(.16f)); g.poly(P(x + 14, 812, W, 768, W, 914, x - 30, 932), HOUR); g.poly(P(x + 24, 820, W, 777, W, 906, x - 16, 923), BLACK); String sh = "ps/" + e.id; float k = 330 / Math.max(1, g.w(sh));
            g.push(); g.clip(P(x + 24, 820, W, 777, W, 906, x - 16, 923)); spr(sh, W - 300, 850 - g.h(sh) * k / 2, k, 0x8c15ff8c); g.pop(); g.push(); g.move(x + 40, 878); g.turn(-4); spr(m(820), 0, -42, .62f, HOUR); g.text(cell(pack.persona, e.id, 1), 0, fit(cell(pack.persona, e.id, 1), 0, 46, 272), 0, 22, WHITE, 0);
            spr(m(258), 286, 4, 1.1f, HOUR); num(248, e.level, 2, 320, -8, 1, WHITE, 0x44ffffff); g.pop(); hit(660, 790, 580, 140, () -> { persona = at; go(PERSONA); });
        }
    }

    // ---- STATS: the party, each in a slash of their colour
    private void stats() {
        sea("status", 0xff0a3cd2, NIGHT); int n = s.party.size(); if (n == 0) { empty(W / 2f, 480, 3); return; }
        float lean = 120, cw = (W - lean) / (float) n, gap = 7;
        for (int i = 0; i < n; i++) {
            State.Member p = s.party.get(i); float x = lean + i * cw, x0 = i == 0 ? -lean : x, x1 = i == n - 1 ? W + lean * 2 : x + cw, up = (i % 2 == 0 ? -1 : 1) * 980 * (1 - in(i * .06f)), cx = x + cw / 2 - lean * .35f; int col = p.id < COLOR.length ? COLOR[p.id] : BLUE; String shade = "pc/s" + p.id, art = "pc/c" + p.id;
            g.push(); g.move(0, up); g.push(); g.clip(P(x0 + gap, 0, x1 - gap, 0, x1 - lean - gap, 985, x0 - lean + gap, 985)); g.fade(P(x0 - lean, 0, x1, 0, x1, 985, x0 - lean, 985), 0, 0, col, 0, 900, 0xff000014);
            mid(shade, cx - 70, 400, 0, 1150 / Math.max(1, g.h(shade)), 0xb0ffffff); float ck = 800 / Math.max(1, g.h(art)) * (p.id == 9 ? .84f : 1); spr(art, cx - g.w(art) * ck / 2, 800 - g.h(art) * ck, ck, WHITE);
            g.fade(P(x0 - lean, 560, x1, 560, x1, 985, x0 - lean, 985), 0, 560, 0x00000014, 0, 800, 0xf0000014); g.pop();
            float w = cw - 40; boolean low = p.maxHp > 0 && p.hp * 4 <= p.maxHp; g.push(); g.move(x - lean * .72f + 22, 706); g.turn(-6); g.poly(P(-14, -44, 112, -51, 106, -8, -20, -2), BLACK); spr(m(i == 0 ? 240 : 241), -2, -44, .72f, i == 0 ? RED : WHITE);
            g.poly(P(-18, 6, w + 14, 0, w - 2, 62, -32, 68), RED); g.poly(P(-12, 0, w + 8, -6, w - 8, 54, -26, 60), WHITE); g.text(name(p), 0, fit(name(p), 0, 40, w - 116), 2, 42, BLACK, 0); spr(m(258), w - 100, 22, .9f, BLACK); num(248, p.level, 2, w - 74, 10, .82f, BLACK, GHOST);
            for (int b = 0; b < 2; b++) {
                int v = b == 0 ? p.hp : p.sp, mx = b == 0 ? p.maxHp : p.maxSp, c = b == 0 ? CYAN : YELLOW; float y = 84 + b * 78, f = mx > 0 ? Math.min(1, (float) v / mx) : 0, ww = w - 40, dx = -b * 10;
                spr(m(259 + b), dx, y + 20, 1.2f, c); float nw = num(262, v, 3, dx + 36, y + 6, .88f, low && b == 0 ? RED : WHITE, 0x55ffffff); spr(m(243), dx + 40 + nw, y + 14, .66f, GHOST); num(262, mx, 3, dx + 54 + nw, y + 22, .54f, GHOST, 0x44ffffff);
                g.poly(P(dx, y + 54, dx + ww, y + 54, dx + ww - 5, y + 66, dx - 5, y + 66), 0xff10184a); g.poly(P(dx, y + 54, dx + ww * f, y + 54, dx + ww * f - 5, y + 66, dx - 5, y + 66), low && b == 0 ? RED : c);
            }
            g.pop(); g.pop(); final int k = i; hit(x - lean * .4f, 0, cw, 950, () -> { target = k; go(ITEM); });
        }
    }

    // ---- PERSONA
    private void persona() {
        sea("persona", 0xff143ce6, 0xff00054b); int n = s.stock.size(); if (n == 0) { empty(W / 2f, 480, 3); return; }
        if (persona >= n) persona = 0;
        final State.Stock p = s.stock.get(persona); int race = val(pack.persona, p.id, 2); float a = in(0), tilt = -11.45f; String sh = "ps/" + p.id;   // the tilt is the status screen's own
        g.push(); g.move(560, 560); g.turn(tilt); float wk = 1500 / Math.max(1, g.w("word/" + race)); spr("word/" + race, -760, -g.h("word/" + race) * wk / 2, wk, 0x24a8f2ff); g.pop();   // the arcana's motto, across the water
        String code = cell(pack.model, p.id, 1); float time = t - shown + 1, mx0 = 568 + 160 * (1 - a);   // the game's own model with its idle animation; dragging turns it
        if (figure = !code.isEmpty() && g.model(code, time, yaw, mx0 + 50, 246, 690, 720, 0xb0000a82)) { g.model(code, time, yaw, mx0 + 22, 234, 690, 720, 0xff1e8cff); g.model(code, time, yaw, mx0, 224, 690, 720, 0); }
        else if (g.w(sh) > 0) { float k = Math.min(700 / g.w(sh), 690 / g.h(sh)); for (int i = 2; i >= 0; i--) spr(sh, 900 - g.w(sh) * k / 2 + (i - 1) * 46 + 160 * (1 - a), 610 - g.h(sh) * k / 2 + i * 14, k, i == 2 ? 0x66000a82 : i == 1 ? 0xff1e8cff : 0xffe4fbff); }
                g.push(); g.move(0, 182); g.turn(tilt); g.poly(P(-80, -232, W + 120, -232, W + 120, 92, -80, 92), RED); g.poly(P(-80, -232, W + 120, -232, W + 120, 84, -80, 84), WHITE);
        g.push(); g.clip(P(-80, -232, W + 120, -232, W + 120, 84, -80, 84)); spr(m(ARCANA + race - 1), 112, -134, 2.1f, 0xffd4d9e8); g.pop(); spr(m(820), 120, -112, .75f, 0xff8a94b4); g.text(cell(pack.persona, p.id, 1), 0, 66, 128, -14, BLACK, 0);
        spr(m(361), 130, 14, .95f, BLACK); float x = 208 + num(362, p.level, 2, 208, 8, 1.15f, BLACK, GHOST);
        if (p.next >= 0) { spr(m(375), x + 34, 4, .8f, BLACK); spr(m(376), x + 34, 26, .72f, BLACK); num(362, p.next, 1, x + 128, 12, 1, BLACK, GHOST); }
        if (n > 1) { spr(m(351), 44, -48, .9f, RED); g.push(); g.move(W - 40, 0); g.scale(-1, 1); spr(m(351), 0, -48, .9f, RED); g.pop(); g.text((persona + 1) + " / " + n, 0, 34, W - 130, 4, BLACK, 1); }
        for (int i = 0; i < 9; i++) {   // the affinity word: 256 null, 512 repel, 1024 drain, 2048 weak, 4096 resist
            float ix = 100 + i * 120, ik = .72f; int v = val(pack.persona, p.id, 9 + i), l = (v & 2048) != 0 ? 405 : (v & 4096) != 0 ? 406 : (v & 1024) != 0 ? 407 : (v & 512) != 0 ? 408 : (v & 256) != 0 ? 409 : 0; String e = m(381 + i);
            float mx = ix + g.w(e) * ik / 2; if (l == 405) g.poly(P(ix - 10, 100, ix + 104, 94, ix + 96, 230, ix - 18, 236), RED);
            spr(e, ix, 104, ik, WHITE); if (l == 0) mid(m(396), mx, 210, 0, .62f, WHITE); else mid(m(l), mx, 212, 0, .78f, l == 405 ? WHITE : CYAN);
        }
        g.pop(); hit(0, 0, 300, 330, () -> turn(-1)); hit(W - 300, 0, 300, 200, () -> turn(1));
        for (int i = 0; i < 5; i++) {
            float f = Math.min(1, p.stat[i] / 99f) * in(.1f + i * .03f), w = 300; g.push(); g.move(40, 404 + i * 36); g.turn(-2); spr(m(442 + i), 0, -14, .66f, WHITE); num(362, p.stat[i], 2, 60, -8, .6f, WHITE, 0x44ffffff);
            g.poly(P(150, 12, 150 + w, 12, 146 + w, 24, 146, 24), 0x66000a3c); g.fade(P(150, 12, 150 + w * f, 12, 146 + w * f, 24, 146, 24), 150, 0, BLUE, 151 + w * f, 0, CYAN); g.pop();
        }
        for (int i = 0; i < 8; i++) {
            float lw = 570, y = 584 + i * 47, sx = 22 - i * 3 - 620 * (1 - in(.08f + i * .02f)); int k = p.skill[i]; g.poly(P(sx + 8, y, sx + lw, y - 4, sx + lw - 10, y + 37, sx - 24, y + 41), k == 0 ? 0xb0000a50 : 0xf0000028);
            if (k == 0) mid(m(431), sx + lw / 2, y + 18, 0, .84f, 0x88ffffff); else { icon("spr/i" + icon(val(pack.skill, k, 2)), sx + 14, y + 4, 92); g.text(cell(pack.skill, k, 1), 0, 31, sx + 124, y + 30, WHITE, 0); cost(k, sx + lw - 130, y); }
        }
        if (p.slot == s.equipped) { mid(m(138), 1150, 876, 0, 1.2f, WHITE); mid(m(137), 1186, 832, 0, 1, WHITE); }
        else if (s.quiet || changeable()) {   // only where the game would take it
            g.push(); g.move(1004, 884); g.turn(tilt); g.poly(P(-196, -24, 226, -40, 200, 44, -226, 56), RED); g.poly(P(-186, -32, 216, -46, 190, 32, -214, 44), WHITE); mid(m(553), 4, -4, 0, .84f, BLACK); g.pop();
            hit(780, 810, 440, 140, () -> { if (s.battle == null) act.run("persona", p.id, p.slot, 0); else { send("change", p.id, p.slot, 0); command = 1; pick = 0; go(COMMAND); } });
        }
    }
    private void turn(int d) { int n = s.stock.size(); if (n > 0) { persona = (persona + d + n) % n; yaw = 0; shown = t - .1f; } }
    private void icon(String n, float x, float y, float w) { g.pic(n, x, y, w, w * g.h(n) / Math.max(1, g.w(n)), WHITE); }
    private static int icon(int attr) { return attr >= 0 && attr <= 8 ? 51 + attr : attr == 16 ? 60 : attr < 16 ? 63 : 61; }
    private void cost(int k, float x, float y) {
        int c = val(pack.skill, k, 6); if (c == 0) return;
        boolean hp = val(pack.skill, k, 5) == 1; g.poly(P(x + 8, y + 4, x + 112, y + 4, x + 104, y + 34, x, y + 34), BLACK); g.text(String.valueOf(c), 0, 30, x + 62, y + 30, hp ? CYAN : YELLOW, 1); spr(m(hp ? 197 : 194), x + 70, y + 12, 1, hp ? CYAN : YELLOW);
    }

    // ---- ITEM and SKILL: what heals, and whom
    private ArrayList<int[]> list(boolean items) {   // {id, count or caster, icon}
        ArrayList<int[]> l = new ArrayList<>();
        if (!items) { for (State.Member p : s.party) for (int k : p.heal) l.add(new int[]{k, p.id, icon(val(pack.skill, k, 2))}); return l; }
        for (int id : s.items.keySet()) {
            String[] r = pack.item.get(id); if (r == null || (val(pack.item, id, 4) & 2) == 0) continue;   // UsePlaceID: 2 from the menu, 4 in battle
            String h = r[r.length - 1]; boolean hp = h.contains("HP"), sp = h.contains("SP"); l.add(new int[]{id, s.items.get(id), hp && sp ? 0 : hp ? 1 : sp ? 2 : 3});
        }
        l.sort((a, b) -> val(pack.item, b[0], 2) - val(pack.item, a[0], 2)); return l;
    }
    /** One of the party: profile, name, level, HP and SP, as the menu's own strip. */
    private void strip(int i, float px, float py, float k, boolean on) {
        g.push(); g.move(px, py); g.scale(k, k);
        State.Member p = s.party.get(i); float x = 0, y = 0, w = 600, h = 124; int c = on ? BLACK : WHITE;
        if (on) g.poly(P(x + 250, y - 2, x + w + 20, y - 8, x + w - 10, y + h + 10, x + 70, y + h + 8, x + 70, y + h - 2), RED);
        g.pic(m((on ? 220 : 200) + (p.id < STRIP.length ? STRIP[p.id] : 0)), x, y, w, h, WHITE); g.push(); g.move(x + 38, y + 66); g.turn(-24); for (int o = 3; o >= 0; o -= 3) spr(m(i == 0 ? 240 : 241), o - 4, o, .7f, o > 0 ? on ? WHITE : BLACK : c); g.pop();
        g.text(name(p), 0, fit(name(p), 0, 38, 200), x + 250, y + 48, c, 0); spr(m(258), x + 462, y + 24, 1, c); num(248, p.level, 2, x + 490, y + 12, .9f, c, on ? GHOST : 0x55ffffff);
        for (int j = 0; j < 2; j++) {
            int v = j == 0 ? p.hp : p.sp, mx = j == 0 ? p.maxHp : p.maxSp, cc = on ? BLACK : j == 0 ? mx > 0 && v * 4 <= mx ? RED : CYAN : YELLOW; float sx = x + 240 + j * 162, sy = y + 60, f = mx > 0 ? Math.min(1, (float) v / mx) : 0;
            spr(m(259 + j), sx, sy + 20, 1.05f, cc); num(262, v, 3, sx + 34, sy, .92f, cc, on ? GHOST : 0x44ffffff); g.poly(P(sx, sy + 44, sx + 140, sy + 44, sx + 137, sy + 52, sx - 3, sy + 52), on ? 0xffc8d2dc : 0xff283040);
            g.poly(P(sx, sy + 44, sx + 140 * f, sy + 44, sx + 140 * f - 3, sy + 52, sx - 3, sy + 52), j == 0 ? 0xff14d2e6 : 0xffd2dc00);
        }
        g.pop();
    }
    private void goods(boolean items) {
        sea(items ? "item" : "skill", 0xff3cbeff, 0xff0514aa); ArrayList<int[]> l = list(items); int cur = items ? item : skill; if (cur >= l.size()) cur = 0;
        final int[] chosen = l.isEmpty() ? null : l.get(cur); String word = m(items ? 16 : 15); float[] slab = P(0, 0, W, 0, W, 60, 470, 232, 0, 262);
        mid(word, 330, 112, -7, 2.15f, 0x40ffffff); g.poly(slab, WHITE); g.push(); g.clip(slab); mid(word, 330, 112, -7, 2.15f, 0xffc3c9d8); g.pop();
        if (target < s.party.size()) {   // whose turn it is to be looked after: the status screen's eye strip
            String eye = "pc/g" + s.party.get(target).id; float e = in(0); g.poly(P(716, 0, W, 0, W, 40, 700, 160), RED); g.push(); g.clip(P(728, 0, W, 0, W, 32, 712, 148)); g.pic(eye, 690 + 80 * (1 - e), -74, 600, 600 * g.h(eye) / Math.max(1, g.w(eye)), WHITE); g.pop();
        }
        final boolean all = chosen != null && val(pack.skill, items ? val(pack.item, chosen[0], 7) : chosen[0], 9) == 1;   // its target is the party: member 0
        for (int i = 0; i < s.party.size(); i++) {
            State.Member p = s.party.get(i); float y = 316 + i * 152; strip(i, -30 - 640 * (1 - in(i * .04f)), y, 1, all || i == target);
            final int k = i; hit(0, y, 590, 140, () -> { if (target != k && !all) target = k; else if (chosen != null && s.quiet) act.run(items ? "item" : "skill", chosen[0], items ? 0 : chosen[1], all ? 0 : p.id); });   // a second tap uses it
        }
        float y0 = 250, rh = 74, max = Math.max(0, l.size() * rh - 440); scroll = Math.max(0, Math.min(max, scroll)); g.push(); g.clip(P(560, 224, W, 130, W, 704, 560, 704));
        for (int i = 0; i < l.size(); i++) {
            int[] r = l.get(i); float y = y0 + i * rh - scroll, x = 628 + 640 * (1 - in(i * .025f)); if (y < 60 || y > 720) continue;
            boolean on = i == cur; if (on) { g.poly(P(x - 14, y + 8, W, y - 2, W, y + 70, x - 32, y + 74), RED); g.poly(P(x - 4, y + 2, W, y - 8, W, y + 62, x - 22, y + 66), WHITE); } else g.poly(P(x + 4, y + 4, W, y - 2, W, y + 58, x - 12, y + 62), 0xa0000a50);
            icon("spr/i" + r[2], x + 4, y + 10, 124); g.text(cell(items ? pack.item : pack.skill, r[0], 1), 0, 36, x + 144, y + 46, on ? BLACK : ICE, 0);
            if (items) { g.poly(P(W - 118, y + 12, W - 14, y + 12, W - 22, y + 48, W - 126, y + 48), BLACK); spr(m(280), W - 106, y + 22, .62f, WHITE); num(281, r[1], 1, W - (r[1] > 9 ? 74 : 60), y + 16, .78f, WHITE, 0); } else cost(r[0], W - 126, y + 11);
            final int k = i; hit(600, y, 640, rh, () -> { if (items) item = k; else skill = k; });
        }
        g.pop(); if (chosen == null) empty(920, 450, 1.8f); else { String[] r = (items ? pack.item : pack.skill).get(chosen[0]); info(r == null ? "" : r[r.length - 1], 640, 764, 570, CYAN); }
        if (s.quiet) guide(items ? 566 : 562, 500);
    }

    // ---- a battle: BATTLE, the status screen's slashes under the Shadows, and COMMAND, the game's own command words
    static final int[] AILS = {1, 261, 2, 271, 3, 269, 4, 275, 5, 273, 6, 265, 7, 263, 8, 267}, FOUND = {0, 409, 408, 407, 405, 406, 0};   // ailment bit, its word; affinity -> its word
    static final int[] WORDS = {116, 115, 114, 118, 119, 117}, KEYS = {0, 2, 3, 5, 4, 1};   // attack, skill, item, Theurgy, shift, guard: the word, and its bit of what the game allows
    // The bag's pages, by the game's own order of its items (item table, column 2)
    private static final String[] BAG = {"HEAL", "SP", "REVIVE / CURE", "ATTACK", "SUPPORT"};
    private static int page(int order) { return order >= 600 && order < 700 || order >= 900 ? 0 : order >= 800 ? 1 : order >= 500 ? 2 : order >= 430 ? 3 : 4; }
    private int page, take;   // take: the item chosen, by its number and not its line, as a used up one moves the others
    private int command, pick, refused; private float sent = -9, nope = -9;
    private static String b(int i) { return "spr/b" + i; }
    private boolean changeable() { State.Battle f = s.battle; if (f == null || !f.choosing()) return false; State.Unit u = f.unit(f.who); return u != null && u.id == 1 && f.menu != 5 && (f.keys & 1 << 2) != 0 && (f.keys & 1 << 6) == 0; }
    private ArrayList<State.Unit> side(boolean foes) { ArrayList<State.Unit> l = new ArrayList<>(); if (s.battle != null) for (State.Unit u : s.battle.unit) if (u.foe == foes) l.add(u); return l; }
    /** A Shadow's name, with a letter where there are more of its kind; one of the party's own. */
    private String name(State.Unit u) {
        if (!u.foe) return u.id == 1 && !s.name.isEmpty() ? s.name : cell(pack.player, u.id, 1);
        int same = 0, at = 0; for (State.Unit o : s.battle.unit) if (o.foe && o.id == u.id) { if (o == u) at = same; same++; }
        return cell(pack.enemy, u.id, 1) + (same > 1 ? " " + (char) ('A' + at) : "");
    }
    /** Their face from the party panel: well, hurt, frozen or down; a Shadow's mark for the others. */
    private void face(State.Unit u, float x, float y, float h, int tint) {
        if (u.foe) { mid("spr/mi7", x + h * .5f, y + h * .5f, 0, h * .8f / Math.max(1, g.h("spr/mi7")), tint); return; }
        int n = 80 + 20 * (u.id - 1); String f = "spr/p" + (n + (u.out() ? 6 : (u.ailing & 1 << 6) != 0 ? 5 : u.hp * 4 <= u.maxHp ? 1 : 0)); spr(f, x, y, h / Math.max(1, g.h(f)), tint);
    }
    private void gauge(float x, float y, float w, float h, float f, int c) { g.poly(P(x, y, x + w, y, x + w - h * .5f, y + h, x - h * .5f, y + h), 0xff10184a); f = Math.max(0, Math.min(1, f)); if (f > 0) g.poly(P(x, y, x + w * f, y, x + w * f - h * .5f, y + h, x - h * .5f, y + h), c); }
    /** Ailments, then what is raised or lowered. */
    private void condition(State.Unit u, float x, float y, float k, float room) {
        float x1 = x + room; if ((u.ailing & 1 << 20) != 0 && !u.out()) { g.poly(P(x, y + 6 * k, x + 104 * k, y, x + 98 * k, y + 40 * k, x - 6 * k, y + 44 * k), YELLOW); g.text("DOWN", 1, 28 * k, x + 49 * k, y + 32 * k, BLACK, .5f); x += 116 * k; }
        for (int i = 0; i < AILS.length; i += 2) if ((u.ailing & 1 << AILS[i]) != 0 && x + 110 * k < x1) { spr(b(AILS[i + 1] + 1), x, y - 24 * k, .8f * k, RED); spr(b(AILS[i + 1]), x, y - 24 * k, .8f * k, WHITE); x += 132 * k; }
        for (int i = 0; i < 3; i++) if (u.up[i] != 0 && x + 90 * k < x1 + 20) { boolean up = u.up[i] > 0; spr(b(289 + i), x, y - 2, .72f * k, BLACK); spr(b(285 + i), x, y - 2, .72f * k, up ? CYAN : 0xffff7a8c); spr(b(up ? 278 : 282), x + 72 * k, y + 2, .34f * k, up ? CYAN : RED); x += 112 * k; }
    }
    /** What is known of a Shadow's affinities: nine signs, each over what the party found out. */
    private void known(State.Unit u, float x, float y, float w, float k) {
        for (int i = 0; i < 9; i++) {
            int v = u.affinity[i < 7 ? i : i + 1], c = i % 5; float cw = w / 5, cx = x + cw * (c + .5f + (i > 4 ? .5f : 0)), cy = y + (i > 4 ? 88 * k : 0); String e = m(381 + i);
            if (v == 4) g.poly(P(cx - cw * .48f, cy - 34 * k, cx + cw * .5f, cy - 40 * k, cx + cw * .44f, cy + 44 * k, cx - cw * .52f, cy + 48 * k), RED);
            float ek = Math.min(52 * k / Math.max(1, g.h(e)), cw * .8f / Math.max(1, g.w(e))); mid(e, cx, cy - 8 * k, 0, ek, v == 6 ? 0x60ffffff : v == 0 ? 0xb0ffffff : WHITE);
            if (v == 6) mid(b(62), cx, cy - 8 * k, 0, 34 * k / Math.max(1, g.h(b(62))), 0xd0ffffff); else if (v > 0 && v < 6) { String t = m(FOUND[v]); mid(t, cx, cy + 28 * k, 0, Math.min(.6f * k, cw * .92f / Math.max(1, g.w(t))), v == 4 ? WHITE : CYAN); }
        }
    }
    private void battle() {
        State.Battle f = s.battle; sea("status", 0xff1450ff, 0xff020a50); if (f == null) return;
        ArrayList<State.Unit> foes = side(true), us = side(false); int n = foes.size(), m = us.size(); float a = in(0);
        for (int i = 0; i < n; i++) {   // the Shadows, on black slashes
            State.Unit u = foes.get(i); float cw = Math.min(520, (float) (W - 40) / n), x = (W - cw * n) / 2 + i * cw + 20, up = -460 * (1 - in(i * .04f)), k = Math.min(1.3f, cw / 290); boolean at = f.target == u.uid && f.choosing(), on = f.who == u.uid; float[] v = P(x + 16, 0, x + cw - 6, 0, x + cw - 40, 424, x - 18, 440);
            g.push(); g.move(0, up); g.poly(v, 0xe0000008); g.push(); g.clip(v); g.fade(v, 0, 0, 0xff8c0a16, 0, 430, 0xff06000a); mid("spr/mi7", x + cw * .62f, 210, -8, 260 / Math.max(1, g.h("spr/mi7")), 0x20ffffff); g.pop(); edge(v, at || on ? 7 : 3, at ? YELLOW : on ? WHITE : RED);
            g.push(); g.move(x + 6, 24); g.turn(-2.5f); banner(name(u), 0, 0, cw - 34, 50, at); g.pop();
            spr(m(259), x + 16, 82, 1.05f, CYAN); gauge(x + 58, 84, cw - 112, 17, u.maxHp > 0 ? (float) u.hp / u.maxHp : 0, u.hp * 4 <= u.maxHp ? RED : CYAN); condition(u, x + 14, 124, Math.min(1, k), cw - 60); known(u, x - 2, 232, cw - 40, k); g.pop();
            hit(x, 0, cw, 430, () -> { if (f.choosing()) go(COMMAND); });
        }
        if (n == 0) empty(W / 2f, 220, 2);
        g.push(); g.move(-900 * (1 - a), 0); g.poly(P(0, 462, W, 440, W, 526, 0, 548), RED); g.poly(P(0, 468, W, 446, W, 519, 0, 541), BLACK); State.Unit now = f.unit(f.who);   // whose turn, and who follows
        if (now != null) { face(now, 14, 448, 92, WHITE); g.push(); g.move(136, 516); g.turn(-1); g.text(name(now), 0, fit(name(now), 0, 42, 300), 0, 0, now.foe ? 0xffff7a8c : CYAN, 0); g.pop(); }
        float ox = 480; for (int i = 0; i < f.order.length && ox < W - 90; i++) { State.Unit u = f.unit(f.order[i]); if (u == null) continue; g.poly(P(ox, 486 - ox * .017f, ox + 18, 497 - ox * .017f, ox, 508 - ox * .017f), RED); face(u, ox + 26, 464 - ox * .017f, 70, i == 0 ? WHITE : 0xc0ffffff); ox += 122; }
        g.pop(); if (m == 0) return;
        float lean = 60, top = 556, cw = (W - lean) / (float) m, gap = 6;
        for (int i = 0; i < m; i++) {   // the party, as the status screen has them
            State.Unit p = us.get(i); float x = lean + i * cw, x0 = i == 0 ? -lean : x, x1 = i == m - 1 ? W + lean * 2 : x + cw, up = 460 * (1 - in(i * .05f)); boolean on = p.uid == f.who, out = p.out(), low = p.hp * 4 <= p.maxHp; int col = p.id < COLOR.length ? COLOR[p.id] : BLUE; String art = "pc/c" + p.id;
            float[] v = P(x0 + gap, top - 6 - x0 * .017f, x1 - gap, top - 6 - x1 * .017f, x1 - lean - gap, 985, x0 - lean + gap, 985); g.push(); g.move(0, up); g.push(); g.clip(v); g.fade(v, 0, top, out ? 0xff30303c : col, 0, 940, 0xff000014);
            mid("pc/s" + p.id, x + cw / 2 - 40, 760, 0, 700 / Math.max(1, g.h("pc/s" + p.id)), 0x90ffffff); float ck = 470 / Math.max(1, g.h(art)); spr(art, x + cw * .5f - 16 - g.w(art) * ck / 2, top - 2, ck, out ? 0xff505868 : WHITE); g.fade(P(x0 - lean, 680, x1, 680, x1, 985, x0 - lean, 985), 0, 680, 0x00000014, 0, 830, 0xf4000014); g.pop();
            if (on) edge(v, 9, YELLOW); float w = cw - 50; g.push(); g.move(x - 14, 776); g.turn(-4); g.poly(P(-14, 6, w + 12, 0, w, 54, -26, 60), on ? YELLOW : RED); g.poly(P(-8, 0, w + 6, -6, w - 6, 46, -20, 52), WHITE); g.text(name(p), 0, fit(name(p), 0, 38, w - 24), 4, 37, BLACK, 0);
            for (int b = 0; b < 2; b++) {
                int val = b == 0 ? p.hp : p.sp, mx = b == 0 ? p.maxHp : p.maxSp, c = b == 0 ? low ? RED : CYAN : YELLOW; float y = 64 + b * 50; spr(m(259 + b), -b * 4, y + 12, 1.05f, c); num(262, val, 3, 38 - b * 4, y, .74f, b == 0 && low ? RED : WHITE, 0x55ffffff); gauge(126, y + 18, w - 134, 12, mx > 0 ? (float) val / mx : 0, c);
            }
            g.pop(); if (out) mid("spr/p" + (86 + 20 * (p.id - 1)), x + cw * .5f - 10, 660, 0, 1, WHITE); else condition(p, x + 4, 700, .82f, cw - 20);
            if (p.gauge > 0) { boolean full = p.gauge >= 1000; gauge(x - 22, 948, cw - 58, 8, p.gauge / 1000f, full ? 0xffff5ae0 : 0xffa03cff); }   // the Theurgy gauge
            g.pop(); hit(x - lean * .5f, top, cw, 400, () -> { if (f.choosing()) go(COMMAND); });
        }
    }
    private void send(String what, int a, int b, int c) { if (t - sent < .8f) return; sent = t; act.run(what, a, b, c); }
    private int bags;
    /** Would the item do anything for this one? What it restores is full, or there is nothing to cure. */
    private boolean helps(int[] r, State.Unit q) {
        if (command != 2 || r == null || q.foe || q.out()) return true; boolean hp = val(pack.skill, r[5], 7) != 0; return page == 0 ? q.hp < q.maxHp : page == 1 ? q.sp < q.maxSp || hp && q.hp < q.maxHp : page != 2 || q.ailing != 0;
    }
    /** The chosen command's rows: {id, count or cost, icon, the cost's kind, payable, the skill behind it}. */
    private ArrayList<int[]> rows() {
        ArrayList<int[]> l = new ArrayList<>(); State.Battle f = s.battle;
        if (command == 1) for (int[] u : f.use) l.add(new int[]{u[0], u[1], icon(val(pack.skill, u[0], 2)), u[2], u[3], u[0]});
        if (command == 3) for (int k : f.special) l.add(new int[]{k, 0, icon(val(pack.skill, k, 2)), 0, 1, k});
        if (command == 2) {
            for (int id : s.items.keySet()) if (pack.item.get(id) != null && (val(pack.item, id, 4) & 4) != 0) { int sk = val(pack.item, id, 7); l.add(new int[]{id, s.items.get(id), icon(val(pack.skill, sk, 2)), 0, 1, sk}); }
            l.sort((x, y) -> val(pack.item, y[0], 2) - val(pack.item, x[0], 2)); bags = 0; for (int[] r : l) bags |= 1 << page(val(pack.item, r[0], 2));
            if (bags != 0 && (bags >> page & 1) == 0) { page = Integer.numberOfTrailingZeros(bags); scroll = 0; } l.removeIf(r -> page(val(pack.item, r[0], 2)) != page);
            pick = -1; for (int i = 0; i < l.size(); i++) if (l.get(i)[0] == take) pick = i;
        }
        return l;
    }
    /** Whom the chosen move can take, into "to": who has fallen only for what revives. True: nobody to pick, it takes them all or itself. */
    private boolean targets(int[] r, ArrayList<State.Unit> to) {
        int area = command == 0 ? 2 : command == 4 ? 1 : command == 5 || r == null ? 0 : val(pack.skill, r[5], 10), kind = command == 0 || command > 3 || r == null ? 0 : val(pack.skill, r[5], 9);   // area 1 the party, 2 the Shadows; kind 0 one, else all
        boolean up = r != null && command < 4 && val(pack.skill, r[5], 7) == 11;
        if (area == 1 || area == 2) to.addAll(side(area == 2)); if (area == 1 && kind == 0) to.removeIf(x -> x.out() != up || command == 4 && x.uid == s.battle.who); return kind != 0 || area != 1 && area != 2;
    }
    /** A tap on a move does it at once, unless there is somebody to pick: then the boxes below ask. They always ask for an item: a slip would use it up. */
    private void choose() {
        if (command == 2) return;
        State.Battle f = s.battle; if (f == null || !f.choosing() || (f.keys >> KEYS[command] & 1) == 0) return; ArrayList<int[]> l = rows(); boolean list = command >= 1 && command <= 3; if (list && (pick >= l.size() || l.get(pick)[4] == 0)) return;
        ArrayList<State.Unit> to = new ArrayList<>(); boolean all = targets(list ? l.get(pick) : null, to); if (!all && to.isEmpty()) return; if (all || to.size() == 1) fire(all ? -1 : to.get(0).uid);
    }
    private void fire(int who) {
        ArrayList<int[]> l = rows(); int id = command >= 1 && command <= 3 && pick >= 0 && pick < l.size() ? l.get(pick)[0] : 0; if (command == 2 && id == 0) return; take = 0;
        send(new String[]{"attack", "cast", "throw", "theurgy", "shift", "guard"}[command], id, 0, command == 5 ? -1 : who);
    }
    /** The dark red banner the game writes a Shadow's name on, its corners bright. */
    private void banner(String n, float x, float y, float w, float h, boolean at) {
        g.poly(P(x, y, x + w, y - 5, x + w, y + h - 5, x, y + h), 0xffd2281e); g.poly(P(x, y + h * .34f, x + w * .42f, y - 2, x + w * .9f, y - 4, x + w, y + h * .5f, x + w, y + h - 5, x + w * .2f, y + h, x, y + h * .62f), at ? 0xff7a0a06 : 0xff460604);
        float z = fit(n, 0, h * .74f, w - 24); g.text(n, 0, z, x + w / 2, y + h * .5f + z * .3f, WHITE, .5f);
    }
    /** A ring's piece round (x, y), thin at both ends like the game's. */
    private float[] arc(float x, float y, float r, float thick, float from, float to) {
        int n = 24; float[] v = new float[n * 4 + 4]; for (int i = 0; i <= n; i++) { double a = Math.toRadians(from + (to - from) * i / n); float in = r - thick * (float) Math.sin(Math.PI * i / n); int j = v.length - 2 - 2 * i; v[2 * i] = x + r * (float) Math.cos(a); v[2 * i + 1] = y + r * (float) Math.sin(a); v[j] = x + in * (float) Math.cos(a); v[j + 1] = y + in * (float) Math.sin(a); } return v;
    }
    private void command() {
        State.Battle f = s.battle; sea("skill", 0xff1450ff, 0xff020a50); if (f == null) return;
        State.Unit u = f.unit(f.who); boolean mine = f.choosing(), busy = t - sent < .8f; float a = in(0);
        if (u != null && !u.foe) {   // who chooses, as a blue shape like the game's own Theurgy screen
            String c = "pc/c" + u.id; float k = 1000 / Math.max(1, g.h(c)); g.push(); g.clip(P(420, 100, W, 60, W, 720, 420, 720)); g.push(); g.move(120 * (1 - a), 0); spr("pc/s" + u.id, 900 - g.w("pc/s" + u.id) * k / 2, 90, k, 0x500000a0); spr(c, 960 - g.w(c) * k / 2, 90, k, 0x702850ff); g.pop(); g.pop();
        }
        g.push(); g.move(-40, 150); g.turn(-7); spr(b(125), -20, 560, 5.2f, 0x142ec8ff); g.pop();
        g.poly(arc(150, 452, 420 * a, 74, -74, 74), 0xff1ea0ff); g.poly(arc(150, 452, 330 * a, 10, -80, 80), 0xb05cf6ff);   // the ring behind the words
        g.push(); g.move(0, -220 * (1 - a)); g.poly(P(0, 0, W, 0, W, 128, 0, 196), RED); g.poly(P(0, 0, W, 0, W, 118, 0, 185), WHITE);
        if (u != null) {
            if (!u.foe) { String eye = "pc/g" + u.id; float[] v = P(760, 0, W, 0, W, 118, 690, 148); g.push(); g.clip(v); g.pic(eye, 700, -70, 560, 560 * g.h(eye) / Math.max(1, g.w(eye)), WHITE); g.pop(); g.poly(P(736, 0, 758, 0, 688, 148, 662, 150), BLUE); }
            g.push(); g.move(26, 74); g.turn(-3); g.text(name(u), 0, fit(name(u), 0, 58, 330), 0, 0, BLACK, 0);
            if (!u.foe) for (int b = 0; b < 2; b++) { int v = b == 0 ? u.hp : u.sp, mx = b == 0 ? u.maxHp : u.maxSp, c = b == 0 ? u.hp * 4 <= u.maxHp ? RED : 0xff14b4dc : 0xffb4be00; float x = b * 300; spr(m(259 + b), x, 42, 1.2f, BLACK); num(262, v, 3, x + 42, 22, .9f, u.hp * 4 <= u.maxHp && b == 0 ? RED : BLACK, GHOST); gauge(x + 146, 46, 124, 14, mx > 0 ? (float) v / mx : 0, c); }
            g.pop();
        }
        g.pop();
        if (f.menu == 5) {   // the game asks: an all-out attack
            float beat = .5f + .5f * (float) Math.sin(t * 7);
            g.push(); g.move(W / 2f, 450); g.turn(-9); g.poly(P(-820, -210, 820, -230, 820, 190, -820, 210), RED); g.poly(P(-820, -186, 820, -206, 820, 166, -820, 186), BLACK); for (int i = -1; i < 2; i += 2) g.poly(P(i * 420, -200, i * 760, -205, i * 640, 180, i * 540, 182), 0xff64000e); float ak = 2.3f + .1f * beat; mid(b(255), -264f * ak, -6f * ak, 0, ak, WHITE); g.pop();
            for (int i = 0; i < 2; i++) {
                final int yes = 1 - i; float x = 330 + i * 580, y = 800, o = i == 0 ? 10 * beat : 0; g.poly(P(x - 262 - o, y - 66, x + 276 + o, y - 98 - o, x + 246 + o, y + 80, x - 284 - o, y + 94 + o), i == 0 ? RED : 0xff1ea0ff); g.poly(P(x - 236, y - 58, x + 246, y - 84, x + 224, y + 62, x - 254, y + 76), i == 0 ? WHITE : NIGHT); mid(b(256 + i), x + (i == 0 ? 88 : 13), y, -4, i == 0 ? 1.6f : 1.1f, i == 0 ? BLACK : ICE);
                hit(x - 270, y - 100, 540, 200, () -> send("answer", yes, 0, -1));
            }
            return;
        }
        for (int i = 0; i < 6; i++) {   // the commands, on the ring; the chosen one on the menu's cursor
            boolean can = mine && (f.keys >> KEYS[i] & 1) != 0, on = i == command && can; float d = i - 2.5f, x = 262 - d * d * 11 - 560 * (1 - in(i * .03f)), y = 250 + i * 80, turn = d * 2.2f; String w = b(WORDS[i]); float k = (on ? 84 : 62) / Math.max(1, i == 0 || i == 1 ? g.h(w) * .62f : g.h(w) * .8f);
            g.push(); g.move(x, y); g.turn(turn);
            if (on) { g.poly(P(-300, 34, 236, -52, 190, 52), RED); g.poly(P(-290, 22, 214, -46, 174, 38), WHITE); } else mid(w, 4, 5, 0, k, 0x90000028);
            mid(w, 0, 0, 0, k, on ? NIGHT : can ? WHITE : 0x60a8b4e0); g.pop();
            final int n = i; if (can) hit(0, y - 40, 470, 80, () -> { if (command != n) { command = n; pick = 0; take = 0; scroll = 0; } if (n == 0 || n > 3) choose(); });
        }
        ArrayList<int[]> l = rows(); if (pick >= l.size()) pick = 0;
        boolean bag = command == 2 && !l.isEmpty(); float y0 = bag ? 272 : 214, rh = 70, high = 650 - y0, max = Math.max(0, l.size() * rh - high); scroll = Math.max(0, Math.min(max, scroll)); int[] r = pick < 0 || l.isEmpty() ? null : l.get(pick); boolean can = mine && (f.keys >> KEYS[command] & 1) != 0;
        if (command >= 1 && command <= 3) {
            g.push(); g.clip(bag ? P(480, 268, W, 264, W, 660, 480, 660) : P(480, 204, W, 166, W, 660, 480, 660));
            for (int i = 0; i < l.size(); i++) {
                int[] q = l.get(i); float y = y0 + i * rh - scroll, x = 540 + 700 * (1 - in(Math.min(8, i) * .02f)); if (y < 100 || y > 670) continue; boolean on = i == pick, pay = q[4] != 0; if (on) { g.poly(P(x - 14, y + 8, W, y - 2, W, y + 66, x - 32, y + 70), RED); g.poly(P(x - 4, y + 2, W, y - 8, W, y + 58, x - 22, y + 62), WHITE); } else { g.poly(P(x + 4, y + 4, W, y - 2, W, y + 54, x - 12, y + 58), 0xd0000a50); g.poly(P(x + 4, y + 4, x + 12, y + 4, x - 4, y + 58, x - 12, y + 58), 0xff1ea0ff); }
                icon("spr/i" + q[2], x + 4, y + 8, 118); String nm = cell(command == 2 ? pack.item : pack.skill, q[0], 1); int weak = 0, at = val(pack.skill, q[5], 2); if (at >= 0 && at < 10) for (State.Unit e : f.unit) if (e.foe && e.affinity[at] == 4 && val(pack.skill, q[5], 10) == 2) weak++;
                g.text(nm, 0, fit(nm, 0, 34, weak > 0 ? 290 : 390), x + 138, y + 43, on ? pay ? BLACK : 0xff8a94b4 : pay ? ICE : 0xff5a6490, 0); if (weak > 0) mid(b(97), x + 500, y + 28, 0, .5f, WHITE);
                if (command == 2) { g.poly(P(W - 118, y + 10, W - 14, y + 10, W - 22, y + 46, W - 126, y + 46), BLACK); spr(m(280), W - 106, y + 20, .62f, WHITE); num(281, q[1], 1, W - (q[1] > 9 ? 74 : 60), y + 14, .78f, WHITE, 0); }
                else if (q[1] > 0) { int c = !pay ? RED : q[3] == 1 ? CYAN : YELLOW; g.poly(P(W - 118, y + 12, W - 14, y + 12, W - 22, y + 42, W - 126, y + 42), BLACK); g.text(String.valueOf(q[1]), 0, 30, W - 62, y + 38, c, 1); spr(m(q[3] == 1 ? 197 : 194), W - 56, y + 20, 1, c); }
                final int n = i; if (y > y0 - 64 && y < 640) hit(500, y, 740, rh, () -> { pick = n; take = q[0]; choose(); });
            }
            g.pop(); if (bag) {   // the bag's pages; one without items is dark
                float px = 512, gap = 8, wide = 0; for (String w : BAG) wide += g.width(w, 0, 27) + 26; float more = Math.max(0, (W - 6 - px - wide - 4 * gap) / BAG.length);
                for (int i = 0; i < BAG.length; i++) {
                    final int n = i; float w = g.width(BAG[i], 0, 27) + 26 + more; boolean on = i == page, some = (bags >> i & 1) != 0; if (on) g.poly(P(px + 4, 210, px + w + 8, 206, px + w, 264, px - 6, 266), RED); g.poly(P(px + 8, 212, px + w + 2, 208, px + w - 6, 256, px, 258), on ? WHITE : 0xd0000a50);
                    g.text(BAG[i], 0, 27, px + w / 2, 243, on ? NIGHT : some ? ICE : 0xff5a6490, .5f); if (some) hit(px - 4, 196, w + gap, 74, () -> { if (page != n) { page = n; take = 0; scroll = 0; } }); px += w + gap;
                }
            }
            if (l.isEmpty()) empty(880, 400, 1.6f);
            else if (r == null) say("Choose an item.");
            else { String[] d = (command == 2 ? pack.item : pack.skill).get(r[0]); if (d != null) { g.poly(P(520, 660, W, 654, W, 702, 508, 704), 0xb0000014); float z = fit(d[d.length - 1], 0, 28, 640); g.text(d[d.length - 1], 0, z, 540, 690, CYAN, 0); } }
        } else { g.push(); g.move(870, 400); g.turn(-9); g.poly(P(-330, -74, 420, -92, 420, 80, -350, 96), 0x90000a50); g.poly(P(-330, -74, 420, -92, 420, -86, -332, -67), CYAN); mid(b(WORDS[command]), 20, 0, 0, 2.2f, WHITE); g.pop(); }
        if (t - nope < 2.2f) { float e = ease((t - nope) / .2f); g.push(); g.move(W * (1 - e), 0); g.poly(P(470, 566, W, 540, W, 640, 440, 652), RED); g.poly(P(486, 572, W, 548, W, 630, 458, 642), BLACK); g.text("That can't be done now.", 0, 42, 850, 612, WHITE, .5f); g.pop(); }
        if (can && bag && r != null) { ArrayList<State.Unit> to = new ArrayList<>(); if (!targets(r, to) && to.isEmpty()) say("Nobody is down."); }
        if (!can || (r == null && command >= 1 && command <= 3)) return;
        int attr = command == 0 || r == null ? -1 : val(pack.skill, r[5], 2); ArrayList<State.Unit> to = new ArrayList<>(); boolean all = targets(r, to), pay = r == null || r[4] != 0; if (!all && to.isEmpty()) return;
        boolean ask = (command == 2 || !all && to.size() > 1) && pay && !busy; float beat = ask ? .5f + .5f * (float) Math.sin(t * 7) : 0;
        int n = to.isEmpty() || command == 2 && all ? 1 : to.size(); float cw = (W - 30) / (float) n, z0 = 716;
        for (int i = 0; i < n; i++) {   // a tap on whom it is for does it
            State.Unit q = to.isEmpty() || command == 2 && all ? null : to.get(i); boolean good = q == null || helps(r, q); float x = 24 + i * cw, up = 260 * (1 - in(.08f + i * .03f)), o = 5 * beat; float[] v = P(x + 14, z0 + 10, x + cw - 4, z0 - 4, x + cw - 30, 942, x - 12, 950); int tint = !pay || busy || !good ? 0x70ffffff : WHITE; g.push(); g.move(0, up);
            g.poly(P(x + 6 - o, z0 + 4 - o, x + cw + 4 + o, z0 - 12 - o, x + cw - 24 + o, 950 + o, x - 22 - o, 958 + o), !pay || !good ? 0xff5a6490 : ask ? YELLOW : q != null && q.foe ? RED : CYAN); g.poly(v, q == null ? RED : BLACK);
            if (q == null) { mid(b(256), x + cw / 2 + 80, 815, -5, 1.7f + .1f * beat, tint); if (command == 2) g.text(val(pack.skill, r[5], 10) == 2 ? "All foes" : "Everyone", 0, 34, x + cw / 2, 926, WHITE, .5f); }
            else {
                g.push(); g.clip(v); boolean low = q.hp * 4 <= q.maxHp; int col = q.foe ? 0xff6e0612 : q.id < COLOR.length ? COLOR[q.id] : BLUE; g.fade(v, x, 0, 0xff000008, x + cw, 0, col);
                if (q.foe) { mid("spr/mi7", x + cw * .72f, 836, -8, 250 / Math.max(1, g.h("spr/mi7")), 0x38ffffff); for (int j = 0; j < 4; j++) g.poly(P(x + cw * .5f + j * 46, 960, x + cw * .5f + j * 46 + 14, 960, x + cw * .5f + j * 46 + 104, 700, x + cw * .5f + j * 46 + 90, 700), 0x30000000); }
                else { String c = "pc/c" + q.id; float k = 420 / Math.max(1, g.h(c)); spr(c, x + cw * .66f - g.w(c) * k / 2, 712, k, q.out() ? 0xff505868 : tint); }
                g.pop(); String nm = name(q); g.push(); g.move(x + 20, 742); g.turn(-2.5f); if (q.foe) banner(nm, -8, -16, Math.min(cw - 56, 400), 46, f.target == q.uid); else { float w = Math.min(cw - 50, 240); g.poly(P(-14, -20, w, -28, w - 14, 24, -24, 30), col); g.poly(P(-8, -24, w - 6, -32, w - 18, 16, -18, 22), WHITE); g.text(nm, 0, fit(nm, 0, 34, w - 28), 2, 9, BLACK, 0); } g.pop();
                if (!q.foe && bag && page == 1) {   // SP is what counts, HP beside it where the item restores both
                    boolean both = val(pack.skill, r[5], 7) != 0; for (int j = both ? 0 : 1; j < 2; j++) { float y = both ? 794 + j * 46 : 804; int now = j == 0 ? q.hp : q.sp, mx = j == 0 ? q.maxHp : q.maxSp, c = j == 0 ? low ? RED : CYAN : YELLOW; spr(m(259 + j), x + 12, y + 8, .95f, c); num(262, now, 3, x + 52, y - 4, .7f, WHITE, 0x55ffffff); gauge(x + 12, y + 34, Math.min(cw - 64, 420), 9, mx > 0 ? (float) now / mx : 0, c); }
                    if (!both) condition(q, x + 8, 880, .8f, cw * .55f); if (ask && good) go(x, cw, beat); if (!good) full(x, cw); g.pop(); final int who = q.uid; if (pay && mine && good) hit(x, z0, cw, 236, () -> fire(who)); continue;
                }
                if (!q.foe) { spr(m(259), x + 12, 812, 1.05f, low ? RED : CYAN); num(262, q.hp, 3, x + 52, 798, .8f, low ? RED : WHITE, 0x55ffffff); }
                gauge(x + 12, 842, Math.min(cw - 64, 420), 15, q.maxHp > 0 ? (float) q.hp / q.maxHp : 0, low ? RED : CYAN); int k = attr >= 0 && attr < 10 && q.foe ? q.affinity[attr] : 0; if (k == 4) mid(b(97), x + Math.min(cw * .3f, 110), 902, -3, Math.min(.8f, cw * .5f / Math.max(1, g.w(b(97)))), WHITE); else if (k > 0 && k < 6) mid(m(FOUND[k]), x + 80, 902, 0, 1.1f, 0xffff7a8c); else condition(q, x + 8, 880, .8f, cw * .55f);
                if (ask && good) go(x, cw, beat); if (!good) full(x, cw);
            }
            g.pop(); final int who = all || q == null ? -1 : q.uid; if (pay && mine && good) hit(x, z0, cw, 236, () -> fire(who));
        }
    }
    private void go(float x, float cw, float beat) { float k = Math.min(.95f, cw / 330) * (1 + .08f * beat); g.push(); g.move(x + cw - 92, 902); g.turn(-6); g.scale(k, k); g.poly(P(-84, -30, 78, -40, 62, 34, -98, 42), RED); mid(b(256), -8, 1, 0, 52 / Math.max(1, g.h(b(256))), WHITE); g.pop(); }
    /** On whom the item would do nothing for. */
    private void full(float x, float cw) { g.poly(P(x + 6, 886, x + cw - 32, 878, x + cw - 36, 918, x + 2, 926), 0xe0000014); g.text("No need", 0, 28, x + cw / 2 - 14, 912, 0xffa8b4e0, .5f); }
    private void say(String w) { g.poly(P(300, 806, W, 790, W, 860, 280, 872), 0xb0000014); g.text(w, 0, 38, 770, 846, ICE, .5f); }

    // ---- touch: 0 down, 1 move, 2 up, in the screen's 1240x1080
    public synchronized void touch(int what, float x, float y) {
        if (what == 0) { downX = x; downY = dragY = y; dragX = x; moved = false; spin = screen == PERSONA && figure && x > 600 && y > 250 && y < 950; return; }
        if (what == 1) {
            if (Math.abs(x - downX) + Math.abs(y - downY) > 56) moved = true;   // a finger rolls a few millimetres in a tap
            if (moved && Math.abs(y - downY) > Math.abs(x - downX)) scroll -= y - dragY;
            if (moved && screen == MAP) { panX += x - dragX; panY += y - dragY; }
            if (moved && spin) yaw += (x - dragX) * .009f;
            dragY = y; dragX = x; return;
        }
        if (moved) { if (!spin && screen == PERSONA && Math.abs(x - downX) > 140) turn(x < downX ? 1 : -1); return; }
        for (int i = hits.size() - 1; i >= 0; i--) { Hit h = hits.get(i); if (x >= h.x && x < h.x + h.w && y >= h.y && y < h.y + h.h) { h.r.run(); return; } }
    }
}
