// A picture halfway between two presents (DM_FRAMEGEN=1), 2026-12-25, after nvn_fg.inc of the Metal version, where it is this game's default ("cooler than real 60"). The game draws 30 pictures a second; each present is copied
// here, a picture between it and the one before is made on the GPU (fgen.comp) and shown first, the game's own half a frame later. The screen gets 60 even ones, the game's threads and most of the GPU do half the work of real 60.
// It costs half a frame more delay and a few milliseconds of the GPU a present, and where things pass each other quickly the made picture is a guess. A cut is not mixed (st.bad), a menu that stands still stays as it is.
// nvn_vk_win.inc shows the pictures. Only for 8-bit RGBA presents (this game's); else a line in the log, and the game's pictures alone
#include "fgen_spv.h"
enum { FG_L = 5, FG_N = 3, FG_SETS = 16 };
typedef struct { VkImage h; VkImageView v; imem m; uint32_t w, h_; } fgi;
static struct {
    int bad, top; uint32_t w, h, tile; fgi col[FG_N], gen, pyr[FG_N][FG_L], mv[FG_L], mvt, mvf, mvp[FG_N], conf, sel; VkBuffer st; VkDeviceMemory stm; VkDescriptorSetLayout sl; VkPipelineLayout pl; VkPipeline p[8]; VkDescriptorPool dp;
    VkDescriptorSet s[FG_N][FG_SETS]; VkSampler lin; VkQueryPool q; uint64_t n, made, qn[4], told_n; double ms, worst; } G;   // n: presents in a row that were kept here
