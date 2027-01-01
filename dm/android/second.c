// The second screen's side of the host: what the game is doing (party, Personas, items, social links, where it is, a battle), and the few things a touch may ask of it. Nothing is written into the
// game's memory but one flag of its view (unseen.inc): healing, items and the Persona change go through the functions its own pause menu calls, with that menu's checks first.
// Everything runs on Unreal's game thread, from its read of the controller (hle_hid.c fill), so no structure changes under it. That is not the thread the host starts: nnMain (main+0x4b0) makes
// one named GameThread for the engine and only waits for it, so it is known by that name here. The addresses belong to one build of main (BUILD) and were
// read from its reflection records and the accessors behind its Blueprint functions (GWorkGetMoney, GetUnitHP, GetPersonaSkillList ...); on any other build this stays off.
#include "dm.h"
#include <stdatomic.h>
#include <stdarg.h>
#include <math.h>
enum { SECOND_TEXT = 16384 };
#define BUILD "d6c415c3d1ff71490b10784f46ec5c2a"
static uint8_t *g_base; int thr_name_of(pthread_t pt, char *out, size_t n);   // hle_thread.c
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER; static char g_text[SECOND_TEXT]; static struct { int what, a, b, c; } g_ask[8]; static int g_nask;

#define FN(off, ret, ...) ((ret (*)(__VA_ARGS__))(g_base + (off)))
#define work()               FN(0xe1d014, uint8_t *, void)()                        // UGlobalWork, NULL before the game has one
#define unit(w, id)          FN(0xe21a80, uint8_t *, uint8_t *, uint32_t)(w, id)      // FDatUnitWork, 1 = the hero, 2.. the party by player id
#define hero()               FN(0x9b6a14, uint32_t, void)()
#define max_hp(u)            FN(0xdf9b10, int, uint8_t *)(u)
#define max_sp(u)            FN(0xdf9d00, int, uint8_t *)(u)
#define stock_max(id)        (FN(0xddfb10, uint32_t, uint32_t)(id) & 0xffff)         // 6, 8, 10 or 12 places
#define persona_equip(id, i) FN(0xddf4b0, int, uint32_t, uint32_t)(id, i)
#define skill_in_menu(k)     (FN(0xdee97c, int, uint32_t)(k) & 1)
#define skill_payable(id, k) (FN(0xf82b6c, int, uint32_t, uint32_t)(id, k) == 1)
#define heal_useless(from, to, k, item) (FN(0xf82c24, int, uint32_t, uint32_t, uint32_t, int)(from, to, k, item) != 0)
#define heal(from, to, k, item)         FN(0xf82ba4, int, uint32_t, uint32_t, uint32_t, int)(from, to, k, item)
#define item_use(to, n, id, done)       FN(0xfab2a0, int, void *, int32_t *, int, uint32_t, uint8_t *)(NULL, to, n, id, done)   // checks, heals, takes one, plays its sound
#define skill_cost(u, k)      FN(0xdef450, int, uint8_t *, uint32_t)(u, k)
#define skill_cost_kind(u, k) (FN(0xdf0010, uint32_t, uint8_t *, uint32_t)(u, k) & 0xffff)                                    // 1 HP, 2 SP
#define set_hp(id, v)         FN(0xf8bc68, int, uint32_t, int)(id, v)
#define set_sp(id, v)         FN(0xf8bca0, int, uint32_t, int)(id, v)
#define sound(n)              FN(0xeaa9f8, void, uint32_t)(n)                         // 0x195 the menu's healing, 0x10 its Persona change
// the floor one is on (the game's own map of it: its drawing code at 0x1114b40 and 0x1111fa0 is where the layout below was read)
#define floor_ready()         (FN(0xd03eb0, int, void)() & 1)
#define floor_map()           FN(0xd08730, uint8_t *, void)()
#define floor_number()        FN(0xd040f0, int, void)()
#define answer()              (FN(0x9b3c94, int, void)() & 1)                         // Episode Aigis
#define flag(w, id)           (FN(0xe1eaa8, int, uint8_t *, uint32_t)(w, id) & 1)
#define player_actor()        FN(0xd3c6a4, uint8_t *, void)()
#define map_people(a, b, c)   FN(0xd7d22c, uint8_t *, int, int, int)(a, b, c)         // -1: the field one is in
// the field one walks about in, NULL without one: its state bits at +0x40 (1, 2 loaded, 0x80 held, 0x400 running, 0x2000 leaving), the map at +0x54 / +0x58
#define field()               FN(0xd3263c, uint8_t *, void)()
#define field_runs(f)         (FN(0xd3d000, int, uint8_t *)(f) & 1)                   // its Blueprint name is IsProcField
#define field_keys(f)         (FN(0xd2ff70, int, uint8_t *)(f) & 1)                   // CheckKeyFree: the game asks it before anything on the field may be used; an event or the start of a battle (0xcddadc) ends it
#define AT(t, p, off) (*(t *)((p) + (off)))
// W_NAME: the save's section 0x10061 is written from +0xc6d0 as it stands (0xe263c8): the hero's first name at +0x58, the last at +0x98, both at +0xd8, single bytes with a zero at the end
enum { U_HP = 0x0c, U_SP = 0x10, U_LEVEL = 0x1c, U_EQUIP = 0x48, U_STOCK = 0x4c, STOCK = 0x30, W_PARTY = 0x24d4, W_ITEMS = 0x24e8 + 0xe00, W_MONEY = 0x4260, W_NAME = 0xc728, W_LINKS = 0x2f0d8, W_SEQ = 0x2f100 };
// a stock place: +0 flags (1 = filled), +2 Persona, +4 level, +8 experience, +0xc eight skills, +0x1c/21/26 five stats in three parts

