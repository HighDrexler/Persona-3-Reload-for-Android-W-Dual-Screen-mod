// The least the 3D picture may shrink to, by the GPU's clock (DM_PERF 512; 2026-12-25). Unreal's dynamic resolution looks at how long the GPU was busy. The Fold's governor slows the GPU down until it is busy ~13 ms of
// a frame, whatever there is to do: the engine sees a GPU at its limit and makes the picture smaller, the governor slows it down again, and it ends at the smallest picture (672 wide) with the GPU at 160 to 430 of its 1300 MHz.
// So the floor goes up in steps of 5 % of 1080p while the clock is under 30 % of its highest, and down again over 42 %, or when the device is warm. A device whose GPU runs near its highest clock (the Thor) keeps 35 %.
typedef struct { float now, avg; int since, wait, up; } floor_st;
__attribute__((unused)) static float floor_next(floor_st *s, double mhz, double top, int warm) {   // twice a second: percent of 1080p
    enum { LOW = 35, HIGH = 70, STEP = 5, SOON = 8, LONGEST = 128 };
    if (!s->now) { s->now = LOW; s->wait = SOON; }
    if (!(mhz > 0) || !(top > 0)) return s->now = LOW;   // not known here
    float share = (float)(mhz / top); s->avg = s->avg ? s->avg + (share - s->avg) / 6 : share; s->since++;
    if (warm) { if (s->now > LOW && s->since >= 4) { s->now -= STEP; s->since = 0; } s->up = 0; s->wait = 64; return s->now; }
    if (s->avg > 0.42f) { if (s->now > LOW && s->since >= 4) { s->now -= STEP; s->since = 0; if (s->up) s->wait = s->wait * 2 < LONGEST ? s->wait * 2 : LONGEST; s->up = 0; } }   // a step that had to be taken back: the next one waits longer
    else if (s->avg < 0.30f && s->now < HIGH && s->since >= s->wait) { s->now += STEP; s->since = 0; s->up = 1; }
    else if (s->up && s->since > 40) { s->up = 0; s->wait = SOON; }
    return s->now;
}
