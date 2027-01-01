// Unreal console variables found by their registered names, and the texture streaming pool the profile's ue_texture_pool raises.
// The rewriter finds each TAutoConsoleVariable the host may write in main (dm/tools/ue_cvar.py: its static constructor's registration, in any Unreal 4 / 5 build) and names it in main's
// fixups (UE_CVAR:<name>); the object holds at +0x10 the pointer to the variable's value, the game thread's copy, then the render thread's. Called on every present (hle_nvn.c)
#include "hle.h"
#include <mach/mach.h>
#include <TargetConditionals.h>

static int rd(uint64_t a, void *out, size_t n) { vm_size_t got = 0; return a >= 0x1000 && vm_read_overwrite(mach_task_self(), (vm_address_t)a, n, (vm_address_t)out, &got) == KERN_SUCCESS && got == n; }

// main's offset of the TAutoConsoleVariable registered under `name`, 0 if the rewriter found none (not an Unreal main, not one of ue_cvar.py's NAMES, or registered at two objects)
uint64_t dm_ue_cvar(const char *name) {
    for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main"))
        for (int k = 0; k < g_mod[i].n_ue_cvar; k++) if (!g_mod[i].ue_cvar[k].ref && !strcmp(g_mod[i].ue_cvar[k].name, name)) return g_mod[i].ue_cvar[k].off;
    return 0;
}

// ue_texture_pool: r.Streaming.PoolSize, the megabytes Unreal's texture streamer keeps resident; past it the streamer drops the top mips of the textures in view. The game's
// device profile sets it (DRAGON QUEST VII Reimagined: 200 on the Switch, 1000 on Windows) and the streaming manager reads it again whenever it changes. The host raises a smaller
// value the game sets to the target, whenever the game sets it back; a larger one, or -1 (no pool size: the engine sizes its pool otherwise), stays. The profile key applies on the
// Mac; on iOS only DM_UE_TEXTURE_POOL turns it on (Documents/env.txt), until an iPhone run shows the memory fits. DM_UE_TEXTURE_POOL=0 leaves the game's value
static void ue_pool_tick(void) {
    static int state = -1, target, nlog, lower; static uint64_t obj_off; static const char *src;
    if (!state) return;
    if (state < 0) {
        state = 0;
        const char *e = getenv("DM_UE_TEXTURE_POOL");
        target = e ? atoi(e) : TARGET_OS_IPHONE ? 0 : DM_GAME_UE_TEXTURE_POOL; src = e ? "DM_UE_TEXTURE_POOL" : "game profile ue_texture_pool"; lower = e != NULL;
        if (target <= 0) { if (DM_GAME_UE_TEXTURE_POOL) LOG("main: Unreal r.Streaming.PoolSize left as the game sets it (%s)", e ? src : "iOS without DM_UE_TEXTURE_POOL"); return; }
        obj_off = dm_ue_cvar("r.Streaming.PoolSize");
        if (!obj_off) { LOG("[RED] main: Unreal r.Streaming.PoolSize not found in main by the rewriter (ue_cvar.py; %s %d MB not applied)", src, target); return; }
        LOG("main: Unreal r.Streaming.PoolSize at main+%#llx, %s %d MB (%s)", (unsigned long long)obj_off, lower ? "set to" : "raised to", target, src);
        state = 1;
    }
    uint8_t *base = NULL;
    for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main")) base = g_mod[i].base;
    uint64_t val;
    if (!base || !rd((uint64_t)(uintptr_t)(base + obj_off + 0x10), &val, sizeof val) || !val) return;   // not created yet
    for (int c = 0; c < 2; c++) {
        int32_t cur, *p = (int32_t *)(uintptr_t)(val + 4 * (uint64_t)c);
        if (!rd((uint64_t)(uintptr_t)p, &cur, sizeof cur) || cur <= 0 || cur == target) continue;
        if (cur > target && !lower) continue;   // the profile only raises the pool; DM_UE_TEXTURE_POOL (the launcher's Texture memory) sets it either way
        dm_guest_write_prepare(p, sizeof *p); __atomic_store_n(p, target, __ATOMIC_RELAXED);
        if (nlog < 8) { nlog++; LOG("main: Unreal r.Streaming.PoolSize (%s thread) %d → %d MB (%s)", c ? "render" : "game", cur, target, src); }
    }
}

