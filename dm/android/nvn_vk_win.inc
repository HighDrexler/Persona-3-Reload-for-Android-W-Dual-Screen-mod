// The window: part of nvn_vk.c. The front end hands over its native window (ANativeWindow on Android, HWND in the PC test) and takes it back; a present copies the game's picture into the swapchain, turned as the panel is mounted (turn.inc)
enum { WSLOT = 6, WIMG = 32 };   // WSLOT: acquires under way; two a present with a picture between the game's (fgen.inc), three presents deep either way
static struct { pthread_mutex_t mu; void *native; VkSurfaceKHR sf; VkSwapchainKHR sc; VkImage im[WIMG]; VkSemaphore acq[WSLOT], rel[WIMG]; uint64_t f[WSLOT]; uint32_t n, w, h, iw, ih; VkFormat fmt; VkSurfaceTransformFlagBitsKHR tf; int srgb, redo, turn, sub, lost; unsigned k; } W = {.mu = PTHREAD_MUTEX_INITIALIZER};   // w, h: as the player sees it; iw, ih: its images, turned clockwise by turn degrees; tf: the panel's when they were made
static _Atomic int g_has_window; uint8_t *vk_window_peek, *vk_window_peek2;   // vk_test.c: (2: of its second picture, fgen.inc) the next present's picture as the player sees it, RGBA rows
#include "turn.inc"

