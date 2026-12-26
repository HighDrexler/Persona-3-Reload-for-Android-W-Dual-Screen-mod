// Even frames on a screen faster than the game (DM_VK_PACE=<frames a second>, 0 or unset: off). A Galaxy Z Fold 8's screen runs at 120 Hz, the game at 60: its frames come 8 to 27 ms apart, 16.7 on
// average, and without a time of their own each is shown at the next refresh, for 1, 2 or 3 of them in turn (a log of 2026-12-24: 13 % of all frames late, though 60 a second). So each present names the time
// it is meant for (VK_GOOGLE_display_timing): the one before it plus one frame, but never earlier than it can be ready. The plan thus settles behind the slowest usual frame and takes up the difference.
// The plan holds on to the refreshes that pictures were really shown at. Until 2026-12-25 it went by the refresh the system tells: the Fold tells 4.17 ms, a little different each time, and shows a picture every 8.33. The
// plan drifted across the real ones, up to all of its frames counted as late, and the lead stood at its end (29.2 ms in the same log): even pictures, but 20 ms later than they had to be (pc/pace_test.c acts it out)
typedef struct { uint64_t last, lead, step; unsigned calm; uint64_t late, n;   // the time given last; how long after the call a frame can be on the screen; a frame, in whole refreshes
    uint64_t told, unit, got, gap, even, shown; unsigned k, kn, m, good, jump; } pace_t;   // a refresh as told, and as seen (m of those); jump: the next one told is not the one after the last; the last picture's time on the screen; what lies between two pictures, how many of those shown came so
static uint64_t pace_near(uint64_t a, uint64_t b) { return a > b ? a - b : b - a; }
static void pace_rate(pace_t *p, unsigned fps, uint64_t refresh) {
    uint64_t want = 1000000000ull / fps; p->step = want; p->told = refresh; if (refresh) { uint64_t k = (want + refresh / 2) / refresh, s = k * refresh; if (k && pace_near(s, want) < want / 30) p->step = s; }   // 59.94 and the like: whole refreshes
    if (!p->lead) p->lead = want / 2; int whole = refresh && p->step % refresh == 0; if (!whole || !p->m || p->step / refresh % p->m) p->m = 1; p->unit = whole ? p->m * refresh : 0; p->k = p->kn = 0;
}
// The refreshes of the screen as far as they matter: between any two pictures lies a whole number of them. 0: nothing to hold on to: they do not divide a frame (90 Hz), or one is as long as a picture (60 Hz), which are even by themselves
static uint64_t pace_grid(const pace_t *p) { return p->got && p->unit <= (p->gap ? p->gap : p->step) / 2 ? p->unit : 0; }
static uint64_t pace_edge(uint64_t unit) { return unit / 4 > 2000000 ? 2000000 : unit / 4; }   // so long before a refresh a picture for it is asked for
static uint64_t pace_next(pace_t *p, uint64_t now) {   // the time for the frame presented now
    uint64_t can = now + p->lead, plan = p->last + p->step, u = pace_grid(p), most = (p->gap ? p->gap : p->step) / 2; p->n++;
    if (!p->last || plan + 4 * p->step < can) plan = can;   // the start, or a long stop: from here on
    else if (plan < can) { plan = u ? plan + (can - plan + u - 1) / u * u : can; p->calm = 0; }
    else if (plan > can + 2 * p->step) plan = can + 2 * p->step;   // never further ahead than two frames
    else if (plan > can + (u ? u + u / 4 : p->step * 3 / 4) && ++p->calm > (u ? 60u : 240u)) {   // a calm while: nearer again, by whole refreshes in one go, or a little at a time
        if (u) { uint64_t by = (plan - can) / u; plan -= (by > most / u ? most / u : by) * u; } else plan -= p->step / 8; p->calm = u ? 45 : 200; }
    if (u) { uint64_t e = pace_edge(u), base = p->got - p->got / u * u, at = plan + e, off = (at + u - base) % u; plan = off < u / 2 ? plan - off : plan + (u - off); }   // the nearest of the screen's own
    return p->last = plan;
}
static void pace_seen(pace_t *p, uint64_t want, uint64_t got, uint64_t refresh) {   // what became of an earlier one, in their order: late means that it takes longer than thought
    if (!got || got == ~0ull || got + 1000000000 < want || got > want + 1000000000) { p->jump = 1; return; }   // never shown, or not known
    if (p->got && !p->jump && got > p->got && got - p->got < 6 * p->step && refresh) {
        uint64_t d = got - p->got; unsigned k = (unsigned)((d + refresh / 2) / refresh); p->shown++; p->even += pace_near(d, p->gap ? p->gap : p->step) < (p->unit > refresh ? p->unit : refresh) / 2;
        for (unsigned a = p->k, b = k; b;) { unsigned r = a % b; a = b; p->k = b; b = r; }   // what divides them all, of the last 60
        if (++p->kn >= 60) { uint64_t u = p->k * refresh; if (u && p->step % refresh == 0) { while (u > refresh && u > 8500000 && !(p->k & 1)) { p->k /= 2; u /= 2; } if ((u == refresh || u <= 8500000) && p->step % u == 0) { p->m = p->k; p->unit = u; } } p->k = p->kn = 0; } }
    p->got = got; p->jump = 0; uint64_t u = pace_grid(p), late = u ? want + pace_edge(u) + u / 2 : want + refresh * 5 / 4;
    if (got > late) { p->late++; p->good = 0; uint64_t add = (got - want) / 4; p->lead += add > 3000000 ? 3000000 : add; } else if (p->lead > p->step / 4) p->lead -= u && ++p->good > 240 ? 24000 : 8000;
    uint64_t most = p->step * (u ? 9 : 7) / 4; if (p->lead > most) p->lead = most;
}