static int party(uint8_t *w, uint32_t *ids) {   // the hero, then who is with them
    int n = 0; uint32_t h = hero(); ids[n++] = h;
    for (int i = 0; i < 10; i++) { uint32_t p = AT(uint16_t, w, W_PARTY + 2 * i); int seen = !p || p > 10; for (int k = 0; k < n; k++) seen |= ids[k] == p; if (!seen && n < 4) ids[n++] = p; }
    return n;
}
// 1 about town, 2 Tartarus and the other places one fights in (maps F201 to F4xx, and the tower's top: F150_211, F170_211 in Episode Aigis), 0 neither. *quiet: the party walks about, so the
// game itself would open its menu. The sequence's type does not tell that: the game's code sets it to the field or a free event only, and it stays there through battles and menus
static int place(uint8_t *w, int *quiet) {
    int type = AT(uint8_t, w, W_SEQ), major = AT(int32_t, w, W_SEQ + 4), minor = AT(int32_t, w, W_SEQ + 8); static int lt = -1, lm, ln, lq = -1; uint8_t *f = field();
    *quiet = type == 1 && f && field_runs(f) && field_keys(f);
    if (type != lt || major != lm || minor != ln) { LOG("second: the game is in %s F%03d_%03d", type == 0 ? "a battle," : type == 1 ? "field" : type == 2 ? "an event," : type == 3 ? "a free event," : "?", major, minor); lt = type; lm = major; ln = minor; }
    if (*quiet != lq) { static int said; if (said++ < 200) LOG("second: the party %s (field state %#x)", *quiet ? "walks about" : "is held", f ? AT(uint32_t, f, 0x40) : 0); lq = *quiet; }
    int top = minor == 211 && (major == 150 || major == 170);
    return type == 0 ? 2 : type != 1 && type != 3 ? 0 : (major >= 200 && major < 500) || top ? 2 : major >= 100 && major < 200 ? 1 : 0;
}

