// A battle on the second screen (part of second.c). What is shown is read from the game's own battle objects; what a touch asks for is done by pressing the game's buttons for it and watching its menus
// follow: open the menu, move its cursor to the row, confirm, move the target, confirm. So every check stays the game's, the top screen shows what happens, and any real button press ends it.
// The objects are Unreal's (4.27): a walk over the engine's object array finds the seven the battle's Blueprints make, a few thousand entries at each controller read, and only while the party is held.
// Their variables have no fixed place, so those are looked up by name in the class once. Native classes have the offsets of the reflection records.
#define fname(s)              ((uint32_t)FN(0x376fe40, uint64_t, const void *)(s))        // Conv_StringToName's: an FString in, an FName out
#define actor_unit(a)         AT(uint8_t *, a, 0x328)
#define actor_uid(a)          AT(int32_t, a, 0x334)
#define next_turn(order, n)   FN(0xa020e0, uint8_t *, uint8_t *, int)(order, n)
#define affinity(a, attr)     FN(0xaa058c, int, void *, uint8_t *, int)(NULL, a, attr)    // 0 none, 1 null, 2 repel, 3 drain, 4 weak, 5 resist, 6 not found out yet
#define boost(u, kind)        (int)FN(0xdfaf40, int8_t, uint8_t *, int)(u, kind)          // 0 attack, 1 evasion, 2 defence: up or down
#define unit_dead(u)          (FN(0xdb2bd0, int, uint8_t *, int)(u, 0) & 1)
#define can_shift(a)          (FN(0x9eeaac, int, uint8_t *)(a) & 1)
#define gauge_full(a)         (FN(0x9ef36c, int, uint8_t *)(a) & 1)                      // CheckEnableTheurgiaSkillUse
#define decide_is_low()       (FN(0xaa423c, int, void)() & 1)                             // the player chose the lower button to confirm
enum { G_NONE, G_TOP, G_SKILL, G_ITEM, G_TARGET, G_PROMISE, G_THEURGIA = 7, G_SHIFT = 9, G_GUARD = 11, G_STATUS = 12 };   // EBtlGuiState
enum { K_A = 1, K_B = 2, K_X = 4, K_Y = 8, K_R = 1 << 7, K_ZL = 1 << 8, K_ZR = 1 << 9, K_LEFT = 1 << 12, K_UP = 1 << 13, K_RIGHT = 1 << 14, K_DOWN = 1 << 15 };
enum { B_ATTACK = 10, B_SKILL, B_ITEM, B_GUARD, B_SHIFT, B_THEURGIA, B_PERSONA, B_ANSWER };   // what a touch asks: a = skill, item, Persona or answer; b = the Persona's place; c = the target's number, -1 where the game picks
enum { O_GUI, O_TOP, O_SKILL, O_ITEM, O_THEURGIA, O_SHIFT, O_STATUS, O_N };
static const char *const OBJ[O_N] = {"BP_BtlGuiComponent_C", "BP_BtlTopUI_C", "BP_BtlSkillList_C", "BP_BtlItemList_C", "BP_BtlTheurgiaList_C", "BP_BtlGuiShiftSelect_C", "BP_BtlGuiPersonaStatus_C"};
enum { V_CORE, V_STATE, V_TARGETS, V_THEURGIA_ON, V_SKILLS, V_SKILL_AT, V_ITEMS, V_ITEM_AT, V_SPECIALS, V_SPECIAL_AT, V_MATES, V_MATE_AT, V_STATUS, V_N };
static const struct { int obj; const char *name; } VAR[V_N] = {{O_GUI, "BtlCore"}, {O_GUI, "StateManager"}, {O_GUI, "TargetsManager"}, {O_TOP, "TheurgiaUseable"}, {O_SKILL, "SkillIDList"}, {O_SKILL, "SelectCursor"},
    {O_ITEM, "ItemList"}, {O_ITEM, "CurrentIndex"}, {O_THEURGIA, "ItemList"}, {O_THEURGIA, "CurrentIndex"}, {O_SHIFT, "PlayerList"}, {O_SHIFT, "TargetIndex"}, {O_STATUS, "BtlGuiPersonaStatus"}};
static uint32_t g_objname[O_N], g_varname[V_N]; static int32_t g_varat[V_N]; static struct { uint8_t *p; int32_t at; } g_obj[O_N];