// Render scale (DM_RENDER_SCALE, the launcher's Render scale, 0.5 to 1.0): the 3D views at that fraction of the size the game picks. Unreal sizes them by r.ScreenPercentage, and,
// while its dynamic resolution runs (r.DynamicRes.OperationMode not 0), by a percentage between the Min and Max ones. The host keeps each copy (game thread, render thread) at
// the game's own value times the scale: a value the game writes again becomes its new own value. 1.0, unset, or a main without the variables leaves the game's sizes
typedef struct { const char *name; uint64_t off; float own[2], put[2]; int have[2]; } ue_pct;
static ue_pct g_pct[2] = { { "r.ScreenPercentage" }, { "r.DynamicRes.MaxScreenPercentage" } };
static void ue_render_scale_tick(void) {
    static int state = -1, nlog; static float scale; static uint64_t mode_off;
    if (!state) return;
    if (state < 0) {
        state = 0;
        const char *e = getenv("DM_RENDER_SCALE"); if (!e) return;
        char *end; float sc = strtof(e, &end);
        if (end == e || *end || !(sc >= 0.5f && sc <= 1.0f)) { LOG("[RED] DM_RENDER_SCALE=%s: Unreal's render scale takes 0.5 to 1.0; keeping the game's size", e); return; }
        if (sc > 0.999f) return;
        for (int i = 0; i < 2; i++) g_pct[i].off = dm_ue_cvar(g_pct[i].name);
        mode_off = dm_ue_cvar("r.DynamicRes.OperationMode");
        if (!g_pct[0].off) { if (dm_ue_cvar("t.MaxFPS")) LOG("[RED] main: Unreal r.ScreenPercentage not found by the rewriter (ue_cvar.py): DM_RENDER_SCALE=%s not applied", e); return; }
        scale = sc; state = 1;
        LOG("main: Unreal render scale %.2f (DM_RENDER_SCALE): r.ScreenPercentage at main+%#llx%s", sc, (unsigned long long)g_pct[0].off, g_pct[1].off ? ", dynamic resolution's top too" : "");
    }
    uint8_t *base = NULL;
    for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main")) base = g_mod[i].base;
    if (!base) return;
    int32_t mode = 0; uint64_t mv;
    if (mode_off && rd((uint64_t)(uintptr_t)(base + mode_off + 0x10), &mv, sizeof mv) && mv) rd(mv, &mode, sizeof mode);
    static int last_mode = -1;
    if (mode != last_mode) { if (nlog < 24) { nlog++; LOG("main: Unreal r.DynamicRes.OperationMode %d (render scale %.2f)", mode, scale); } last_mode = mode; }
    for (int i = 0; i < 2; i++) {
        ue_pct *v = &g_pct[i]; uint64_t val;
        if (!v->off || !rd((uint64_t)(uintptr_t)(base + v->off + 0x10), &val, sizeof val) || !val) continue;   // not created yet
        for (int c = 0; c < 2; c++) {
            float cur, *p = (float *)(uintptr_t)(val + 4 * (uint64_t)c);
            if (!rd((uint64_t)(uintptr_t)p, &cur, sizeof cur) || !(cur > 1.0f && cur <= 400.0f)) continue;
            if (v->have[c] && cur == v->put[c]) continue;   // still ours
            float want = cur * scale; if (want < 10.0f) want = 10.0f;
            v->own[c] = cur; v->put[c] = want; v->have[c] = 1;
            dm_guest_write_prepare(p, sizeof *p); __atomic_store_n((uint32_t *)p, *(uint32_t *)&want, __ATOMIC_RELAXED);
            if (nlog < 24) { nlog++; LOG("main: Unreal %s (%s thread) %g → %g (render scale %.2f)", v->name, c ? "render" : "game", cur, want, scale); }
        }
    }
}

