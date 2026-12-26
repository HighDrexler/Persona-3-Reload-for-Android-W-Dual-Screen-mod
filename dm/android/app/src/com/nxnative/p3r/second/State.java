package com.nxnative.p3r.second;

import java.util.ArrayList;
import java.util.TreeMap;

/** What the game is doing now, as the companion shows it. What is not known is empty or negative, and is drawn as the game draws an empty place. */
public final class State {
    public static final int NONE = 0, TOWN = 1, TARTARUS = 2;
    public static final class Member { public int id, level, hp, maxHp, sp, maxSp, persona; public final ArrayList<Integer> heal = new ArrayList<>(); }
    public static final class Stock { public int slot, id, level, next = -1; public final int[] stat = new int[5], skill = new int[8]; }
    public int mode, money = -1, equipped = -1;   // equipped: the place in the stock, which may have gaps
    public boolean quiet;                              // the party walks about: the game takes what a touch asks for
    /** The floor: rooms entered {kind, variation, x, y, yaw, walls' yaws ...} and what is in them {sprite, x, y, yaw}, in the game's units (a room is 3200 square, x right, y down). area 1..6 Tartarus' blocks; answer: Episode Aigis, with its design. */
    public int floor = -1, area, design; public boolean answer; public int[] you; public final ArrayList<int[]> room = new ArrayList<>(), mark = new ArrayList<>();
    /** Where that is, as the game numbers its places ("201_102_000"), null when not told; the hero's name, empty when not told. */
    public String place, name = "";
    /** Someone in a battle. uid: the battle's number for them; ailing: a bit each, 0 out cold, 1 charm, 2 distress, 3 confusion, 4 fear, 5 rage, 6 freeze, 7 shock, 8 poison, 19 dead, 20 down; up: attack, defence, agility raised or lowered;
     *  affinity (foes): slash strike pierce fire ice electric wind almighty light dark -> 0 none, 1 null, 2 repel, 3 drain, 4 weak, 5 resist, 6 not found out. */
    public static final class Unit { public boolean foe; public int uid, id, hp, maxHp, sp, maxSp, gauge, ailing; public final int[] up = new int[3], affinity = new int[10]; public boolean out() { return (ailing & 0x80001) != 0 || hp <= 0; } }
    /** who acts, the game's menu (0 none, 1 commands, 5 a question), what it allows (bits: attack, guard, skill, item, shift, Theurgy; 6 = the Persona was changed this turn), the target it points at; use: {skill, cost, kind, payable}. */
    public static final class Battle { public int who, menu, keys, target, refused; public final ArrayList<Unit> unit = new ArrayList<>(); public int[] order = new int[0]; public final ArrayList<int[]> use = new ArrayList<>(); public final ArrayList<Integer> special = new ArrayList<>();
        public Unit unit(int uid) { for (Unit u : unit) if (u.uid == uid) return u; return null; }
        /** One of the party is to choose. */
        public boolean choosing() { Unit u = unit(who); return menu == 5 || menu != 0 && u != null && !u.foe; } }
    public Battle battle;   // null outside one
    public final ArrayList<Member> party = new ArrayList<>();
    public final ArrayList<Stock> stock = new ArrayList<>();
    public final TreeMap<Integer, Integer> link = new TreeMap<>(), items = new TreeMap<>();   // arcana 1..22 -> rank, item -> count