static uint32_t name_of(const char *s) { uint16_t t[64]; int n = 0; do t[n] = (uint8_t)s[n]; while (s[n++] && n < 64); struct { uint16_t *p; int32_t n, max; } f = {t, n, n}; return fname(&f); }
static uint8_t *objects(int *n) { uint8_t *g = AT(uint8_t *, g_base, 0x78ae8a0); *n = g ? AT(int32_t, g, 0x24) : 0; if (*n < 0 || *n > 4000000 || (g && !AT(void *, g, 0x10))) *n = 0; return g; }
static uint8_t *object_item(uint8_t *g, int i) { uint8_t *c = AT(uint8_t **, g, 0x10)[i >> 16]; return c ? c + 0x18 * (i & 0xffff) : NULL; }
static int object_dead(uint8_t *item) { return AT(uint32_t, item, 8) >> 28 & 3; }   // unreachable, or about to go
static uint8_t *object(int o) {   // still that object? The array is asked, not the memory it had
    int n; uint8_t *g = objects(&n), *i = g_obj[o].p && g_obj[o].at < n ? object_item(g, g_obj[o].at) : NULL;
    if (!i || AT(uint8_t *, i, 0) != g_obj[o].p || object_dead(i)) g_obj[o].p = NULL;
    return g_obj[o].p;
}
static uint32_t g_level;   // the name of the engine's class Level
static uint8_t *object_level(uint8_t *p) {   // the map it is part of; a Blueprint keeps templates of its parts, whose owners are the class and its package (six of the seven, seen on the Thor)
    for (int i = 0; i < 8 && (p = AT(uint8_t *, p, 0x20)); i++) { uint8_t *c = AT(uint8_t *, p, 0x10); if (c && AT(uint32_t, c, 0x18) == g_level) return p; }
    return NULL;
}
static int var_at(uint8_t *obj, uint32_t name) {
    int hops = 0; for (uint8_t *c = AT(uint8_t *, obj, 0x10); c && hops < 64; c = AT(uint8_t *, c, 0x40), hops++) { int k = 0; for (uint8_t *f = AT(uint8_t *, c, 0x50); f && k < 4096; f = AT(uint8_t *, f, 0x20), k++) if (AT(uint32_t, f, 0x28) == name) return AT(int32_t, f, 0x4c); }
    return -1;
}
static uint8_t *var(int v) {   // where a variable is, NULL without its object
    uint8_t *o = object(VAR[v].obj); if (!o) return NULL;
    if (!g_varat[v]) { g_varat[v] = var_at(o, g_varname[v]); LOG("second: %s.%s at %#x", OBJ[VAR[v].obj], VAR[v].name, g_varat[v]); }
    return g_varat[v] > 0 ? o + g_varat[v] : NULL;
}
#define VAR_PTR(v)  ({ uint8_t *q_ = var(v); q_ ? AT(uint8_t *, q_, 0) : NULL; })
#define VAR_INT(v, none) ({ uint8_t *q_ = var(v); q_ ? AT(int32_t, q_, 0) : (none); })
// A part of the walk; the game's thread is the one that makes and frees objects, so nothing changes under it. soon: a touch waits for one that is missing
static void objects_walk(uint64_t now, int soon) {
    static int at, said; static uint64_t rest, last, spent, worst; int n, all = 1; uint8_t *gui = object(O_GUI), *level = gui ? object_level(gui) : NULL;
    for (int o = 1; o < O_N; o++) { if (!gui) g_obj[o].p = NULL; all &= object(o) != NULL; }   // the menus go with their battle: first the battle, then the menus on its map
    all &= gui != NULL;
    if (all) { at = 0; return; }
    if ((now < rest && !soon) || now - last < 8000000ull) return;
    last = now; if (!g_objname[0]) { for (int o = 0; o < O_N; o++) g_objname[o] = name_of(OBJ[o]); for (int v = 0; v < V_N; v++) g_varname[v] = name_of(VAR[v].name); g_level = name_of("Level"); }
    uint64_t t = now_ns(); uint8_t *g = objects(&n); int end = at + 3000 < n ? at + 3000 : n;
    for (; at < end; at++) {
        if (at + 12 < end) { uint8_t *f = object_item(g, at + 12); if (f) __builtin_prefetch(AT(uint8_t *, f, 0)); }   // each object is a line of its own
        uint8_t *i = object_item(g, at), *p = i ? AT(uint8_t *, i, 0) : NULL, *c = p ? AT(uint8_t *, p, 0x10) : NULL; if (!c) continue;
        uint32_t k = AT(uint32_t, c, 0x18);
        for (int o = 0; o < O_N; o++) if (k == g_objname[o] && !g_obj[o].p && !(AT(uint32_t, p, 8) & 0x30) && !object_dead(i)) {
            uint8_t *l = object_level(p); if (!l || (o == O_GUI ? 0 : l != level)) continue;   // 0x30: the class's own example object
            if (o == O_GUI) level = l;
            g_obj[o].p = p; g_obj[o].at = at; for (int v = 0; v < V_N; v++) if (VAR[v].obj == o) g_varat[v] = 0;
            LOG("second: %s found (object %d of %d)", OBJ[o], at, n);
        }
    }
    t = now_ns() - t; spent += t; if (t > worst) worst = t;
    if (at >= n) { if (said++ < 12) LOG("second: %d objects looked at in %.2f ms, %.3f at most at once", n, spent / 1e6, worst / 1e6); spent = worst = 0; at = 0; rest = now + (g_obj[O_GUI].p ? 500000000ull : 1500000000ull); }
}
// The battle's core while one is fought, NULL before, after and without one
static uint8_t *battle(void) {
    uint8_t *c = VAR_PTR(V_CORE), *phase = c ? AT(uint8_t *, c, 0x3d8) : NULL; if (!phase || AT(uint8_t, phase, 0x270) != 1) return NULL;
    int n = AT(int32_t, c, 0x2f0); return n > 0 && n < 32 && AT(uint8_t *, c, 0x2e8) ? c : NULL;
}
static int menu_state(void) { uint8_t *s = VAR_PTR(V_STATE); return s ? AT(uint8_t, s, 0x270) : G_NONE; }
static uint8_t *first_target(void) { uint8_t *t = VAR_PTR(V_TARGETS), *l = t ? AT(uint8_t *, t, 0xc0) : NULL; return l && AT(int32_t, t, 0xc8) > 0 ? AT(uint8_t *, l, 0) : NULL; }
static int target_uid(void) { uint8_t *a = first_target(); return a ? actor_uid(a) : -1; }
static uint32_t ailments(uint8_t *u) { return AT(uint32_t, u, 0x18) & 0x180fff; }