static void win_drop(void) {   // W.mu held
    if (W.sc) { mtl_finish(); pthread_mutex_lock(&g_qmu); vkQueueWaitIdle(g_q); pthread_mutex_unlock(&g_qmu); turn_views(0); vkDestroySwapchainKHR(g_dev, W.sc, NULL); W.sc = VK_NULL_HANDLE; }
    for (int i = 0; i < WIMG; i++) if (W.rel[i]) { vkDestroySemaphore(g_dev, W.rel[i], NULL); W.rel[i] = VK_NULL_HANDLE; }
    for (int i = 0; i < WSLOT; i++) { if (W.acq[i]) vkDestroySemaphore(g_dev, W.acq[i], NULL); W.acq[i] = VK_NULL_HANDLE; W.f[i] = 0; }
}
static int win_surf(void) {   // W.mu held: the window's surface, made anew. 0: none
    win_drop(); if (W.sf) vkDestroySurfaceKHR(g_inst, W.sf, NULL); W.sf = VK_NULL_HANDLE; if (!W.native || !g_can_window) return 0;
    VkResult (VKAPI_PTR *mk)(VkInstance, const surf_info *, const VkAllocationCallbacks *, VkSurfaceKHR *) = (VkResult (VKAPI_PTR *)(VkInstance, const surf_info *, const VkAllocationCallbacks *, VkSurfaceKHR *))g_gipa(g_inst, SURFACE_FN);
    surf_info si = {(VkStructureType)SURF_TYPE, .window = W.native}; VkResult r = mk ? mk(g_inst, &si, NULL, &W.sf) : VK_ERROR_EXTENSION_NOT_PRESENT; VkBool32 ok = 0;
    if (r) { RED_FEW(4, "no surface for the window (%d)", (int)r); W.sf = VK_NULL_HANDLE; return 0; }
    if (vkGetPhysicalDeviceSurfaceSupportKHR(g_pd, g_qfam, W.sf, &ok) || !ok) { RED_FEW(4, "this queue cannot present to the window"); vkDestroySurfaceKHR(g_inst, W.sf, NULL); W.sf = VK_NULL_HANDLE; return 0; }
    return 1;
}
// Any thread. NULL: the window goes away, and nothing uses it once this returns (Android's surfaceDestroyed)
void vk_window_set(void *native) {
    mtl_init(); pthread_mutex_lock(&W.mu); atomic_store(&g_has_window, 0); W.native = native; W.lost = 0;
    if (native && !g_can_window) RED_FEW(1, "the driver has no surfaces or swapchains: no picture"); atomic_store(&g_has_window, win_surf()); pthread_mutex_unlock(&W.mu);
}
void vk_window_size(uint32_t *w, uint32_t *h) { pthread_mutex_lock(&W.mu); *w = W.w; *h = W.h; pthread_mutex_unlock(&W.mu); }
int mtl_has_window(void) { return atomic_load(&g_has_window); }
static struct { pace_t p; uint64_t refresh, want[16]; uint32_t id, seen; unsigned said; uint64_t told_n, told_late, told_even, told_shown; } PC_;
static void pace_new(void) { if (!g_can_pace) return; VkRefreshCycleDurationGOOGLE c = {0}; if (p_refresh(g_dev, W.sc, &c)) c.refreshDuration = 0; memset(&PC_.p, 0, sizeof PC_.p); memset(PC_.want, 0, sizeof PC_.want); PC_.told_n = PC_.told_late = PC_.told_even = PC_.told_shown = 0; PC_.refresh = c.refreshDuration; pace_rate(&PC_.p, pace_fps(), PC_.refresh); LOG("[vk] the screen shows a picture every %.2f ms, the game's get %.2f ms each", (double)PC_.refresh / 1e6, (double)PC_.p.step / 1e6); }
static VkPresentTimeGOOGLE pace_time(int next, int half) {   // W.mu held; before a present. next: another frame of the game's; half: the later one of its two pictures (fgen.inc)
    VkPastPresentationTimingGOOGLE t[16]; uint32_t n = 16; VkResult r = p_shown(g_dev, W.sc, &n, t); if (r == VK_SUCCESS || r == VK_INCOMPLETE) for (uint32_t i = 0; i < n; i++) if (PC_.want[t[i].presentID % 16] && PC_.want[t[i].presentID % 16] == t[i].desiredPresentTime) { if (t[i].presentID != PC_.seen + 1) PC_.p.jump = 1; PC_.seen = t[i].presentID; pace_seen(&PC_.p, t[i].desiredPresentTime, t[i].actualPresentTime, PC_.refresh); }
    PC_.p.gap = fg_on() > 0 ? PC_.p.step / 2 : PC_.p.step;
    if (!(++PC_.said % 600)) { VkRefreshCycleDurationGOOGLE c = {0}; if (!p_refresh(g_dev, W.sc, &c) && c.refreshDuration && c.refreshDuration != PC_.refresh) { PC_.refresh = c.refreshDuration; pace_rate(&PC_.p, pace_fps(), PC_.refresh); }   // the system changes the screen's rate as it likes
        LOG("[vk] pacing: %llu of %llu frames later than their time, %.1f ms from the call to the screen, a refresh is %.2f ms, seen %.2f; %llu of %llu pictures came evenly", (unsigned long long)(PC_.p.late - PC_.told_late), (unsigned long long)(PC_.p.n - PC_.told_n), (double)PC_.p.lead / 1e6, (double)PC_.refresh / 1e6, (double)PC_.p.unit / 1e6, (unsigned long long)(PC_.p.even - PC_.told_even), (unsigned long long)(PC_.p.shown - PC_.told_shown)); PC_.told_late = PC_.p.late; PC_.told_n = PC_.p.n; PC_.told_even = PC_.p.even; PC_.told_shown = PC_.p.shown; }
    uint64_t w = (next ? pace_next(&PC_.p, now_ns()) : PC_.p.last) + (half ? PC_.p.step / 2 : 0); PC_.id++; PC_.want[PC_.id % 16] = w; return (VkPresentTimeGOOGLE){PC_.id, w};
}
static int win_make(int srgb) {
    win_drop(); VkSurfaceCapabilitiesKHR c; VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_pd, W.sf, &c); W.lost = r == VK_ERROR_SURFACE_LOST_KHR; if (r) return 0;
    W.w = c.currentExtent.width; W.h = c.currentExtent.height; if (W.w == ~0u) { W.w = c.minImageExtent.width > 1920 ? c.minImageExtent.width : 1920; W.h = c.minImageExtent.height > 1080 ? c.minImageExtent.height : 1080; } if (!W.w || !W.h) return 0;   // minimized
    int as = turn_env(); W.sub = 0; W.tf = c.currentTransform; W.turn = as >= 0 ? as : c.supportedTransforms & c.currentTransform ? turn_of(c.currentTransform) : 0; W.iw = W.w; W.ih = W.h;   // the window's size is given upright, whatever its panel's turn
    int quarter = W.turn % 180 != 0; if (quarter && as > 0) { W.w = W.ih; W.h = W.iw; } else if (quarter) { W.iw = W.h; W.ih = W.w; }
    VkSurfaceFormatKHR f[64]; uint32_t nf = 64, pick = ~0u; r = vkGetPhysicalDeviceSurfaceFormatsKHR(g_pd, W.sf, &nf, f); if (r < 0 || !nf) return 0;
    const VkFormat want[2][2] = {{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM}, {VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_SRGB}};   // the picture's own kind: a blit between an sRGB image and a plain one converts the values
    for (int a = 0; a < 2 && pick == ~0u; a++) for (uint32_t i = 0; i < nf; i++) if (f[i].format == want[srgb][a] && f[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { pick = i; break; }
    if (pick == ~0u) { RED_FEW(2, "the window takes no 8-bit %s picture: colours will be off", srgb ? "sRGB" : "plain"); pick = 0; }
    uint32_t n = c.minImageCount + 1 < 3 ? 3 : c.minImageCount + 1; if (g_can_pace && n < 4) n = 4; if (fg_on() > 0) n++;   // two pictures wait for their time
    if (c.maxImageCount && n > c.maxImageCount) n = c.maxImageCount;
    VkSwapchainCreateInfoKHR sc = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, .surface = W.sf, .minImageCount = n, .imageFormat = f[pick].format, .imageColorSpace = f[pick].colorSpace, .imageExtent = {W.iw, W.ih}, .imageArrayLayers = 1,
        .imageUsage = (quarter ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_TRANSFER_DST_BIT) | (vk_window_peek ? c.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0), .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = W.turn && as < 0 ? c.currentTransform : c.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : c.currentTransform,
        .compositeAlpha = c.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, .presentMode = VK_PRESENT_MODE_FIFO_KHR, .clipped = 1};
    r = vkCreateSwapchainKHR(g_dev, &sc, NULL, &W.sc); if (r) { RED_FEW(4, "no swapchain of %ux%u (%d)", W.iw, W.ih, (int)r); W.sc = VK_NULL_HANDLE; W.lost = r == VK_ERROR_SURFACE_LOST_KHR; return 0; }
    W.n = 0; if ((r = vkGetSwapchainImagesKHR(g_dev, W.sc, &W.n, NULL)) || W.n > WIMG || (r = vkGetSwapchainImagesKHR(g_dev, W.sc, &W.n, W.im))) { RED_FEW(4, "a swapchain of %u images (%d)", W.n, (int)r); win_drop(); return 0; }
    VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (uint32_t i = 0; i < W.n; i++) CK(vkCreateSemaphore(g_dev, &si, NULL, &W.rel[i]));
    for (int i = 0; i < WSLOT; i++) CK(vkCreateSemaphore(g_dev, &si, NULL, &W.acq[i]));
    W.fmt = f[pick].format; W.srgb = srgb; W.redo = 0; if (quarter) { turn_views(1); turn_pipe(W.fmt); } pace_new(); LOG("[vk] window: %ux%u, %u images of %ux%u, format %d, transform %#x of %#x, turned by %d", W.w, W.h, W.n, W.iw, W.ih, (int)W.fmt, (unsigned)sc.preTransform, (unsigned)c.currentTransform, W.turn); return 1;
}
static void win_layout(VkImageLayout from, VkImageLayout to, VkImage im) {
    VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, .oldLayout = from, .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = im, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkDependencyInfo di = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &b}; rp_end(); vkCmdPipelineBarrier2(C->cb, &di);
}
static int win_get(int srgb, uint32_t *ix_, unsigned *s_) {   // W.mu held: the window's next image and the slot of its semaphore; 0: none
    uint32_t ix = 0; VkResult r = VK_ERROR_OUT_OF_DATE_KHR; unsigned s = 0;
    if (W.lost || (W.native && !W.sf)) { static uint64_t n; if (W.lost || !(n++ % 60)) { RED_FEW(4, "the window's surface was lost: a new one"); W.lost = 0; win_surf(); } }   // some drivers lose it when the screen goes off or changes; Android gives no new window then
    if (W.sub && !(W.k % 8)) { VkSurfaceCapabilitiesKHR c; W.sub = 0; if (W.sf && !vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_pd, W.sf, &c) && c.currentTransform != W.tf) W.redo = 1; }   // the device was turned over: until then the system turns the old pictures rightly, at its price
    for (int go = 0; W.sf && go < 2; go++) {
        if ((!W.sc || W.redo || W.srgb != srgb) && !win_make(srgb)) break;
        s = W.k % WSLOT; HI(HI_GPU, wait_fence(W.f[s], UINT64_MAX)); HI(HI_SCREEN, r = vkAcquireNextImageKHR(g_dev, W.sc, 1000000000ull, W.acq[s], VK_NULL_HANDLE, &ix)); W.sub |= r == VK_SUBOPTIMAL_KHR && turn_env() < 0; if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) break;
        if (r != VK_ERROR_OUT_OF_DATE_KHR) { RED_FEW(4, "no image from the window (%d)", (int)r); if (r != VK_TIMEOUT && r != VK_NOT_READY) W.redo = 1; W.lost = r == VK_ERROR_SURFACE_LOST_KHR; break; }
        W.redo = 1;
    }
    if (!W.sc || (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)) return 0;
    W.k++; *ix_ = ix; *s_ = s; return 1;
}
typedef struct { VkImage h; VkImageView v; uint32_t w, h_; VkImageAspectFlags asp; } win_pic;
static void win_put(const win_pic *i, const int *crop, unsigned flags, uint32_t ix, unsigned s, int next, int half) {   // W.mu held, in a submission, which ends here: the picture (NULL: none) into the window's image ix, and to the screen
    VkResult r; int quarter = W.turn % 180 != 0; VkImageLayout last = quarter ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; if (quarter) { rp_end(); gather_flush(); barrier(); } win_layout(VK_IMAGE_LAYOUT_UNDEFINED, last, W.im[ix]); VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (i) {
        int64_t cx = 0, cy = 0, cw = i->w, ch = i->h_; if (crop && crop[2] > 0 && crop[3] > 0 && crop[0] >= 0 && crop[1] >= 0 && crop[0] + (int64_t)crop[2] <= cw && crop[1] + (int64_t)crop[3] <= ch) { cx = crop[0]; cy = crop[1]; cw = crop[2]; ch = crop[3]; }
        int64_t w = W.w, h = w * ch / cw; if (h > (int64_t)W.h) { h = W.h; w = h * cw / ch; } int64_t x = ((int64_t)W.w - w) / 2, y = ((int64_t)W.h - h) / 2; turn_box to = turn_rect(W.turn, (turn_box){(int32_t)x, (int32_t)y, (int32_t)w, (int32_t)h}, (int32_t)W.w, (int32_t)W.h);
        if (quarter) turn_draw(i->v, i->w, i->h_, (turn_box){(int32_t)cx, (int32_t)cy, (int32_t)cw, (int32_t)ch}, (flags & PRESENT_ORIGIN_LL) != 0, to, ix, s, W.iw, W.ih);
        else {
        if (w != (int64_t)W.w || h != (int64_t)W.h) { VkClearColorValue black = {.float32 = {0, 0, 0, 1}}; vkCmdClearColorImage(xfer(), W.im[ix], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all); }
        int32_t y0 = (int32_t)cy, y1 = (int32_t)(cy + ch); if (flags & PRESENT_ORIGIN_LL) { y0 = (int32_t)(i->h_ - cy); y1 = (int32_t)(i->h_ - cy - ch); }
        VkImageBlit b = {.srcSubresource = {i->asp, 0, 0, 1}, .srcOffsets = {{(int32_t)cx, y0, 0}, {(int32_t)(cx + cw), y1, 1}}, .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .dstOffsets = {{to.x, to.y, 0}, {to.x + to.w, to.y + to.h, 1}}}; if (W.turn == 180) { b.dstOffsets[0] = (VkOffset3D){to.x + to.w, to.y + to.h, 0}; b.dstOffsets[1] = (VkOffset3D){to.x, to.y, 1}; }
        vkCmdBlitImage(xfer(), i->h, VK_IMAGE_LAYOUT_GENERAL, W.im[ix], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, w == cw && h == ch ? VK_FILTER_NEAREST : VK_FILTER_LINEAR); }
    }
    uint8_t *p = NULL, *to = vk_window_peek;
    if (to) { VkBuffer sb; uint64_t off; p = stage_take((uint64_t)W.iw * W.ih * 4, &sb, &off); win_layout(last, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, W.im[ix]); last = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VkBufferImageCopy c = {.bufferOffset = off, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W.iw, W.ih, 1}}; vkCmdCopyImageToBuffer(xfer(), W.im[ix], last, sb, 1, &c); }
    win_layout(last, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, W.im[ix]); g_sub_wait = W.acq[s]; g_sub_signal = W.rel[ix]; uint64_t f = W.f[s] = mtl_sub_commit();
    if (to) { wait_fence(f, UINT64_MAX); for (uint32_t k = 0; k < W.w * W.h; k++) { uint32_t at[2]; vk_turn_at(W.turn, W.w, W.h, k % W.w, k / W.w, at); memcpy(to + 4 * k, p + 4 * ((size_t)at[1] * W.iw + at[0]), 4); if (W.fmt == VK_FORMAT_B8G8R8A8_UNORM || W.fmt == VK_FORMAT_B8G8R8A8_SRGB) { uint8_t v = to[4 * k]; to[4 * k] = to[4 * k + 2]; to[4 * k + 2] = v; } } vk_window_peek = NULL; W.redo = 1; }
    VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1, .pWaitSemaphores = &W.rel[ix], .swapchainCount = 1, .pSwapchains = &W.sc, .pImageIndices = &ix};
    VkPresentTimeGOOGLE pt; VkPresentTimesInfoGOOGLE ti = {VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE, NULL, 1, &pt}; if (g_can_pace) { pt = pace_time(next, half); pi.pNext = &ti; }
    sp_drain(); HI(HI_SCREEN, pthread_mutex_lock(&g_qmu); r = vkQueuePresentKHR(g_q, &pi); pthread_mutex_unlock(&g_qmu));
    { static int every = -1; static unsigned n; if (every < 0) { const char *e = getenv("DM_VK_TEST_LOST"); every = e ? atoi(e) : 0; } if (every > 0 && !(++n % (unsigned)every)) r = VK_ERROR_SURFACE_LOST_KHR; }   // test: every n-th present
    if (r == VK_ERROR_OUT_OF_DATE_KHR) W.redo = 1; else if (r < 0) { RED_FEW(4, "a present to the window failed (%d)", (int)r); W.redo = 1; W.lost = r == VK_ERROR_SURFACE_LOST_KHR; } else W.sub |= r == VK_SUBOPTIMAL_KHR && turn_env() < 0;
}
static void win_present(const tex_t *t, const int crop[4], unsigned flags) {
    if (!atomic_load(&g_has_window)) return;
    pthread_mutex_lock(&W.mu); VkFormat tf = fmt_vk(t->d.format).f; int srgb = tf == VK_FORMAT_R8G8B8A8_SRGB || tf == VK_FORMAT_B8G8R8A8_SRGB, fg = fg_on() > 0 && !G.bad && fg_fmt(tf) == VK_FORMAT_R8G8B8A8_UNORM; uint32_t ix; unsigned s;
    if (!win_get(srgb && !fg, &ix, &s)) { fg_break(); pthread_mutex_unlock(&W.mu); return; }   // the pictures kept for fgen.inc have the bytes as they are, so the window is a plain one for them
    mtl_sub_begin(); img *i = img_of(t, 0); if (i) i->ur_used = 1; const fgi *now = NULL; int got = fg && i ? fg_take(i->h, i->w, i->h_, i->f, crop, &now) : 0;
    if (!got) { win_pic p = {i ? i->h : VK_NULL_HANDLE, i && W.turn % 180 ? img_view_of(i, (view_key){.f = i->f, .type = VK_IMAGE_VIEW_TYPE_2D, .nlevels = 1, .nlayers = 1}) : VK_NULL_HANDLE, i ? i->w : 0, i ? i->h_ : 0, i ? i->asp : 0}; win_put(i && (p.v || W.turn % 180 == 0) ? &p : NULL, crop, flags, ix, s, 1, 0); }
    else { win_pic p = {G.gen.h, G.gen.v, G.w, G.h, VK_IMAGE_ASPECT_COLOR_BIT}; int go = 1; if (got == 2) { win_put(&p, NULL, flags, ix, s, 1, 0); if ((go = win_get(0, &ix, &s))) mtl_sub_begin(); } if (vk_window_peek2) { vk_window_peek = vk_window_peek2; vk_window_peek2 = NULL; } if (go) { p.h = now->h; p.v = now->v; win_put(&p, NULL, flags, ix, s, got != 2, 1); } }
    pthread_mutex_unlock(&W.mu);
}
