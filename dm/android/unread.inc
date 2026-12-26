// DM_VK_UNREAD=1 (2026-12-23): which targets a pass draws that nobody looks at before they are drawn over. The hall of Tartarus has a pass that draws all of its meshes into a depth of its own (f2434978bbd58296, 218 draws,
// 0.9 ms) next to the depth pass, the main pass and the velocities; whether something reads it, no log told. Every 300 presents: each target (named by its pass's first pixel shader, as in DM_VK_TIMES; 8 is the depth), how
// often a frame it was drawn and how often of that it was cleared or replaced whole with no shader, copy or later pass having used it. Images with several levels or layers are left out: a pass writes one of them
static struct { int on; img *i[9]; uint64_t sh[1024], from; int n; struct { uint64_t sh; uint32_t w, h, slot, made, lost; } t[512]; } UR = {.on = -1};
static int unread_on(void) { if (UR.on < 0) { const char *e = getenv("DM_VK_UNREAD"); UR.on = e && *e == '1'; } return UR.on; }
static void unread_draw(uint64_t sh) { uint64_t *s = &UR.sh[g_pass_id & 1023]; if (!*s) *s = sh; }
static void unread_open(const VkRenderingAttachmentInfo *ca, const VkRenderingAttachmentInfo *da, VkRect2D area, VkExtent2D e) {
    int whole = !area.offset.x && !area.offset.y && area.extent.width == e.width && area.extent.height == e.height; UR.sh[g_pass_id & 1023] = 0;
    for (int k = 0; k < 9; k++) { img *i = UR.i[k]; if (!i || i->levels > 1 || i->layers > 1 || i->is3d) continue; const VkRenderingAttachmentInfo *a = k < 8 ? &ca[k] : da; if (!a || a->loadOp == LOAD_OP_NONE_) continue;
        int fresh = whole && (a->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR || a->loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE);
        if (i->ur_pass && g_pass_id - i->ur_pass < 1024 && fresh) { uint64_t sh = UR.sh[i->ur_pass & 1023]; int j = 0; while (j < UR.n && !(UR.t[j].sh == sh && UR.t[j].slot == i->ur_slot && UR.t[j].w == i->w && UR.t[j].h == i->h_)) j++;
            if (j == UR.n && UR.n < 512) { UR.n++; UR.t[j].sh = sh; UR.t[j].slot = i->ur_slot; UR.t[j].w = i->w; UR.t[j].h = i->h_; } if (j < 512) { UR.t[j].made++; UR.t[j].lost += !i->ur_used; } }
        if (fresh) { i->ur_pass = g_pass_id; i->ur_slot = (uint8_t)k; i->ur_used = 0; } else if (a->storeOp != VK_ATTACHMENT_STORE_OP_NONE) { i->ur_used = 0; if (!i->ur_pass) i->ur_slot = (uint8_t)k; i->ur_pass = g_pass_id; } }   // drawn on: what counts is whether the last state of it is used
}
static void unread_tell(void) {
    if (UR.on < 1) return; for (int j = 0; j < UR.n; j++) if (UR.t[j].lost) LOG("[vk unread] %016llx target %u, %ux%u: %.2f a frame, %.2f of them used by nobody", (unsigned long long)UR.t[j].sh, UR.t[j].slot, UR.t[j].w, UR.t[j].h, (double)UR.t[j].made / 300, (double)UR.t[j].lost / 300);
    LOG("[vk unread] %d kinds of targets looked at", UR.n); UR.n = 0; memset(UR.t, 0, sizeof UR.t);
}
unsigned vk_test_unread(int on, unsigned *made) { unsigned n = 0; *made = 0; for (int j = 0; j < UR.n; j++) n += UR.t[j].lost, *made += UR.t[j].made; UR.on = on; UR.n = 0; memset(UR.t, 0, sizeof UR.t); return n; }