static int g_refused;   // moves asked for by a touch that did not come about
static void battle_text(out *o) {
    uint8_t *c = battle(); if (!c) return;
    uint8_t *now = AT(uint8_t *, c, 0x2c8), *u = now ? actor_unit(now) : NULL; int menu = menu_state(), keys = 0; static const int AT_KEY[5] = {0x284, 0x287, 0x285, 0x286, 0x28a};   // attack, guard, skill, item, shift: what the battle allows (a lesson, a Rush)
    for (int i = 0; i < 5; i++) keys |= (AT(uint8_t, c, AT_KEY[i]) != 0) << i;
    if (!u || AT(uint16_t, u, 4) == 2 || !can_shift(now)) keys &= ~(1 << 4);
    uint8_t *on = var(V_THEURGIA_ON); if (menu != G_NONE && on && AT(uint8_t, on, 0) && u && AT(uint16_t, u, 4) != 2 && gauge_full(now)) keys |= 1 << 5;   // the game opens the list before the gauge is full too, and takes nothing from it
    if (now && AT(uint8_t, now, 0x10a2d)) keys |= 1 << 6;                              // the Persona was changed already this turn
    say(o, "battle %d %d %d %d\n", now ? actor_uid(now) : -1, menu, AT(uint8_t, c, 0x26b) ? 0 : keys, menu == G_TOP || menu == G_TARGET || menu == G_SHIFT ? target_uid() : -1);
    say(o, "refused %d\n", g_refused);
    uint8_t **l = AT(uint8_t **, c, 0x2e8), *order = AT(uint8_t *, c, 0x3d0);
    for (int i = 0; i < AT(int32_t, c, 0x2f0); i++) {
        uint8_t *a = l[i], *v = a ? actor_unit(a) : NULL; if (!v) continue;
        int id = AT(int32_t, v, 8), foe = AT(uint16_t, v, 4) == 2; if (!foe && id == 12 && hero() == 12) id = 1;
        if (foe && unit_dead(v)) continue;
        say(o, "%s %d %d %d %d %d %d %d %u %d %d %d", foe ? "foe" : "ally", actor_uid(a), id, AT(int32_t, v, 0xc), max_hp(v), foe ? 0 : AT(int32_t, v, 0x10), foe ? 0 : max_sp(v), foe ? 0 : AT(int32_t, v, 0x14), ailments(v), boost(v, 0), boost(v, 2), boost(v, 1));
        if (foe) for (int k = 0; k < 10; k++) say(o, " %d", affinity(a, k));
        say(o, "\n");
    }
    if (order) { say(o, "order"); int last = now ? actor_uid(now) : -1; for (int i = 0; i < 6; i++) { uint8_t *a = next_turn(order, i); if (!a) break; if (i || actor_uid(a) != last) say(o, " %d", actor_uid(a)); } say(o, "\n"); }
    if (!u || AT(uint16_t, u, 4) == 2 || AT(uint16_t, u, U_EQUIP) >= 12) return;
    uint8_t *p = u + U_STOCK + STOCK * AT(uint16_t, u, U_EQUIP);
    for (int k = 0; k < 18; k++) {   // what they can use, but for what works by itself (from 699 on): their Persona's skills, then the ten places for Theurgies
        uint32_t s = k < 8 ? AT(uint16_t, p, 0xc + 2 * k) : AT(uint16_t, u, 0x29e + 2 * (k - 8)); if (!s || s >= 0x2bb) continue;
        if (k >= 8) { say(o, "special %u\n", s); continue; }
        int cost = skill_cost(u, s), kind = (int)skill_cost_kind(u, s); say(o, "use %u %d %d %d\n", s, cost, kind, kind == 1 ? cost < AT(int32_t, u, 0xc) : cost <= AT(int32_t, u, 0x10));
    }
}