typedef struct { char *p, *e; } out;
static void say(out *o, const char *f, ...) { va_list a; va_start(a, f); int n = vsnprintf(o->p, (size_t)(o->e - o->p), f, a); va_end(a); if (n > 0) o->p = o->p + n < o->e ? o->p + n : o->e - 1; }
// A thing on the floor: +0 its room, +2 its kind, +0x10 turn (quaternion), +0x20 place
static int yaw(uint8_t *e) { float *q = (float *)(e + 0x10), a = atan2f(2 * (q[3] * q[2] + q[0] * q[1]), 1 - 2 * (q[1] * q[1] + q[2] * q[2])); return (int)lrintf(a * 57.29578f); }
static void mark(out *o, int sprite, uint8_t *e) { float *p = (float *)(e + 0x20); if (isfinite(p[0]) && isfinite(p[1]) && fabsf(p[0]) < 1e6f && fabsf(p[1]) < 1e6f) say(o, "mark %d %d %d %d\n", sprite, (int)p[0], (int)p[1], yaw(e)); }
// What the game's own map shows, by its own rules: rooms once entered, things in them, and more only when its flags say so (the support's scan). Sprites: n of SPR_UI_MiniMap_Icon_01, 100 + n of _00
static void floor_text(uint8_t *w, out *o, int quiet) {
    uint8_t *m = floor_ready() ? floor_map() : NULL, *f = field();
    if (f) say(o, "place %d %d %d\n", AT(int32_t, f, 0x54), AT(int32_t, f, 0x58), AT(int32_t, f, 0x64) / 1000);   // the three numbers a drawn map is named by, as the game's minimap asks for them (0xd3d188)
    if (m) say(o, "floor %d %d %d %d\n", floor_number(), AT(uint8_t, m, 1), AT(int32_t, m, 4), answer());
    if (!m && !quiet) return;
    uint8_t *you = player_actor(), *root = you ? AT(uint8_t *, you, 0x130) : NULL; if (root) say(o, "you %d %d %d\n", (int)AT(float, root, 0x1d0), (int)AT(float, root, 0x1d4), yaw(root + 0x1b0));
    if (!m) return;
    int kind = AT(uint8_t, m, 0), rooms = AT(int32_t, m, 0x28); uint8_t *r = AT(uint8_t *, m, 0x20);
    if (kind > 1 || (kind == 0 && AT(uint8_t, m, 8)) || !r || rooms < 1 || rooms > 256) return;   // 2 and up: a place with a drawn map of its own, which the pack has
    for (int i = 0; i < rooms; i++) {
        uint8_t *e = r + 0x70 * i, *a = AT(uint8_t *, e, 0x40); int n = AT(int32_t, e, 0x48); if (!(AT(uint8_t, e, 0) & 2)) continue;
        say(o, "room %d %d %d %d %d", AT(uint8_t, e, 4), AT(uint8_t, e, 5), (int)AT(float, e, 0x20), (int)AT(float, e, 0x24), yaw(e)); for (int k = 0; a && k < n && k < 4; k++) say(o, " %d", yaw(a + 0x30 * k - 0x10));
        say(o, "\n");
    }
#define SEEN(e) (AT(uint16_t, e, 0) >= rooms || (AT(uint8_t, r, 0x70 * AT(uint16_t, e, 0)) & 2))
#define EACH(list, size) for (uint8_t *e = AT(uint8_t *, m, list), *end = e ? e + (size) * (AT(int32_t, m, list + 8) < 128 ? AT(int32_t, m, list + 8) : 128) : e; e < end; e += (size))
    EACH(0x100, 0x40) { int t = AT(uint16_t, e, 2); if (t <= 3 && (SEEN(e) || (t == 2 && flag(w, 0x2000059c)))) mark(o, t == 0 ? 144 : t == 1 ? 24 : 23, e); }              // stairs, barrier, devices
    if (AT(uint8_t, m, 0x62) && SEEN(m + 0x60)) mark(o, 4, m + 0x60);
    if (AT(uint8_t, m, 0xa2) && SEEN(m + 0xa0)) mark(o, 2, m + 0xa0);
    EACH(0x50, 0x40) { int t = AT(uint8_t, e, 2), s = t >= 4 && t <= 9 ? 27 : t == 1 ? 13 : 14; if (SEEN(e) || (s != 14 && flag(w, s == 27 ? 0x2000059d : 0x2000059e))) mark(o, AT(uint8_t, e, 3) ? 15 : s, e); }   // chests; 15 = opened
    uint8_t *p = map_people(-1, -1, -1);
    if (p) for (int i = 0, n = AT(int32_t, p, 8); i < n && i < 64; i++) { static const int S[9] = {26, 21, 22, 140, 137, 138, 139, -1, 136}; uint8_t *e = AT(uint8_t *, p, 0) + 0x50 * i; int t = AT(uint8_t, e, 0); if (t < 9 && S[t] >= 0) mark(o, S[t], e); }
    EACH(0x40, 0x40) {   // Shadows: plain, strong, rare, the Reaper, a gatekeeper
        int t = AT(uint8_t, e, 2), s = t == 0 ? 7 : t == 1 ? 18 : t == 2 ? 17 : t == 3 ? 28 : t == 4 ? 9 : -1; if (s < 0) continue;
        if (SEEN(e) || (t == 1 && flag(w, 0x20000580)) || (t == 2 && (flag(w, 0x20000581) || flag(w, 0x2000058d)))) mark(o, s, e);
    }
    EACH(0xe0, 0x40) mark(o, 3, e);   // party members who went their own way
}
// The hero's first name as numbers, so any byte passes; nothing when it does not look like one
static void name_text(uint8_t *w, out *o) {
    uint8_t *t = w + W_NAME; int n = 0; while (n < 0x40 && t[n]) if (t[n] < 0x20 || t[n] == 0x7f || ++n == 0x40) return;
    if (n) say(o, "name"); for (int i = 0; i < n; i++) say(o, " %u%s", t[i], i == n - 1 ? "\n" : "");
}
#include "second_battle.inc"
static int g_dungeon, g_quiet = 1;
static void look(uint8_t *w) {
    char t[sizeof g_text]; out o = {t, t + sizeof t}; t[0] = 0; uint32_t ids[4]; int quiet, n = party(w, ids); uint8_t *h = unit(w, ids[0]);
    if (AT(uint16_t, h, U_LEVEL) && (AT(uint16_t, h, U_STOCK) & 1)) {   // a game is loaded
        int mode = place(w, &quiet); g_dungeon = mode == 2; g_quiet = quiet;
        say(&o, "mode %d\nquiet %d\nmoney %d\n", mode, quiet, AT(int32_t, w, W_MONEY)); name_text(w, &o);
        for (int i = 0; i < n; i++) {
            uint8_t *u = unit(w, ids[i]), *p = u + U_STOCK + STOCK * AT(uint16_t, u, U_EQUIP); if (AT(uint16_t, u, U_EQUIP) >= 12) continue;
            // the hero has a level of their own; the others have their Persona's (their own field stays 1)
            say(&o, "member %u %u %d %d %d %d %u", ids[i] == 12 ? 1 : ids[i], i ? AT(uint8_t, p, 4) : AT(uint16_t, u, U_LEVEL), AT(int32_t, u, U_HP), max_hp(u), AT(int32_t, u, U_SP), max_sp(u), AT(uint16_t, p, 2));
            for (int k = 0; k < 8; k++) { uint32_t s = AT(uint16_t, p, 0xc + 2 * k); if (s && skill_in_menu(s)) say(&o, " %u", s); }
            say(&o, "\n");
        }
        for (uint32_t i = 0, m = stock_max(ids[0]); i < m && i < 12; i++) {
            uint8_t *p = h + U_STOCK + STOCK * i; if (!(AT(uint16_t, p, 0) & 1)) continue;
            say(&o, "stock %u %u %u -1", i, AT(uint16_t, p, 2), AT(uint8_t, p, 4)); for (int k = 0; k < 5; k++) say(&o, " %d", AT(uint8_t, p, 0x1c + k) + AT(uint8_t, p, 0x21 + k) + AT(uint8_t, p, 0x26 + k));
            for (int k = 0; k < 8; k++) say(&o, " %u", AT(uint16_t, p, 0xc + 2 * k));
            say(&o, "\n"); if (i == AT(uint16_t, h, U_EQUIP)) say(&o, "equipped %u\n", i);
        }
        for (int i = 1; i < 256; i++) if (AT(uint8_t, w, W_ITEMS + i)) say(&o, "item %d %u\n", i, AT(uint8_t, w, W_ITEMS + i));
        uint8_t *c = AT(uint8_t *, w, W_LINKS), *l = c ? AT(uint8_t *, c, 0x30) : NULL;
        for (int i = 1; l && i <= 22; i++) { uint8_t *e = AT(uint8_t *, l, 0x28 + 8 * i); uint16_t *r = e ? AT(uint16_t *, e, 8) : NULL; if (r && *r && *r <= 10) say(&o, "link %d %u\n", i, *r); }
        if (!quiet && battle()) battle_text(&o); else if (mode == 2) floor_text(w, &o, quiet);
    }
    pthread_mutex_lock(&g_mu); memcpy(g_text, t, sizeof t); pthread_mutex_unlock(&g_mu);
    static int dump = -1; static uint64_t last; if (dump < 0) { const char *d = getenv("DM_SECOND_LOG"); dump = d ? atoi(d) == 3 ? 3 : 1 + (atoi(d) > 1) : 0; }   // DM_SECOND_LOG=1 (2: Personas, items and links too; 3: as 1, every 0.4 s): what the screen gets, in the log, every 5 s (the test host has no screen)
    if (dump && now_ns() - last > (dump > 2 ? 400000000ull : 5000000000ull)) { last = now_ns(); for (char *l = t, *e; *l; l = e + 1) { e = strchr(l, '\n'); if (!e) { LOG("second| %s", l); break; } if (dump == 2 || (strncmp(l, "stock ", 6) && strncmp(l, "item ", 5) && strncmp(l, "link ", 5))) LOG("second| %.*s", (int)(e - l), l); } }
}

