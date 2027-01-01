// The finished picture turned as the panel is mounted (2026-12-25), part of nvn_vk.c. The Thor's panel stands on its side (the log's "transform 0x1 of 0x2"), a phone's mostly too. A window that is handed an upright picture
// there leaves the turning to the system, and the display hardware turns by a half at most: for a quarter Android draws the whole screen once more on the GPU, each frame, beside the game. A picture that is already turned
// goes to the screen as it is. A blit cannot turn by a quarter, so for that the copy into the window is a draw, in place of the blit and not in addition to it. DM_VK_TURN=0: upright as before; 90, 180, 270: as if the panel
// stood so (the self-test: a PC's window has no turn of its own, and what the test reads back is turned upright again)
#include "turn_spv.h"
typedef struct { int32_t x, y, w, h; } turn_box;
static struct { VkDescriptorSetLayout sl; VkPipelineLayout pl; VkPipeline p[2]; VkFormat f[2]; VkDescriptorPool dp; VkDescriptorSet s[WSLOT]; VkSampler sm[2]; VkImageView v[WIMG]; } TN;   // p by format: the window is plain or sRGB
static int turn_env(void) { static int d = -2; if (d == -2) { const char *e = getenv("DM_VK_TURN"); d = e && *e ? atoi(e) : -1; } return d; }
static int turn_of(VkSurfaceTransformFlagBitsKHR t) { return t == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ? 90 : t == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ? 180 : t == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR ? 270 : 0; }
// Where a box of the upright window (w x h) lies in the image that is turned clockwise by deg
static turn_box turn_rect(int deg, turn_box b, int32_t w, int32_t h) {
    return deg == 90 ? (turn_box){h - b.y - b.h, b.x, b.h, b.w} : deg == 180 ? (turn_box){w - b.x - b.w, h - b.y - b.h, b.w, b.h} : deg == 270 ? (turn_box){b.y, w - b.x - b.w, b.h, b.w} : b;
}
// Where a pixel (u, v) of the upright picture (w x h) is in the image turned clockwise by deg: for the self-test, which reads the image back upright with it
void vk_turn_at(int deg, uint32_t w, uint32_t h, uint32_t u, uint32_t v, uint32_t at[2]) { at[0] = deg == 90 ? h - 1 - v : deg == 180 ? w - 1 - u : deg == 270 ? v : u; at[1] = deg == 90 ? u : deg == 180 ? h - 1 - v : deg == 270 ? w - 1 - u : v; }
static void turn_views(int make) {   // of the window's images, for the draw
    for (int i = 0; i < WIMG; i++) if (TN.v[i]) { vkDestroyImageView(g_dev, TN.v[i], NULL); TN.v[i] = VK_NULL_HANDLE; }
    for (uint32_t i = 0; make && i < W.n; i++) { VkImageViewCreateInfo vc = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = W.im[i], .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = W.fmt, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}}; CK(vkCreateImageView(g_dev, &vc, NULL, &TN.v[i])); }
}
static VkPipeline turn_pipe(VkFormat f) {
    for (int k = 0; k < 2; k++) if (TN.p[k] && TN.f[k] == f) return TN.p[k];
    if (!TN.pl) {
        VkDescriptorSetLayoutBinding b = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL}; VkDescriptorSetLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &b}; CK(vkCreateDescriptorSetLayout(g_dev, &lc, NULL, &TN.sl));
        VkPushConstantRange pr = {VK_SHADER_STAGE_VERTEX_BIT, 0, 24}; VkPipelineLayoutCreateInfo pc = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &TN.sl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr}; CK(vkCreatePipelineLayout(g_dev, &pc, NULL, &TN.pl));
        VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, WSLOT}; VkDescriptorPoolCreateInfo dc = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = WSLOT, .poolSizeCount = 1, .pPoolSizes = &ps}; CK(vkCreateDescriptorPool(g_dev, &dc, NULL, &TN.dp));
        VkDescriptorSetLayout sl[WSLOT]; for (int i = 0; i < WSLOT; i++) sl[i] = TN.sl; VkDescriptorSetAllocateInfo da = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = TN.dp, .descriptorSetCount = WSLOT, .pSetLayouts = sl}; CK(vkAllocateDescriptorSets(g_dev, &da, TN.s));
        for (int i = 0; i < 2; i++) { VkFilter fl = i ? VK_FILTER_LINEAR : VK_FILTER_NEAREST; VkSamplerCreateInfo sc = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = fl, .minFilter = fl, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE}; CK(vkCreateSampler(g_dev, &sc, NULL, &TN.sm[i])); }
    }
    VkShaderModule m[2]; VkPipelineShaderStageCreateInfo st[2]; for (int i = 0; i < 2; i++) { VkShaderModuleCreateInfo mc = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = i ? sizeof TURN_FS : sizeof TURN_VS, .pCode = i ? TURN_FS : TURN_VS}; CK(vkCreateShaderModule(g_dev, &mc, NULL, &m[i]));
        st[i] = (VkPipelineShaderStageCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT, .module = m[i], .pName = "main"}; }
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO}; VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1};
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT}; VkPipelineColorBlendAttachmentState ba = {.colorWriteMask = 15}; VkPipelineColorBlendStateCreateInfo bs = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &ba};
    static const VkDynamicState d[] = {VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT, VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT}; VkPipelineDynamicStateCreateInfo dy = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = d};
    VkPipelineRenderingCreateInfo rc = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &f}; VkGraphicsPipelineCreateInfo gc = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &rc, .stageCount = 2, .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
        .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &bs, .pDynamicState = &dy, .layout = TN.pl};
    int k = TN.p[0] != VK_NULL_HANDLE; if (TN.p[k]) { mtl_finish(); vkDestroyPipeline(g_dev, TN.p[k], NULL); TN.p[k] = VK_NULL_HANDLE; }   // a third kind of window, from win_make: nothing is being recorded
    CK(vkCreateGraphicsPipelines(g_dev, g_pcache, 1, &gc, NULL, &TN.p[k])); TN.f[k] = f; for (int i = 0; i < 2; i++) vkDestroyShaderModule(g_dev, m[i], NULL); return TN.p[k];
}
// The box src of a picture (sw x sh; up: its rows from the bottom) into the box b of the window's image ix, which is in the layout to draw into; a quarter turn. s: the slot, whose last use is over
static void turn_draw(VkImageView from, uint32_t sw, uint32_t sh, turn_box src, int up, turn_box b, uint32_t ix, unsigned s, uint32_t iw, uint32_t ih) {
    VkDescriptorImageInfo ii = {TN.sm[src.w != b.h || src.h != b.w], from, VK_IMAGE_LAYOUT_GENERAL}; VkWriteDescriptorSet wr = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = TN.s[s], .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii}; vkUpdateDescriptorSets(g_dev, 1, &wr, 0, NULL);
    float u0 = (float)src.x / (float)sw, du = (float)src.w / (float)sw, v0 = (float)src.y / (float)sh, dv = (float)src.h / (float)sh; if (up) { v0 = 1 - v0; dv = -dv; }
    const float P[6] = {W.turn == 90 ? u0 : u0 + du, W.turn == 90 ? v0 + dv : v0, 0, W.turn == 90 ? -dv : dv, W.turn == 90 ? du : -du, 0};   // clockwise by a quarter: the picture's top is the image's right edge, its left edge the top
    int all = b.x <= 0 && b.y <= 0 && b.x + b.w >= (int32_t)iw && b.y + b.h >= (int32_t)ih; VkCommandBuffer cb = C->cb; VkRect2D area = {{0, 0}, {iw, ih}}, sc = {{b.x, b.y}, {(uint32_t)b.w, (uint32_t)b.h}}; VkViewport vp = {(float)b.x, (float)b.y, (float)b.w, (float)b.h, 0, 1};
    VkRenderingAttachmentInfo ca = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = TN.v[ix], .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .loadOp = all ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .clearValue.color.float32 = {0, 0, 0, 1}};
    VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = area, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ca}; g_time_aw = iw; g_time_ah = ih; time_open(0xc0b1000000000000ull | __LINE__, iw, ih, 1); vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, turn_pipe(W.fmt)); vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, TN.pl, 0, 1, &TN.s[s], 0, NULL); vkCmdPushConstants(cb, TN.pl, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof P, P);
    vkCmdSetViewportWithCount(cb, 1, &vp); vkCmdSetScissorWithCount(cb, 1, &sc); vkCmdDraw(cb, 3, 1, 0, 0); vkCmdEndRendering(cb); time_close(); C->bound = VK_NULL_HANDLE; dy_forget();
}
