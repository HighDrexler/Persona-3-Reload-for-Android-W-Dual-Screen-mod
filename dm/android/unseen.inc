// The pause menu covers the whole screen with pictures of its own, and the game still draws the place behind it in every frame: in Tartarus' entrance hall that is about 20 of the 33 ms the Thor's GPU needed
// for the menu (its log of 2026-12-29). While the menu stands open the main view's show flag "Rendering" is off, the engine's own switch (showflag.rendering): it leaves its renderer before the first draw. The menu's
// pictures are drawn by a command of their own and the figure in it by a scene capture with flags of its own, so both stay. The addresses belong to the build second.c is made for.
// The menu (ACmpMainActor, 0xf581e0): state 2 closed, 3 to 7 opening, 8 open, 9 on to another page, 10 to 16 closing. A page draws its background in 8, 9 and 11; closing takes five frames under a picture
// of the whole screen, in which the place comes back. The System page leaves its background out under what it opens (0x1001cec), and kind 7 opens over something else: there the place is drawn on.
// DM_UNSEEN=0: always drawn; 1: the default; 2 and more: drawn and not drawn in turns of so many seconds (a measurement)
enum { W_MENU = 0x2f270, M_VTABLE = 0x703d970, M_KIND = 0x280, M_STATE = 0x288, M_PAGES = 0x2d68, M_NPAGES = 0x2d70, M_PAGE = 0x2d80, MENU_PAGES = 10, MENU_SYSTEM = 9, G_ENGINE = 0x85f7f68, E_VIEWPORT = 0x780, V_RENDERING = 0xb6 };
#define UNSEEN_AFTER 600000000ull   // so long the menu has to stand: what it shows while it comes in may still be see-through
#define UNSEEN_BACK  500000000ull   // so long after it the 3D picture stays at the size it had: the engine only knows frames without it
static _Atomic int g_unseen; static _Atomic uint32_t g_unseen_wide; static _Atomic uint64_t g_unseen_back;
int dm_unseen(void) { return atomic_load_explicit(&g_unseen, memory_order_relaxed); }   // is the place left out? (nvn_vk.c, perf.c)
unsigned dm_view_width(void);
float dm_pic_ceiling(void) {   // for hle_uecvar.c: percent of 1080p, 0: as set
    uint64_t t = atomic_load(&g_unseen_back); return dm_unseen() || (t && now_ns() - t < UNSEEN_BACK) ? (float)atomic_load(&g_unseen_wide) / 19.2f : 0;
}
static int menu_covers(uint8_t *w, int *state) {
    uint8_t *m = w ? AT(uint8_t *, w, W_MENU) : NULL; *state = -1; if (!m || AT(uint8_t *, m, 0) != g_base + M_VTABLE) return 0;
    int s = *state = AT(int32_t, m, M_STATE); uint8_t **pages = AT(uint8_t **, m, M_PAGES), *page = AT(uint8_t *, m, M_PAGE);
    return (s == 8 || s == 9) && AT(int32_t, m, M_KIND) != 7 && pages && AT(int32_t, m, M_NPAGES) == MENU_PAGES && page && page != pages[MENU_SYSTEM];
}
static void unseen_tick(uint64_t now) {   // the game's thread, at the start of every frame of its
    static int on = -1; static uint64_t since; static uint8_t *put; static int said;
    if (on < 0) { const char *e = getenv("DM_UNSEEN"); on = e ? atoi(e) : 1; if (on != 1) LOG("unseen: the place behind the pause menu is %s (DM_UNSEEN=%d)", on > 1 ? "drawn and not drawn in turns" : "always drawn", on); }
    if (on <= 0) return;
    int state, covers = menu_covers(work(), &state); if (!covers) since = 0; else if (!since) since = now | 1;
    int hide = covers && now - since >= UNSEEN_AFTER && (on == 1 || (now - since) / 1000000000ull / (uint64_t)on % 2 == 0);
    uint8_t *e = AT(uint8_t *, g_base, G_ENGINE), *v = e ? AT(uint8_t *, e, E_VIEWPORT) : NULL; if (put && v != put) { put = NULL; atomic_store(&g_unseen, 0); }
    if (!v || (!hide && !put)) return;
    uint8_t *f = v + V_RENDERING, is = *f; if (hide == !(is & 1) && hide == (put != NULL)) return;
    if (hide && !put && !(is & 1)) return;   // off already, and not by this
    if (hide && !put) atomic_store(&g_unseen_wide, dm_view_width());
    dm_guest_write_prepare(f, 1); *f = hide ? is & 0xfe : is | 1;
    if (hide != (put != NULL) && said++ < 200) { static uint64_t t; if (hide) LOG("unseen: the pause menu covers the place, which is not drawn now"); else LOG("unseen: the place is drawn again after %.1f s (menu state %d)", (double)(now - t) / 1e9, state); t = now; }
    if (!hide) atomic_store(&g_unseen_back, now); put = hide ? v : NULL; atomic_store(&g_unseen, hide);
}