// what: 1 item a for member c (0 = everyone), 2 skill a of member b for member c, 3 the Persona in place b, which must be a
static void act(uint8_t *w, int what, int a, int b, int c) {
    int quiet, mode = place(w, &quiet); uint32_t ids[4], h = hero(); int n = party(w, ids), nt = 0; int32_t to[4]; const char *no = NULL;
    if (mode != 2 || !quiet) { LOG("second: not now (what %d)", what); return; }
    for (int i = 0; i < n; i++) if (!c || (uint32_t)c == ids[i] || (c == 1 && ids[i] == h)) to[nt++] = (int32_t)ids[i];
    if (what == 1) { uint8_t done[4] = {0}; if (a < 1 || a > 255 || !AT(uint8_t, w, W_ITEMS + a)) no = "none left"; else if (!nt) no = "nobody"; else if (!item_use(to, nt, 0x4000u | (uint32_t)a, done)) no = "no effect"; }
    else if (what == 2) {
        uint32_t from = b == 1 ? h : (uint32_t)b; int with = 0, has = 0, useful = 0; for (int i = 0; i < n; i++) with |= ids[i] == from;
        uint8_t *u = with ? unit(w, from) : NULL; if (u && AT(uint16_t, u, U_EQUIP) < 12) for (int k = 0; k < 8; k++) has |= AT(uint16_t, u, U_STOCK + STOCK * AT(uint16_t, u, U_EQUIP) + 0xc + 2 * k) == a;
        if (!a || !has || !skill_in_menu(a)) no = "not a skill of theirs"; else if (!skill_payable(from, a)) no = "cannot pay";
        else { for (int i = 0; i < nt; i++) useful |= !heal_useless(from, to[i], a, 0); if (!useful) no = "no effect"; }
        if (!no) {   // as the menu's own: everyone, then the cost, then the sound
            int cost = skill_cost(u, a); uint32_t kind = skill_cost_kind(u, a); for (int i = 0; i < nt; i++) heal(from, to[i], a, 0);
            if (cost > 0 && kind == 1) set_hp(from, AT(int32_t, u, U_HP) - cost); else if (cost > 0 && kind == 2) set_sp(from, AT(int32_t, u, U_SP) - cost);
            sound(0x195);
        }
    } else if (what == 3) { uint8_t *p = b >= 0 && b < (int)stock_max(h) ? unit(w, h) + U_STOCK + STOCK * b : NULL; if (!p || !(AT(uint16_t, p, 0) & 1) || AT(uint16_t, p, 2) != a) no = "not there"; else { persona_equip(h, b); sound(0x10); } }
    LOG("second: what %d (%d %d %d): %s", what, a, b, c, no ? no : "done");
}