// Texture detail (DM_UE_MIP_BIAS, the launcher's Texture detail, 0 to 3): r.Streaming.MipBias, the mip levels Unreal's texture streamer leaves out of every streamed texture.
// One level is a quarter of a texture's memory, so 1 keeps about a quarter of what the streamer would load, and the pool's memory goes further. The streamer reads the variable at
// each update; the game's scalability may write it (sg.TextureQuality), so each copy (game thread, render thread) is kept at least the player's value. 0, unset, or a main without it leaves the game's
static void ue_mip_bias_tick(void) {
    static int state = -1, nlog; static float target; static uint64_t off;
    if (!state) return;
    if (state < 0) {
        state = 0;
        const char *e = getenv("DM_UE_MIP_BIAS"); if (!e) return;
        char *end; float b = strtof(e, &end);
        if (end == e || *end || !(b >= 0.0f && b <= 3.0f)) { LOG("[RED] DM_UE_MIP_BIAS=%s: takes 0 to 3; keeping the game's texture detail", e); return; }
        if (b <= 0.0f) return;
        if (!(off = dm_ue_cvar("r.Streaming.MipBias"))) { LOG("[RED] main: Unreal r.Streaming.MipBias not found by the rewriter (ue_cvar.py): DM_UE_MIP_BIAS=%s not applied", e); return; }
        target = b; state = 1;
        LOG("main: Unreal r.Streaming.MipBias at main+%#llx, kept at least %g (DM_UE_MIP_BIAS)", (unsigned long long)off, b);
    }
    uint8_t *base = NULL;
    for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main")) base = g_mod[i].base;
    uint64_t val;
    if (!base || !rd((uint64_t)(uintptr_t)(base + off + 0x10), &val, sizeof val) || !val) return;   // not created yet
    for (int c = 0; c < 2; c++) {
        float cur, *p = (float *)(uintptr_t)(val + 4 * (uint64_t)c);
        if (!rd((uint64_t)(uintptr_t)p, &cur, sizeof cur) || !(cur >= -16.0f && cur < target)) continue;   // not a sane float, or the game's is already at least ours
        dm_guest_write_prepare(p, sizeof *p); __atomic_store_n((uint32_t *)p, *(uint32_t *)&target, __ATOMIC_RELAXED);
        if (nlog < 8) { nlog++; LOG("main: Unreal r.Streaming.MipBias (%s thread) %g → %g (DM_UE_MIP_BIAS)", c ? "render" : "game", cur, target); }
    }
}