static int fg_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_FRAMEGEN"); on = e ? atoi(e) : 0; if (on > 0) VLOG("a picture is made between each two of the game's (DM_FRAMEGEN)"); } return on; }
static VkFormat fg_fmt(VkFormat f) { return f == VK_FORMAT_R8G8B8A8_SRGB ? VK_FORMAT_R8G8B8A8_UNORM : f; }
static fgi fg_img(VkFormat f, uint32_t w, uint32_t h, VkImageUsageFlags u) {
    fgi i = {.w = w, .h_ = h}; VkImageCreateInfo ic = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = f, .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .usage = u | VK_IMAGE_USAGE_SAMPLED_BIT};
    CK(vkCreateImage(g_dev, &ic, NULL, &i.h)); i.m = imem_take(i.h); VkImageViewCreateInfo vc = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = i.h, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = f, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}}; CK(vkCreateImageView(g_dev, &vc, NULL, &i.v)); return i;
}
static void fg_barrier(VkImage im, VkPipelineStageFlags2 from, VkAccessFlags2 fa, VkPipelineStageFlags2 to, VkAccessFlags2 ta) {   // im: from no layout to the one all have
    VkMemoryBarrier2 mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = from, .srcAccessMask = fa, .dstStageMask = to, .dstAccessMask = ta};
    VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = im, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkDependencyInfo di = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = !im, .pMemoryBarriers = &mb, .imageMemoryBarrierCount = im != 0, .pImageMemoryBarriers = &b}; vkCmdPipelineBarrier2(C->cb, &di);
}
#define FG_CS() fg_barrier(0, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT)
static int fg_make(uint32_t w, uint32_t h) {   // everything for presents of this size; inside a submission. The size never changes in this game: a second one gives it up rather than hold two sets
    if (G.w == w && G.h == h) return 1;
    if (G.w || w < 320 || h < 180 || !g_feat.shaderStorageImageExtendedFormats) { G.bad = 1; RED_FEW(1, "no pictures between the game's: presents of %u x %u after %u x %u, storage formats %d", w, h, G.w, G.h, (int)g_feat.shaderStorageImageExtendedFormats); return 0; }
    uint64_t t0 = now_ns(); G.w = w; G.h = h; const VkImageUsageFlags so = VK_IMAGE_USAGE_STORAGE_BIT; uint32_t lw = (w + 3) / 4, lh = (h + 3) / 4, W[FG_L], H[FG_L]; const char *e = getenv("DM_FRAMEGEN_TILE"); G.tile = e && *e >= '2' && *e <= '8' ? (uint32_t)(*e - '0') : 4;
    for (int l = 0; l < FG_L; l++) { W[l] = lw; H[l] = lh; if (l && lw >= 12 && lh >= 8) G.top = l; for (int k = 0; k < FG_N; k++) G.pyr[k][l] = fg_img(VK_FORMAT_R16_SFLOAT, lw, lh, so); G.mv[l] = fg_img(VK_FORMAT_R16G16_SFLOAT, lw, lh, so); lw = (lw + 1) / 2; lh = (lh + 1) / 2; }
    for (int k = 0; k < FG_N; k++) G.col[k] = fg_img(VK_FORMAT_R8G8B8A8_UNORM, w, h, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    G.gen = fg_img(VK_FORMAT_R8G8B8A8_UNORM, w, h, so | VK_IMAGE_USAGE_TRANSFER_SRC_BIT); G.mvt = fg_img(VK_FORMAT_R16G16_SFLOAT, W[G.top], H[G.top], so); G.mvf = fg_img(VK_FORMAT_R16G16_SFLOAT, W[0], H[0], so); for (int k = 0; k < FG_N; k++) G.mvp[k] = fg_img(VK_FORMAT_R16G16_SFLOAT, W[0], H[0], so); G.conf = fg_img(VK_FORMAT_R16_SFLOAT, W[0], H[0], so);
    G.sel = fg_img(VK_FORMAT_R16G16B16A16_SFLOAT, (w + G.tile - 1) / G.tile, (h + G.tile - 1) / G.tile, so);
    VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 256, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT}; CK(vkCreateBuffer(g_dev, &bc, NULL, &G.st)); VkMemoryRequirements mr; vkGetBufferMemoryRequirements(g_dev, G.st, &mr);
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0)}; CK(vkAllocateMemory(g_dev, &ma, NULL, &G.stm)); CK(vkBindBufferMemory(g_dev, G.st, G.stm, 0));
    VkSamplerCreateInfo sc = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE}; CK(vkCreateSampler(g_dev, &sc, NULL, &G.lin));
    VkDescriptorSetLayoutBinding b[6]; for (uint32_t i = 0; i < 6; i++) b[i] = (VkDescriptorSetLayoutBinding){i, i < 4 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : i == 4 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 6, .pBindings = b}; CK(vkCreateDescriptorSetLayout(g_dev, &lc, NULL, &G.sl)); VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 24};
    VkPipelineLayoutCreateInfo pc = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &G.sl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr}; CK(vkCreatePipelineLayout(g_dev, &pc, NULL, &G.pl));
    for (int i = 0; i < 8; i++) { VkShaderModuleCreateInfo mc = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = FGEN[i].n, .pCode = FGEN[i].w}; VkShaderModule m; CK(vkCreateShaderModule(g_dev, &mc, NULL, &m));
        VkComputePipelineCreateInfo cc = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"}, .layout = G.pl}; CK(vkCreateComputePipelines(g_dev, g_pcache, 1, &cc, NULL, &G.p[i])); vkDestroyShaderModule(g_dev, m, NULL); }
    enum { SN = FG_N * FG_SETS }; VkDescriptorPoolSize ps[3] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * SN}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, SN}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, SN}}; VkDescriptorPoolCreateInfo dc = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = SN, .poolSizeCount = 3, .pPoolSizes = ps}; CK(vkCreateDescriptorPool(g_dev, &dc, NULL, &G.dp));
    VkDescriptorSetLayout sl[FG_SETS]; for (int i = 0; i < FG_SETS; i++) sl[i] = G.sl;
    for (int k = 0; k < FG_N; k++) { VkDescriptorSetAllocateInfo da = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = G.dp, .descriptorSetCount = FG_SETS, .pSetLayouts = sl}; CK(vkAllocateDescriptorSets(g_dev, &da, G.s[k]));
        const fgi *a = &G.col[(k + 2) % FG_N], *c = &G.col[k], *o = &G.col[(k + 1) % FG_N]; const fgi *r[FG_SETS][5] = {{c, c, c, c, &G.pyr[k][0]}, [10] = {&G.mv[G.top], &G.mv[G.top], &G.mv[G.top], &G.mv[G.top], &G.mvt}, [11] = {&G.mv[0], &G.mv[0], &G.mv[0], &G.mv[0], &G.mvf},
            [12] = {&G.pyr[k][0], &G.pyr[(k + 2) % FG_N][0], &G.mvf, &G.mvf, &G.conf}, [13] = {&G.mvf, &G.conf, &G.conf, &G.conf, &G.mvp[k]}, [14] = {a, c, &G.mvp[k], &G.mvp[(k + 2) % FG_N], &G.sel}, [15] = {a, c, &G.sel, o, &G.gen}};   // 0 brightness, 1-4 halved, 5-9 the search by level, 10 and 11 medians, 12 how good, 13 what stands still, 14 the tiles, 15 the picture
        for (int l = 1; l < FG_L; l++) for (int j = 0; j < 5; j++) r[l][j] = j < 4 ? &G.pyr[k][l - 1] : &G.pyr[k][l];
        for (int l = 0; l < FG_L; l++) { const fgi *up = l >= G.top - 1 ? &G.mvt : &G.mv[l + 1]; r[5 + l][0] = &G.pyr[k][l]; r[5 + l][1] = &G.pyr[(k + 2) % FG_N][l]; r[5 + l][2] = r[5 + l][3] = up; r[5 + l][4] = &G.mv[l]; }
        for (int s = 0; s < FG_SETS; s++) { VkDescriptorImageInfo ii[5]; VkDescriptorBufferInfo bi = {G.st, 0, 256}; VkWriteDescriptorSet wr[6]; for (uint32_t j = 0; j < 6; j++) { if (j < 5) ii[j] = (VkDescriptorImageInfo){j < 4 ? G.lin : VK_NULL_HANDLE, r[s][j]->v, VK_IMAGE_LAYOUT_GENERAL};
                wr[j] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = G.s[k][s], .dstBinding = j, .descriptorCount = 1, .descriptorType = b[j].descriptorType, .pImageInfo = j < 5 ? &ii[j] : NULL, .pBufferInfo = j == 5 ? &bi : NULL}; } vkUpdateDescriptorSets(g_dev, 6, wr, 0, NULL); } }
    fgi *all[] = {&G.gen, &G.mvt, &G.mvf, &G.mvp[0], &G.mvp[1], &G.mvp[2], &G.conf, &G.sel}; rp_end(); for (int i = 0; i < 8; i++) fg_barrier(all[i]->h, 0, 0, 0, 0);
    for (int l = 0; l < FG_L; l++) { fg_barrier(G.mv[l].h, 0, 0, 0, 0); for (int k = 0; k < FG_N; k++) fg_barrier(G.pyr[k][l].h, 0, 0, 0, 0); } for (int k = 0; k < FG_N; k++) fg_barrier(G.col[k].h, 0, 0, 0, 0);
    if (g_ts_bits) { VkQueryPoolCreateInfo q = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 8}; CK(vkCreateQueryPool(g_dev, &q, NULL, &G.q)); }
    LOG("[vk] pictures between the game's: %ux%u, motion %ux%u in %d steps, tiles of %u, ready in %.0f ms", w, h, W[0], H[0], G.top + 1, G.tile, (double)(now_ns() - t0) / 1e6); return 1;
}
static void fg_step(int k, int set, int p, const fgi *to, int R, int coarse, int sub, float lambda, float zbias) {
    struct { int32_t R, coarse, sub, pad; float lambda, zbias; } pc = {R, coarse, sub, 0, lambda, zbias}; vkCmdBindPipeline(C->cb, VK_PIPELINE_BIND_POINT_COMPUTE, G.p[p]); vkCmdBindDescriptorSets(C->cb, VK_PIPELINE_BIND_POINT_COMPUTE, G.pl, 0, 1, &G.s[k][set], 0, NULL);
    vkCmdPushConstants(C->cb, G.pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, &pc); vkCmdDispatch(C->cb, (to->w + 7) / 8, (to->h_ + 7) / 8, 1); FG_CS();
}
static void fg_times(void) {   // what the steps took, of two presents ago and more
    for (int i = 0; G.q && i < 4; i++) if (G.qn[i] && G.qn[i] + 2 <= G.made) { uint64_t t[2]; if (vkGetQueryPoolResults(g_dev, G.q, (uint32_t)i * 2, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT)) continue; G.qn[i] = 0; double ms = (double)(t[1] - t[0]) * (double)g_props.limits.timestampPeriod / 1e6; G.ms += ms; if (ms > G.worst) G.worst = ms; G.told_n++; }
}
// In a submission: keeps the picture of this present; 2 when there is one between it and the last (G.gen), 1 when not, 0: not this kind of picture. *now: where it lies
static int fg_take(VkImage from, uint32_t fw, uint32_t fh, VkFormat f, const int crop[4], const fgi **now) {
    if (G.bad) return 0;
    if (fg_fmt(f) != VK_FORMAT_R8G8B8A8_UNORM) { G.bad = 1; RED_FEW(1, "no pictures between the game's: its presents have format %d", (int)f); return 0; }
    int32_t x = 0, y = 0; uint32_t w = fw, h = fh; if (crop && crop[2] > 0 && crop[3] > 0 && crop[0] >= 0 && crop[1] >= 0 && (uint32_t)(crop[0] + crop[2]) <= fw && (uint32_t)(crop[1] + crop[3]) <= fh) { x = crop[0]; y = crop[1]; w = (uint32_t)crop[2]; h = (uint32_t)crop[3]; }
    if (!fg_make(w, h)) return 0;
    int k = (int)(G.n % FG_N); VkImageCopy c = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .srcOffset = {x, y, 0}, .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .extent = {w, h, 1}}; vkCmdCopyImage(xfer(), from, VK_IMAGE_LAYOUT_GENERAL, G.col[k].h, VK_IMAGE_LAYOUT_GENERAL, 1, &c); *now = &G.col[k];
    int go = G.n > 0; uint32_t q = (uint32_t)(G.made % 4); fg_times(); int timed = go && G.q && !G.qn[q];
    if (go) vkCmdFillBuffer(C->cb, G.st, 0, 32, 0);
    fg_barrier(0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_TRANSFER_READ_BIT);
    if (timed) { vkCmdResetQueryPool(C->cb, G.q, q * 2, 2); vkCmdWriteTimestamp2(C->cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, G.q, q * 2); }
    fg_step(k, 0, 0, &G.pyr[k][0], 0, 0, 0, 0, 0); for (int l = 1; l <= G.top; l++) fg_step(k, l, 1, &G.pyr[k][l], 0, 0, 0, 0, 0);
    if (go) {
        int rt = (int)G.pyr[k][G.top].w / 4; rt = rt < 2 ? 2 : rt > 4 ? 4 : rt;
        for (int l = G.top; l >= 0; l--) { fg_step(k, 5 + l, 2, &G.mv[l], l == G.top ? rt : 1, l != G.top, l == 0, 0.02f, l == G.top ? 0.025f : 0.005f); if (l == G.top) fg_step(k, 10, 3, &G.mvt, 0, 0, 0, 0, 0); }
        fg_step(k, 11, 3, &G.mvf, 0, 0, 0, 0, 0); fg_step(k, 12, 4, &G.conf, 0, 0, 0, 0, 0); fg_step(k, 13, 5, &G.mvp[k], 0, 0, 0, 0, 0); fg_step(k, 14, 6, &G.sel, (int)G.mvf.w, (int)G.mvf.h_, G.n > 1, 0, 0); fg_step(k, 15, 7, &G.gen, 0, 0, 0, 0, 0); G.made++;
        if (timed) { vkCmdWriteTimestamp2(C->cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, G.q, q * 2 + 1); G.qn[q] = G.made; }
    }
    C->bound = VK_NULL_HANDLE; dy_forget(); g_wrote = 2; G.n++;
    if (go && !(G.made % 600)) { LOG("[vk] pictures between the game's: %llu made, %.2f ms of the GPU each, %.2f at most", (unsigned long long)G.made, G.told_n ? G.ms / (double)G.told_n : 0.0, G.worst); G.ms = G.worst = 0; G.told_n = 0; }
    return 1 + go;
}
static void fg_break(void) { G.n = 0; }   // the next present has nothing to do with the last one kept
// For fgtest.py: three pictures in a row -> the one between the second and the third, and what it took
double vk_fg_try(const uint8_t *const pic[3], uint32_t w, uint32_t h, uint8_t *out) {
    static VkImage src; double ms = 0; fg_break(); mtl_init(); int again = 6;
    VkBuffer sb; uint64_t so; int32_t *sp = NULL; for (int r = 0; r < again; r++) for (int i = 0; i < 3; i++) { mtl_sub_begin(); if (!src) { fgi s = fg_img(VK_FORMAT_R8G8B8A8_UNORM, w, h, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT); src = s.h; fg_barrier(src, 0, 0, 0, 0); }
        VkBuffer b; uint64_t off; memcpy(stage_take((uint64_t)w * h * 4, &b, &off), pic[i], (size_t)w * h * 4); VkBufferImageCopy c = {.bufferOffset = off, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {w, h, 1}}; vkCmdCopyBufferToImage(xfer(), b, src, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        const fgi *now; if (!i) fg_break(); int got = fg_take(src, w, h, VK_FORMAT_R8G8B8A8_UNORM, NULL, &now); uint8_t *p = NULL; if (i == 2 && r == again - 1 && got == 2) { p = stage_take((uint64_t)w * h * 4, &b, &off); c.bufferOffset = off; vkCmdCopyImageToBuffer(xfer(), G.gen.h, VK_IMAGE_LAYOUT_GENERAL, b, 1, &c); sp = (int32_t *)stage_take(32, &sb, &so); VkBufferCopy bc = {0, so, 32}; vkCmdCopyBuffer(xfer(), G.st, sb, 1, &bc); }
        wait_fence(mtl_sub_commit(), UINT64_MAX); if (p) { memcpy(out, p, (size_t)w * h * 4); LOG("[vk test] matches that are none: %.2f of those with detail, what is left %.4f, mean motion %.1f %.1f", (double)sp[2] / (sp[3] ? sp[3] : 1), (double)sp[4] / 4096 / (G.mvf.w * G.mvf.h_), sp[0] / 16.0 / (G.mvf.w * G.mvf.h_), sp[1] / 16.0 / (G.mvf.w * G.mvf.h_)); } if (i == 2) { uint64_t t[2]; uint32_t q = (uint32_t)((G.made - 1) % 4); if (G.q && !vkGetQueryPoolResults(g_dev, G.q, q * 2, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT)) { double m = (double)(t[1] - t[0]) * (double)g_props.limits.timestampPeriod / 1e6; if (!r || m < ms) ms = m; } } G.qn[(G.made + 3) % 4] = 0; }
    return ms;
}