#include "unseen.inc"

void second_tick(void) {   // the game's controller read
    static int off; static uint64_t next; if (off) return;
    static _Thread_local int mine; static _Atomic int said;   // mine: 1 the game's thread, -1 another one
    if (!mine) {
        static _Thread_local int tries; char nm[64] = "?"; int known = thr_name_of(pthread_self(), nm, sizeof nm); if (strchr(nm, '?') && tries++ < 300) return;   // not named yet
        mine = known && strstr(nm, "GameThread") ? 1 : -1; if (mine > 0 || said++ < 4) LOG("second: the controller is read on thread %s%s", nm, mine > 0 ? "" : ", not followed");
    }
    if (mine < 0) return;
    if (!g_base) {
        if (strcmp(dm_main_build(), BUILD) || getenv("DM_SECOND_OFF")) { off = 1; LOG("second: off (main's build is %s)", dm_main_build()); return; }
        for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main")) g_base = g_mod[i].base;
        if (!g_base) return;
        LOG("second: reading the game's state");
    }
    uint64_t now = now_ns(); pthread_mutex_lock(&g_mu); int n = g_nask, what = 0, a = 0, b = 0, c = 0; if (n) { what = g_ask[0].what; a = g_ask[0].a; b = g_ask[0].b; c = g_ask[0].c; g_nask--; memmove(g_ask, g_ask + 1, (size_t)g_nask * sizeof g_ask[0]); } pthread_mutex_unlock(&g_mu);
    unseen_tick(now); if (!g_quiet) objects_walk(now, g_job.what);
    job_run(now);
    if (!n && now < next) return;
    next = now + (g_dungeon ? 100000000ull : 250000000ull); uint8_t *w = work(); if (!w) return;
    if (n) { if (what >= B_ATTACK) job_begin(what, a, b, c, now); else act(w, what, a, b, c); }
    look(w);
}
void second_ask(int what, int a, int b, int c) { LOG("second: a touch asks for %d (%d %d %d)", what, a, b, c); pthread_mutex_lock(&g_mu); if (g_nask < 8) { g_ask[g_nask].what = what; g_ask[g_nask].a = a; g_ask[g_nask].b = b; g_ask[g_nask].c = c; g_nask++; } pthread_mutex_unlock(&g_mu); }
void second_text(char *t, size_t n) { pthread_mutex_lock(&g_mu); snprintf(t, n, "%s", g_text); pthread_mutex_unlock(&g_mu); }