// Characters' models by the size they are drawn at (DM_UE_LOD=<percent>, off without it). A character has up to three models (Persona 3 Reload: all of its triangles, 70 %, 40 %) and Unreal picks one by the
// share of the screen the character takes, whatever resolution the 3D picture has: at 35 % of 1080p a figure 20 pixels high still gets what is meant for one of 60. The host scales the engine's own setting for it,
// r.SkeletalMeshLODRadiusScale, by the picture's width over 1920: 100 is the game's detail for each pixel drawn, 200 twice that. The engine takes 0.25 to 1. Crowds in the streets force their models and stay as they are; in battles only the Theurgia scenes do (BP_BtlTheurgiaController: DisableLOD, then RestoreLOD).
// Lighter models make the picture larger again under dynamic resolution, which would ask for the heavier ones, and round it goes. So there is a gap, down at 10 % less, up at 30 % more; and each time going up had to
// be taken back within 15 seconds, the next one waits twice as long, 2 to 32 seconds, unless the picture is far larger (another place). DM_UE_LOD_AB=<seconds>: on and off in turns (a measurement)
__attribute__((weak)) unsigned dm_view_width(void) { return 0; }   // how wide the renderer last drew the 3D picture (nvn_vk.c), 0: not known
// A figure of a menu is drawn into a picture of its own, 1920 wide beside a place of 672, and one setting holds for both: while there is such a picture the models are those for its size, at once and without the gap
__attribute__((weak)) unsigned dm_side_width(void) { return 0; }
typedef struct { float now; int since, up, wait; } lod_step;   // the scale in use; frames since the last change, since the last one up, and what going up waits
static void lod_next(lod_step *l, float seen) {   // seen: what the drawn size asks for
    enum { SOON = 120, PROVEN = 900, LONGEST = 1920, NEVER = 1 << 20 };
    if (seen > 0.99f) seen = 1; if (seen < 0.25f) seen = 0.25f;
    if (!l->now) { *l = (lod_step){seen, 0, NEVER, SOON}; return; }
    if (l->since < NEVER) l->since++; if (l->up < NEVER && ++l->up == PROVEN) l->wait = SOON;
    if (seen < l->now * 0.9f && (l->since >= SOON || l->up < PROVEN)) { if (l->up < PROVEN) l->wait = l->wait * 2 < LONGEST ? l->wait * 2 : LONGEST; l->now = seen; l->since = 0; l->up = NEVER; }
    else if (l->since >= (seen > l->now * 1.7f ? SOON : l->wait) && (seen > l->now * 1.3f || (seen == 1 && l->now < 1))) { l->now = seen; l->since = l->up = 0; }
}
static void ue_lod_tick(void) {
    static int state = -1, nlog, ab, turn; static float part, slow, own[2], put[2]; static uint64_t off, tick; static lod_step l;
    if (!state) return;
    if (state < 0) {
        state = 0; const char *e = getenv("DM_UE_LOD"); int v = e ? atoi(e) : 0; if (v <= 0) return;
        if (v < 25 || v > 400) { LOG("[RED] DM_UE_LOD=%s: takes 25 to 400 (percent); the game's own models", e); return; }
        if (!(off = dm_ue_cvar("r.SkeletalMeshLODRadiusScale"))) { LOG("[RED] main: Unreal r.SkeletalMeshLODRadiusScale not found by the rewriter (ue_cvar.py): DM_UE_LOD=%s not applied", e); return; }
        part = (float)v / 100; e = getenv("DM_UE_LOD_AB"); ab = e ? atoi(e) * 60 : 0; turn = 1; state = 1; LOG("main: characters' models by the size they are drawn at, %d %% (DM_UE_LOD)%s", v, ab > 0 ? ", on and off in turns" : "");
    }
    unsigned w = dm_view_width(); uint8_t *base = NULL; uint64_t val; if (!w) return;
    for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main")) base = g_mod[i].base;
    if (!base || !rd((uint64_t)(uintptr_t)(base + off + 0x10), &val, sizeof val) || !val) return;   // not created yet
    float s = (float)w / 1920 * part, was = l.now, now; slow = slow ? slow + (s - slow) / 32 : s; unsigned side = dm_side_width();
    if (side > w && l.now) { now = (float)side / 1920 * part; if (now > 0.99f) now = 1; if (now < l.now) now = l.now; } else { lod_next(&l, slow); now = l.now; }
    if (ab > 0 && tick++ % (uint64_t)ab == 0) { turn = !turn; LOG("[lod] turn: %s", turn ? "by the drawn size" : "the game's own"); }
    if (l.now != was && nlog < 40) { nlog++; LOG("main: characters' models at %.2f of their size on the screen (3D picture %u wide)", l.now, w); }
    for (int c = 0; c < 2; c++) {
        float cur, *p = (float *)(uintptr_t)(val + 4 * (uint64_t)c); if (!rd((uint64_t)(uintptr_t)p, &cur, sizeof cur) || !(cur > 0 && cur <= 16)) continue;
        if (!put[c] || cur != put[c]) own[c] = cur;   // the game's, or written by it again
        float want = turn ? own[c] * now : own[c]; put[c] = want; if (cur == want) continue;
        dm_guest_write_prepare(p, sizeof *p); __atomic_store_n((uint32_t *)p, *(uint32_t *)&want, __ATOMIC_RELAXED);
    }
}