// ---- doing what a touch asks
static struct { int what, a, b, c, turns, was, aimed, tried; uint64_t began, moved, press, free, stable; uint32_t key; int reads; int64_t sig; } g_job;
static void job_end(const char *how) { if (how[0] != 'd' && strcmp(how, "the player took over")) g_refused++; LOG("second: battle %d (%d %d %d): %s", g_job.what, g_job.a, g_job.b, g_job.c, how); g_job.what = 0; g_job.key = 0; }
static void job_begin(int what, int a, int b, int c, uint64_t now) {
    int menu = menu_state(), on = battle() != NULL; memset(&g_job, 0, sizeof g_job);
    if (!on || menu == G_NONE || (what == B_ANSWER) != (menu == G_PROMISE)) { LOG("second: battle %d (%d %d %d): not now (menu %d)", what, a, b, c, menu); g_refused += on; return; }
    g_job.what = what; g_job.a = a; g_job.b = b; g_job.c = c; g_job.began = g_job.moved = g_job.stable = now; g_job.was = -1; g_job.sig = -1;
}
static int find_int(int v, int id) { uint8_t *l = var(v); int32_t *d = l ? AT(int32_t *, l, 0) : NULL; int n = l ? AT(int32_t, l, 8) : 0; for (int i = 0; d && i < n && i < 64; i++) if (d[i] == id) return i; return -1; }
static int find_item(int id) { uint8_t *l = var(V_ITEMS), *d = l ? AT(uint8_t *, l, 0) : NULL; int n = l ? AT(int32_t, l, 8) : 0; for (int i = 0; d && i < n && i < 256; i++) if ((AT(int32_t, d + 0x20 * i, 4) & 0xfff) == id) return i; return -1; }
// The button that brings the game's menus one step nearer, 0 = wait, -1 = it cannot be done
static int aim(const char **why) { if (++g_job.aimed > 14) { *why = "that target is not offered"; return -1; } return K_RIGHT; }
static int step(int menu, const char **why) {
    int w = g_job.what, ok = decide_is_low() ? K_B : K_A, no = decide_is_low() ? K_A : K_B, own = w == B_SKILL || w == B_PERSONA ? G_SKILL : w == B_ITEM ? G_ITEM : w == B_THEURGIA ? G_THEURGIA : w == B_SHIFT ? G_SHIFT : w == B_GUARD ? G_GUARD : G_TOP, at, to;
    if (w == B_ANSWER) return g_job.a ? ok : no;
    if (menu == G_PROMISE) { *why = "the game asks something else"; return -1; }
    if (menu == G_TARGET && g_job.turns == 1) {   // opened by this
        if (g_job.c < 0 || target_uid() == g_job.c) return ok;
        return aim(why);
    }
    if (menu == G_TOP && w != B_ATTACK) return w == B_SKILL || w == B_PERSONA ? K_X : w == B_ITEM ? K_Y : w == B_THEURGIA ? K_ZR : w == B_SHIFT ? K_ZL : no;
    if (w == B_PERSONA && menu == G_STATUS) { uint8_t *p = VAR_PTR(V_STATUS); if (!p) return 0; return AT(int16_t, p, 0x13c) == g_job.b ? ok : K_R; }
    if (menu != own) return no;                   // another menu is open: back to the first
    if (w == B_ATTACK) return g_job.c < 0 || target_uid() == g_job.c ? ok : aim(why);
    if (w == B_GUARD) return ok;
    if (w == B_PERSONA) return K_R;
    if (w == B_SHIFT) { uint8_t *l = var(V_MATES), **d = l ? AT(uint8_t **, l, 0) : NULL; int n = l ? AT(int32_t, l, 8) : 0; at = VAR_INT(V_MATE_AT, -1); if (!d || at < 0 || at >= n || !d[at]) return 0; return actor_uid(d[at]) == g_job.c ? ok : aim(why); }
    to = w == B_SKILL ? find_int(V_SKILLS, g_job.a) : w == B_ITEM ? find_item(g_job.a) : find_int(V_SPECIALS, g_job.a); at = VAR_INT(w == B_SKILL ? V_SKILL_AT : w == B_ITEM ? V_ITEM_AT : V_SPECIAL_AT, -1);
    if (at < 0 || to < 0) return 0;               // the list is still being made
    if (at == to) { if (++g_job.tried > 3) { *why = "the game does not take it"; return -1; } g_job.turns = 1; return ok; }   // a medicine nobody needs
    return w == B_THEURGIA ? at < to ? K_RIGHT : K_LEFT : at < to ? K_DOWN : K_UP;   // Theurgies stand side by side
}
static void job_run(uint64_t now) {
    if (!g_job.what) return;
    if (g_job.key) {   // held for three frames' time and at least four reads, as the game reads two controllers a frame
        if (++g_job.reads < 4 || now - g_job.press < 50000000ull) return;
        g_job.key = 0; g_job.free = now; g_job.reads = 0; return;
    }
    g_job.reads++; int menu = menu_state(); uint8_t *p = VAR_PTR(V_STATUS); int64_t sig = menu | (int64_t)(uint16_t)target_uid() << 8 | (int64_t)(uint8_t)(VAR_INT(V_SKILL_AT, 0) + 3 * VAR_INT(V_SPECIAL_AT, 0) + 7 * VAR_INT(V_MATE_AT, 0)) << 24 | (int64_t)(uint8_t)VAR_INT(V_ITEM_AT, 0) << 32 | (int64_t)(p ? AT(uint8_t, p, 0x13c) : 0) << 40;
    if (sig != g_job.sig) { g_job.sig = sig; g_job.moved = now; }
    if (menu != g_job.was) { g_job.stable = now; if (g_job.was == G_TARGET && menu == G_NONE) g_job.turns = 2; else if (menu == G_TOP) g_job.turns = 0; }
    int was = g_job.was; g_job.was = menu;
    if (g_job.what == B_PERSONA && menu == G_SKILL && was == G_STATUS) { job_end("done"); return; }
    if (menu == G_NONE || !battle()) { if (now - g_job.stable > 300000000ull || !battle()) job_end("done"); return; }        // the menus close when the turn is spent
    if (g_job.what == B_ANSWER && menu != G_PROMISE) { job_end("done"); return; }
    if (now - g_job.moved > 3000000000ull || now - g_job.began > 30000000000ull) { job_end(g_job.turns == 1 && menu != G_TARGET ? "the game does not take it" : "nothing moves"); return; }
    if (now - g_job.stable < (menu == G_STATUS ? 350000000ull : 200000000ull)) return;                                        // a menu coming in
    if (g_job.free && (g_job.reads < 4 || now - g_job.free < (g_job.moved > g_job.press ? 50000000ull : 350000000ull))) return; // the cursor followed: go on; else give it time
    const char *why = "it cannot"; int k = step(menu, &why); if (k < 0) { job_end(why); return; }
    if (k) { g_job.key = (uint32_t)k; g_job.press = now; g_job.reads = 0; }
}
// The buttons held for a touch, for the game's controller read; held: what the player holds, which ends it
uint64_t second_buttons(uint64_t held) { if (g_job.what && (held & 0xffff)) job_end("the player took over"); return g_job.key; }