    /** The host's lines: "mode 2", "quiet 1", "money n", "equipped slot", "member id level hp max sp max persona [healing skills]", "stock slot id level next st ma en ag lu [skills]", "link arcana rank", "item id count",
     *  "floor number area design answer", "you x y yaw", "room kind variation x y yaw [walls]", "mark sprite x y yaw", "place major minor part", "name" and the first name's bytes. In a battle also "battle who menu keys target", "foe" and "ally" uid id hp max sp max gauge ailing attack defence agility [10 affinities], "refused" how many touches came to nothing, "order" uids, "use skill cost kind payable", "special skill". */
    public static State parse(String s) {
        State o = new State();
        for (String l : s.split("\n")) {
            String[] c = l.trim().split(" +"); int[] v = new int[Math.max(2, c.length)];
            try { for (int i = 1; i < c.length; i++) v[i] = Integer.parseInt(c[i]); } catch (NumberFormatException e) { continue; }
            switch (c[0]) {
                case "mode": o.mode = v[1]; break;
                case "quiet": o.quiet = v[1] != 0; break;
                case "money": o.money = v[1]; break;
                case "equipped": o.equipped = v[1]; break;
                case "member":
                    if (c.length < 8) break;
                    Member m = new Member(); m.id = v[1]; m.level = v[2]; m.hp = v[3]; m.maxHp = v[4]; m.sp = v[5]; m.maxSp = v[6]; m.persona = v[7];
                    for (int i = 8; i < c.length; i++) m.heal.add(v[i]);
                    o.party.add(m); break;
                case "stock":
                    if (c.length < 10) break;
                    Stock p = new Stock(); p.slot = v[1]; p.id = v[2]; p.level = v[3]; p.next = v[4]; System.arraycopy(v, 5, p.stat, 0, 5);
                    for (int i = 10; i < c.length && i < 18; i++) p.skill[i - 10] = v[i];
                    o.stock.add(p); break;
                case "floor": if (c.length > 4) { o.floor = v[1]; o.area = v[2]; o.design = v[3]; o.answer = v[4] != 0; } break;
                case "place": if (c.length > 3) o.place = String.format(java.util.Locale.ROOT, "%03d_%03d_%03d", v[1], v[2], v[3]); break;
                case "name": o.name = text(v, c.length); break;
                case "you": if (c.length > 3) o.you = new int[]{v[1], v[2], v[3]}; break;
                case "room": if (c.length > 5) o.room.add(java.util.Arrays.copyOfRange(v, 1, c.length)); break;
                case "mark": if (c.length > 4) o.mark.add(new int[]{v[1], v[2], v[3], v[4]}); break;
                case "link": if (c.length > 2) o.link.put(v[1], v[2]); break;
                case "battle": if (c.length > 4) { o.battle = new Battle(); o.battle.who = v[1]; o.battle.menu = v[2]; o.battle.keys = v[3]; o.battle.target = v[4]; } break;
                case "foe": case "ally":
                    if (o.battle == null || c.length < 12) break;
                    Unit u = new Unit(); u.foe = c[0].equals("foe"); u.uid = v[1]; u.id = v[2]; u.hp = v[3]; u.maxHp = v[4]; u.sp = v[5]; u.maxSp = v[6]; u.gauge = v[7]; u.ailing = v[8]; System.arraycopy(v, 9, u.up, 0, 3);
                    if (c.length > 21) System.arraycopy(v, 12, u.affinity, 0, 10);
                    o.battle.unit.add(u); break;
                case "refused": if (o.battle != null) o.battle.refused = v[1]; break;
                case "order": if (o.battle != null) o.battle.order = java.util.Arrays.copyOfRange(v, 1, c.length); break;
                case "use": if (o.battle != null && c.length > 4) o.battle.use.add(new int[]{v[1], v[2], v[3], v[4]}); break;
                case "special": if (o.battle != null) o.battle.special.add(v[1]); break;
                case "item": if (c.length > 2 && v[2] > 0) o.items.put(v[1], v[2]); break;
            }
        }
        return o;
    }
    /** UTF-8, or Latin-1 when it is not that. */
    private static String text(int[] v, int n) {
        byte[] b = new byte[n - 1]; for (int i = 0; i < b.length; i++) b[i] = (byte) v[i + 1];
        try { return java.nio.charset.StandardCharsets.UTF_8.newDecoder().decode(java.nio.ByteBuffer.wrap(b)).toString().trim(); } catch (java.nio.charset.CharacterCodingException e) { return new String(b, java.nio.charset.StandardCharsets.ISO_8859_1).trim(); }
    }
}