// The least the 3D picture may shrink to can be higher than what is set, while the GPU has clock to spare (android/floor.inc); never above the most that is set
__attribute__((weak)) float dm_pic_floor(void) { return 0; }
// The most it may grow to while the place behind a menu is not drawn, and just after: the size it had (android/unseen.inc). 0: as set
__attribute__((weak)) float dm_pic_ceiling(void) { return 0; }
// DM_UE_EASE="<name>=<value> .. | <name>=<value> ..": like DM_UE_SET, but only while the GPU needs longer than a frame may take with the 3D picture at its smallest, where dynamic resolution has nothing left to give
// (the Thor in Tartarus: 17.6 ms on average in the frames that came late, 672 wide all the time). One step at a time: what stands before the first bar, then what stands behind it. The game's own values come back once
// there is room, and a step that had to be taken again within half a minute stays twice as long the next time. DM_UE_EASE_AB=<seconds>: all steps on and off in turns, whatever the GPU does (a measurement)
__attribute__((weak)) void dm_gpu_count(uint64_t *ns, uint64_t *frames) { *ns = *frames = 0; }   // perf.c
__attribute__((weak)) int dm_unseen(void) { return 0; }                                          // unseen.inc
typedef struct { float ms; int step, over, under, since, off, hold; } ease_t;   // the GPU's time a frame, smoothed; the step in use; frames over and under; frames since the last change, since a step was taken back
static int ease_next(ease_t *s, float ms, float frame, int smallest, int steps) {   // at each present; frame: what one may take, ms; smallest: the picture has the least size it may have
    enum { SOON = 90, HOLD = 600, LONGEST = 9600, PROVEN = 1800, NEVER = 1 << 20 };
    if (!s->hold) { s->hold = HOLD; s->off = s->since = NEVER; }
    if (ms > 2 * frame) ms = 2 * frame; s->ms = s->ms ? s->ms + (ms - s->ms) / 32 : ms; if (s->since < NEVER) s->since++; if (s->off < NEVER) s->off++;
    int over = smallest && s->ms > 0.97f * frame, under = !smallest || s->ms < 0.8f * frame; s->over = over ? s->over + 1 : s->over > 2 ? s->over - 2 : 0; s->under = under ? s->under + 1 : 0;
    if (s->over >= SOON && s->since >= 2 * SOON && s->step < steps) { s->hold = s->off < PROVEN ? (s->hold * 2 < LONGEST ? s->hold * 2 : LONGEST) : s->step ? s->hold : HOLD; s->step++; s->since = s->over = s->under = 0; }
    else if (s->step && s->under >= SOON && s->since >= s->hold) { s->step--; s->since = s->off = s->over = s->under = 0; }
    return s->step;
}
// DM_UE_SET="<name>=<value> ...": any of the variables the rewriter names (ue_cvar.py SETTINGS), kept at that value whatever the game writes. A value with a point is a float, one without an integer:
// as the engine declares it (r.ContactShadows=0, r.TemporalAA.HistoryScreenPercentage=100.0). Those the engine keeps in a global of its own (UE_REF) have one copy, the others one for each thread
static void ue_set_tick(void) {
    static struct { char name[48]; uint64_t off; int ref, flt, told, step; union { int32_t i; float f; uint32_t u; } v, was[2]; uint8_t put[2]; } set[32]; static int n = -1, least = -1, top = -1, steps, ab; static float own, most, frame; static ease_t ease;   // step: 0 always, else from that step of DM_UE_EASE on; was, put: the game's value under it
    if (!n) return;
    uint8_t *base = NULL; const module_t *m = NULL;
    for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main")) { m = &g_mod[i]; base = g_mod[i].base; }
    if (!base) return;
    if (n < 0) {
        n = 0; for (int from = 0; from < 2; from++) { const char *var = from ? "DM_UE_EASE" : "DM_UE_SET", *e = getenv(var); int step = from; if (!e) continue;
        for (const char *p = e; *p && n < 32; ) {
            while (*p == ' ' || *p == ';' || (from && *p == '|')) step += *p++ == '|'; size_t l = strcspn(p, "=; "); if (!l) break;
            const char *v = p + l; if (*v != '=' || l >= sizeof set[0].name) { LOG("[RED] %s: not understood at \"%.40s\"", var, p); break; }
            char t[32]; size_t vl = strcspn(++v, "; "); if (!vl || vl >= sizeof t) break; memcpy(t, v, vl); t[vl] = 0;
            memcpy(set[n].name, p, l); set[n].name[l] = 0; p = v + vl; int k = 0;
            while (k < m->n_ue_cvar && strcmp(m->ue_cvar[k].name, set[n].name)) k++;
            if (k == m->n_ue_cvar) { LOG("[RED] main: Unreal %s not found by the rewriter (ue_cvar.py SETTINGS): %s leaves it", set[n].name, var); continue; }
            int twice = 0; while (twice < n && strcmp(set[twice].name, set[n].name)) twice++; if (from && twice < n) continue;   // DM_UE_SET has it for good
            set[n].off = m->ue_cvar[k].off; set[n].ref = m->ue_cvar[k].ref; if ((set[n].flt = strchr(t, '.') != NULL)) set[n].v.f = strtof(t, NULL); else set[n].v.i = atoi(t);
            if (set[n].flt && !strcmp(set[n].name, "r.DynamicRes.MinScreenPercentage")) { least = n; own = set[n].v.f; } if (set[n].flt && !strcmp(set[n].name, "r.DynamicRes.MaxScreenPercentage")) { top = n; most = set[n].v.f; }
            set[n].step = step; if (step > steps) steps = step; n++;
        } }
        if (!n) return; const char *e = getenv("DM_FPS_TARGET"); int fps = e ? atoi(e) : 0; frame = 1000.0f / (float)(fps > 0 ? fps : 60); e = getenv("DM_UE_EASE_AB"); ab = e ? atoi(e) * 60 : 0;
        if (steps) LOG("main: under a full GPU, with the 3D picture at its smallest: %s (DM_UE_EASE)%s", getenv("DM_UE_EASE"), ab > 0 ? ", on and off in turns" : "");
    }
    if (steps) {
        static uint64_t ns0, f0, tick; static int nlog; uint64_t ns, f; dm_gpu_count(&ns, &f); int was = ease.step; unsigned w = dm_view_width();
        if (ab > 0) ease.step = tick++ / (uint64_t)ab % 2 ? steps : 0;
        else if (f > f0 && f0 && w && !dm_unseen()) ease_next(&ease, (float)(ns - ns0) / (float)(f - f0) / 1e6f, frame, least < 0 || (float)w <= set[least].v.f * 19.2f + 16, steps);
        f0 = f; ns0 = ns; static uint64_t sns, sf; if (!sf) { sns = ns; sf = f; }
        if (ease.step != was) { if (nlog < 200 && f > sf) { nlog++; LOG("[ease] step %d of %d; at step %d the GPU took %.2f ms a frame over %llu frames; the 3D picture %u wide", ease.step, steps, was, (double)(ns - sns) / (double)(f - sf) / 1e6, (unsigned long long)(f - sf), w); } sns = ns; sf = f; }
    }
    if (least >= 0) { float f = dm_pic_floor(); if (f > most) f = most; set[least].v.f = f > own ? f : own; }
    if (top >= 0) { float f = dm_pic_ceiling(), lo = least >= 0 ? set[least].v.f : 0; set[top].v.f = !(f > 0) || f >= most ? most : f > lo ? f : lo; }
    for (int i = 0; i < n; i++) {
        uint64_t at = (uint64_t)(uintptr_t)(base + set[i].off); if (!set[i].ref && (!rd(at + 0x10, &at, sizeof at) || !at)) continue;   // not created yet
        for (int c = 0; c < (set[i].ref ? 1 : 2); c++) {
            uint32_t cur, *p = (uint32_t *)(uintptr_t)(at + 4 * (uint64_t)c); if (!rd((uint64_t)(uintptr_t)p, &cur, sizeof cur)) continue;
            if (set[i].step > ease.step) { if (set[i].put[c] && cur == set[i].v.u) { dm_guest_write_prepare(p, sizeof *p); __atomic_store_n(p, set[i].was[c].u, __ATOMIC_RELAXED); } set[i].put[c] = 0; continue; }   // the game's again, unless it has written since
            if (cur == set[i].v.u) continue; if (set[i].step) { set[i].was[c].u = cur; set[i].put[c] = 1; }
            dm_guest_write_prepare(p, sizeof *p); __atomic_store_n(p, set[i].v.u, __ATOMIC_RELAXED);
            if (!set[i].step && set[i].told++ < 3) { if (set[i].flt) { float o; memcpy(&o, &cur, 4); LOG("main: Unreal %s %g → %g (DM_UE_SET)", set[i].name, o, set[i].v.f); } else LOG("main: Unreal %s %d → %d (DM_UE_SET)", set[i].name, (int)cur, set[i].v.i); }
        }
    }
}

void dm_ue_cvar_tick(void) { ue_pool_tick(); ue_render_scale_tick(); ue_mip_bias_tick(); ue_lod_tick(); ue_set_tick(); }

