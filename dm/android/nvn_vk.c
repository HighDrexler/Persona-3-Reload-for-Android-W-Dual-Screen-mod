// The Vulkan replay layer: the functions of nvn_mtl.h / nvn_obj.h that hle_nvn.c and its queue worker (nvn_queue.inc) call, on Vulkan 1.3. nvn_mtl.m is the reference for what each must do.
//
// Memory. An NVN memory pool is the game's own heap memory, and a GPU address is a CPU address. A pool becomes a block: exported Vulkan memory holding the same bytes, mapped over the same guest
// addresses (MAP_FIXED), with one VkBuffer over all of it, so nothing is copied between the game and the GPU. A block outlives its pool, since the game's bytes live in it: the next pool in the
// same range takes it up again. It goes when the host gives the guest range back (mtl_guest_released) or a pool reaching past it needs a larger one.
// Images have memory of their own. Their content comes from the guest storage (block-linear, deswizzled on the CPU) at the first use, and again after the CPU wrote the storage.
//
// Submissions. mtl_sub_begin .. mtl_sub_commit records one command buffer; its fence is a value of one timeline semaphore. A completion thread waits for each in order, runs what the game may see
// only after the GPU is done (events, counters), frees what the submission used, then publishes the fence. Everything from mtl_sub_begin to commit, and mtl_present, runs under hle_nvn.c's g_sub_mu.
//
// Shaders come translated, from the library DM_VK_SHADERS names (vk_shaders.py); DM_VK_CACHE names the file that keeps the driver's compiled pipelines. Draws and dispatches: nvn_vk_draw.inc.
//
// Not there yet: a window (a present counts, and DM_VK_SHOT writes it to a file), readback of GPU-written textures, sparse pools, occlusion counts, the alpha test, tessellation.
#include <stddef.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include "../host/hle.h"
#include "../gfx/nvn/nvn_mtl.h"
#include "../gfx/nvn/nvn_obj.h"
#include "../gfx/nvn/nvn_queue.h"
#include "../gfx/nvn/nvn_hmap.h"
#include "../gfx/nvn/nvn_timestamp.h"
#include "../gfx/nvn/nvn_dirty.h"
#include "../gfx/tex/nvn_deswizzle.h"
#include "../gfx/nvn/dmsh_abi.h"
#include "vk_shaders.h"
#include "perf.h"
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan_core.h>
#ifndef _WIN32
#undef mmap   // the compatibility layer's moves a mapping to 16 KB; these are exact
#endif

#define VLOG(...) LOG("[vk] " __VA_ARGS__)
#define RED_FEW(n, ...) do { static _Atomic int said_; if (atomic_fetch_add(&said_, 1) < (n)) LOG("[RED] [vk] " __VA_ARGS__); } while (0)
#define CK(x) do { VkResult r_ = (x); if (r_ < 0) die("[vk] %s = %d", #x, (int)r_); } while (0)

// ================= Device =================
#define VK_FUNCS(F) \
    F(vkGetDeviceQueue) F(vkAllocateMemory) F(vkFreeMemory) F(vkMapMemory) F(vkCreateBuffer) F(vkDestroyBuffer) F(vkGetBufferMemoryRequirements) F(vkBindBufferMemory) F(vkGetBufferDeviceAddress) \
    F(vkCreateImage) F(vkDestroyImage) F(vkGetImageMemoryRequirements) F(vkBindImageMemory) F(vkCreateImageView) F(vkDestroyImageView) F(vkDestroyBufferView) F(vkCreateSemaphore) F(vkWaitSemaphores) \
    F(vkCreateCommandPool) F(vkResetCommandPool) F(vkAllocateCommandBuffers) F(vkBeginCommandBuffer) F(vkEndCommandBuffer) F(vkQueueSubmit2) F(vkCmdPipelineBarrier2) F(vkCmdCopyBuffer) \
    F(vkCmdFillBuffer) F(vkCmdUpdateBuffer) F(vkCmdCopyBufferToImage) F(vkCmdCopyImageToBuffer) F(vkCmdCopyImage) F(vkCmdBlitImage) F(vkCmdResolveImage) F(vkCmdBeginRendering) \
    F(vkCmdEndRendering) F(vkCmdClearAttachments) F(vkCmdClearColorImage) F(vkCmdClearDepthStencilImage) \
    F(vkCreateShaderModule) F(vkDestroyShaderModule) F(vkDestroyPipeline) F(vkCreatePipelineCache) F(vkGetPipelineCacheData) F(vkCreatePipelineLayout) F(vkCmdPushConstants) F(vkCreateGraphicsPipelines) F(vkCreateComputePipelines) F(vkCreateSampler) \
    F(vkCreateBufferView) F(vkCreateDescriptorSetLayout) F(vkCreateDescriptorPool) F(vkResetDescriptorPool) F(vkAllocateDescriptorSets) F(vkUpdateDescriptorSets) F(vkCreateDescriptorUpdateTemplate) F(vkUpdateDescriptorSetWithTemplate) F(vkCmdBindPipeline) F(vkCmdBindDescriptorSets) \
    F(vkCmdBindVertexBuffers2) F(vkCmdBindIndexBuffer) F(vkCmdDraw) F(vkCmdDrawIndexed) F(vkCmdDrawIndirect) F(vkCmdDrawIndexedIndirect) F(vkCmdDrawIndirectCount) F(vkCmdDrawIndexedIndirectCount) F(vkCmdDispatch) \
    F(vkCmdDispatchIndirect) F(vkCmdSetViewportWithCount) F(vkCmdSetScissorWithCount) F(vkCmdSetCullMode) F(vkCmdSetFrontFace) F(vkCmdSetPrimitiveTopology) F(vkCmdSetPrimitiveRestartEnable) \
    F(vkCmdSetRasterizerDiscardEnable) F(vkCmdSetDepthTestEnable) F(vkCmdSetDepthWriteEnable) F(vkCmdSetDepthCompareOp) F(vkCmdSetStencilTestEnable) F(vkCmdSetStencilOp) F(vkCmdSetStencilCompareMask) \
    F(vkCmdSetStencilWriteMask) F(vkCmdSetStencilReference) F(vkCmdSetDepthBiasEnable) F(vkCmdSetDepthBias) F(vkCmdSetBlendConstants) F(vkCmdExecuteCommands) \
    F(vkCreateQueryPool) F(vkCmdResetQueryPool) F(vkResetQueryPool) F(vkCmdWriteTimestamp2) F(vkCmdBeginQuery) F(vkCmdEndQuery) F(vkGetQueryPoolResults) F(vkCreateFence) F(vkResetFences) F(vkWaitForFences) F(vkDestroySemaphore) F(vkQueueWaitIdle)
#define F(n) static PFN_##n n;
VK_FUNCS(F)
#undef F
#ifndef _WIN32
static PFN_vkGetMemoryFdKHR vkGetMemoryFdKHR;
#endif
static PFN_vkGetMemoryHostPointerPropertiesEXT p_host_ptr; static int g_pool_host;   // the GPU takes the game's own memory (VK_EXT_external_memory_host) and not the game the GPU's
#include "bcconv.h"
static int g_bcx;   // see fmt_vk
static VkPhysicalDevice g_pd; static VkDevice g_dev; static VkQueue g_q; static uint32_t g_qfam; static VkSemaphore g_tl; static pthread_mutex_t g_qmu = PTHREAD_MUTEX_INITIALIZER;   // g_qmu: one thread at a time on the queue
static VkPhysicalDeviceMemoryProperties g_mp; static VkPhysicalDeviceProperties g_props; static PFN_vkGetPhysicalDeviceFormatProperties g_fmtprops;
static VkPhysicalDeviceFeatures g_feat; static VkPhysicalDeviceVulkan12Features g_f12; static VkPhysicalDeviceVulkan12Properties g_props12; static uint32_t g_sg_ops; static uint32_t g_sg_min;
static int g_demote_dev;   // the device can demote to helper invocations (demote_patch)
enum { VK_SB_ALIGN = 64, POOL_SAMPLERS = 4096 };   // what the shader library was made for (vk_shaders.py SB_ALIGN); every 12-bit sampler ID
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER, g_sub_cv = PTHREAD_COND_INITIALIZER;
static _Atomic uint64_t g_fence, g_done;   // the newest submission, the newest completed one with its effects published
static size_t g_page;

static uint32_t mem_type(uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags like) {
    for (int pass = 0; pass < 2; pass++) for (uint32_t i = 0; i < g_mp.memoryTypeCount; i++) {
        VkMemoryPropertyFlags f = g_mp.memoryTypes[i].propertyFlags, w = want | (pass ? 0 : like);
        if ((bits >> i & 1) && (f & w) == w && !(f & VK_MEMORY_PROPERTY_PROTECTED_BIT)) return i;
    }
    die("[vk] no memory type for %#x / %#x", bits, want); return 0;
}
static void *completion_thread(void *); static void sp_init(void);
// For nvn_vk_win.inc
#define WIN_FUNCS(F) F(vkCreateSwapchainKHR) F(vkDestroySwapchainKHR) F(vkGetSwapchainImagesKHR) F(vkAcquireNextImageKHR) F(vkQueuePresentKHR)
#define SURF_FUNCS(F) F(vkDestroySurfaceKHR) F(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) F(vkGetPhysicalDeviceSurfaceFormatsKHR) F(vkGetPhysicalDeviceSurfaceSupportKHR)
#define F(n) static PFN_##n n;
WIN_FUNCS(F)
SURF_FUNCS(F)
#undef F
// vulkan_android.h's and vulkan_win32.h's create records, without the platform's own headers
static int g_load_none;   // VK_EXT_load_store_op_none is there: see RO_N
#ifdef _WIN32
#define SURFACE_EXT "VK_KHR_win32_surface"
#define SURFACE_FN "vkCreateWin32SurfaceKHR"
typedef struct { VkStructureType sType; const void *pNext; VkFlags flags; void *instance, *window; } surf_info;
enum { SURF_TYPE = 1000009000 };
#else
#define SURFACE_EXT "VK_KHR_android_surface"
#define SURFACE_FN "vkCreateAndroidSurfaceKHR"
typedef struct { VkStructureType sType; const void *pNext; VkFlags flags; void *window; } surf_info;
enum { SURF_TYPE = 1000008000 };
#endif
static VkInstance g_inst; static PFN_vkGetInstanceProcAddr g_gipa; static int g_can_window, g_can_pace;   // vk_start
static PFN_vkGetRefreshCycleDurationGOOGLE p_refresh; static PFN_vkGetPastPresentationTimingGOOGLE p_shown;
static unsigned pace_fps(void) { static int v = -1; if (v < 0) { const char *e = getenv("DM_VK_PACE"); v = e ? atoi(e) : 0; if (v < 0 || v > 240) v = 0; } return (unsigned)v; }   // pace.inc
static void vk_start(void) {
    g_page = 4096;
    // DM_VK_DRIVER=<folder>/<library>: a custom driver (Turnip and the like, an .adpkg's meta.json libraryName), loaded through libadrenotools (gpu/p3r_gpu.c). DM_VK_HOOKS names the folder
    // with libp3r_gpu.so, libhook_impl.so and libmain_hook.so (default: the driver's folder). Any failure leaves the system driver
    void *so = NULL; const char *drv = getenv("DM_VK_DRIVER");
    if (drv && *drv) {
        char dir[512], hooks[512], lib[600]; const char *sl = strrchr(drv, '/'); const char *hk = getenv("DM_VK_HOOKS");
        if (sl && (size_t)(sl - drv) + 2 < sizeof dir) {
            memcpy(dir, drv, (size_t)(sl - drv) + 1); dir[sl - drv + 1] = 0;
            snprintf(hooks, sizeof hooks, "%s%s", hk && *hk ? hk : dir, hk && *hk && hk[strlen(hk) - 1] != '/' ? "/" : ""); snprintf(lib, sizeof lib, "%slibp3r_gpu.so", hooks);
            void *g = dlopen(lib, RTLD_NOW | RTLD_LOCAL); void *(*open_vk)(const char *, const char *, const char *) = g ? (void *(*)(const char *, const char *, const char *))dlsym(g, "p3r_gpu_open_vulkan") : NULL;
            if (open_vk) so = open_vk(hooks, dir, sl + 1);
            if (so) VLOG("custom GPU driver %s (hooks in %s)", drv, hooks); else RED_FEW(1, "custom GPU driver %s did not load (%s): the system driver", drv, g ? "libadrenotools refused it" : dlerror());
        } else RED_FEW(1, "DM_VK_DRIVER=%s: a path to the driver's library is needed; the system driver", drv);
    }
    if (!so) so = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL); if (!so) die("[vk] no Vulkan driver: %s", dlerror());
    PFN_vkGetInstanceProcAddr gip = (PFN_vkGetInstanceProcAddr)dlsym(so, "vkGetInstanceProcAddr"); VkInstance in = NULL;
#define G(n) PFN_##n n = (PFN_##n)gip(in, #n); if (!n) die("[vk] %s is missing", #n)
    G(vkCreateInstance);
    VkApplicationInfo ai = {VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
    uint32_t nx = 0; PFN_vkEnumerateInstanceExtensionProperties vx = (PFN_vkEnumerateInstanceExtensionProperties)gip(NULL, "vkEnumerateInstanceExtensionProperties"); int sf = 0; if (vx) vx(NULL, &nx, NULL);
    VkExtensionProperties *xp = calloc(nx + 1, sizeof *xp); if (vx && xp) { vx(NULL, &nx, xp); for (uint32_t i = 0; i < nx; i++) sf += !strcmp(xp[i].extensionName, "VK_KHR_surface") || !strcmp(xp[i].extensionName, SURFACE_EXT); } free(xp);
    const char *ix[] = {"VK_KHR_surface", SURFACE_EXT};
    VkInstanceCreateInfo ci = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai, .enabledExtensionCount = sf == 2 ? 2 : 0, .ppEnabledExtensionNames = ix};
    CK(vkCreateInstance(&ci, NULL, &in)); g_inst = in; g_gipa = gip;
    G(vkEnumeratePhysicalDevices); G(vkCreateDevice); G(vkGetPhysicalDeviceMemoryProperties); G(vkGetPhysicalDeviceProperties); G(vkGetDeviceProcAddr); G(vkGetPhysicalDeviceQueueFamilyProperties);
    G(vkGetPhysicalDeviceFormatProperties); G(vkGetPhysicalDeviceFeatures2); G(vkGetPhysicalDeviceProperties2); g_fmtprops = vkGetPhysicalDeviceFormatProperties;
    uint32_t n = 1; vkEnumeratePhysicalDevices(in, &n, &g_pd); if (!n) die("[vk] no GPU");
    vkGetPhysicalDeviceMemoryProperties(g_pd, &g_mp); vkGetPhysicalDeviceProperties(g_pd, &g_props);
    if (g_props.apiVersion < VK_API_VERSION_1_3) die("[vk] Vulkan 1.3 is needed, the driver has %u.%u", VK_API_VERSION_MAJOR(g_props.apiVersion), VK_API_VERSION_MINOR(g_props.apiVersion));
    VkQueueFamilyProperties qf[8]; n = 8; vkGetPhysicalDeviceQueueFamilyProperties(g_pd, &n, qf); g_qfam = ~0u;
    for (uint32_t i = 0; i < n && g_qfam == ~0u; i++) if ((qf[i].queueFlags & 3) == 3) g_qfam = i;
    if (g_qfam == ~0u) die("[vk] no queue for graphics and compute");
    { extern uint32_t g_ts_bits; g_ts_bits = qf[g_qfam].timestampValidBits; }
    VkPhysicalDeviceVulkan13Features f13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features f12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &f13};
    VkPhysicalDeviceVulkan11Features f11 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &f12};
    VkPhysicalDeviceFeatures2 ft = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f11}; vkGetPhysicalDeviceFeatures2(g_pd, &ft);
    if (!f13.synchronization2 || !f13.dynamicRendering || !f12.timelineSemaphore || !f12.bufferDeviceAddress) die("[vk] the driver lacks synchronization2, dynamic rendering, timeline semaphores or buffer addresses");
    g_props12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES; VkPhysicalDeviceSubgroupProperties sop = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES}; VkPhysicalDeviceSubgroupSizeControlProperties sg = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES}; VkPhysicalDeviceTexelBufferAlignmentProperties ta = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXEL_BUFFER_ALIGNMENT_PROPERTIES}; sg.pNext = &ta; ta.pNext = &sop; g_props12.pNext = &sg; VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &g_props12}; vkGetPhysicalDeviceProperties2(g_pd, &p2); g_props12.pNext = NULL; VLOG("subgroups of %u to %u, required sizes for stages %#x, operations %#x in stages %#x", sg.minSubgroupSize, sg.maxSubgroupSize, sg.requiredSubgroupSizeStages, sop.supportedOperations, sop.supportedStages); g_sg_min = sg.minSubgroupSize; g_sg_ops = sop.supportedOperations; if (getenv("DM_VK_NOCLUSTER")) g_sg_ops &= ~(uint32_t)VK_SUBGROUP_FEATURE_CLUSTERED_BIT;
    VLOG("texel buffers: alignment %u, read %u%s, written %u%s, %u elements", (unsigned)g_props.limits.minTexelBufferOffsetAlignment, (unsigned)ta.uniformTexelBufferOffsetAlignmentBytes, ta.uniformTexelBufferOffsetSingleTexelAlignment ? " or a texel" : "", (unsigned)ta.storageTexelBufferOffsetAlignmentBytes, ta.storageTexelBufferOffsetSingleTexelAlignment ? " or a texel" : "", g_props.limits.maxTexelBufferElements);
    f12.bufferDeviceAddressCaptureReplay = 0; f12.bufferDeviceAddressMultiDevice = 0; f11.protectedMemory = 0;
    float pr = 1; VkDeviceQueueCreateInfo qc = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = g_qfam, .queueCount = 1, .pQueuePriorities = &pr};
#ifdef _WIN32
    const char *ex[6] = {"VK_EXT_external_memory_host"}; int host_ext = 1; g_pool_host = 1;
#else
    const char *ex[6]; int host_ext = 0;   // memory shared with the game: the GPU's, mapped where the game has its own, or where a driver gives none out the game's
    { G(vkEnumerateDeviceExtensionProperties); uint32_t m = 0, k = 0; int fd = 0; vkEnumerateDeviceExtensionProperties(g_pd, NULL, &m, NULL); VkExtensionProperties *dp = calloc(m + 1, sizeof *dp); if (dp) vkEnumerateDeviceExtensionProperties(g_pd, NULL, &m, dp);
        for (uint32_t i = 0; dp && i < m; i++) { fd |= !strcmp(dp[i].extensionName, "VK_KHR_external_memory_fd"); host_ext |= !strcmp(dp[i].extensionName, "VK_EXT_external_memory_host"); } free(dp);
        const char *e = getenv("DM_VK_POOL"); g_pool_host = host_ext && (!fd || (e && !strcmp(e, "host"))); if (!fd && !host_ext) die("[vk] the driver cannot share memory with the game (external_memory_fd, external_memory_host)");
        if (fd) ex[k++] = "VK_KHR_external_memory_fd"; if (host_ext) ex[k++] = "VK_EXT_external_memory_host"; for (; k < 2; k++) ex[k] = ex[0]; VLOG("memory shared with the game: %s%s", g_pool_host ? "the game's" : "the GPU's", fd && host_ext ? ", the other way is there too" : ""); }
#endif
    uint32_t nex = 1 + (host_ext && strcmp(ex[0], "VK_EXT_external_memory_host")); if (sf == 2) { G(vkEnumerateDeviceExtensionProperties); uint32_t m = 0; vkEnumerateDeviceExtensionProperties(g_pd, NULL, &m, NULL); VkExtensionProperties *dp = calloc(m + 1, sizeof *dp);
        if (dp) { vkEnumerateDeviceExtensionProperties(g_pd, NULL, &m, dp); for (uint32_t i = 0; i < m; i++) if (!strcmp(dp[i].extensionName, "VK_KHR_swapchain")) { ex[nex++] = "VK_KHR_swapchain"; g_can_window = 1; break; }
            for (uint32_t i = 0; i < m && g_can_window && pace_fps(); i++) if (!strcmp(dp[i].extensionName, "VK_GOOGLE_display_timing")) { ex[nex++] = "VK_GOOGLE_display_timing"; g_can_pace = 1; break; } free(dp); } }
    { G(vkEnumerateDeviceExtensionProperties); uint32_t m = 0; vkEnumerateDeviceExtensionProperties(g_pd, NULL, &m, NULL); VkExtensionProperties *dp = calloc(m + 1, sizeof *dp); const char *e = getenv("DM_VK_ZLOAD"); int no = e && *e == '0';   // see RO_N
        if (dp) { vkEnumerateDeviceExtensionProperties(g_pd, NULL, &m, dp); for (uint32_t i = 0; i < m && !no; i++) if (!strcmp(dp[i].extensionName, "VK_EXT_load_store_op_none")) { ex[nex++] = "VK_EXT_load_store_op_none"; g_load_none = 1; break; } free(dp); }
        VLOG("a depth that no draw of a pass tests is %s (DM_VK_ZLOAD)", g_load_none ? "not loaded" : no ? "loaded" : "loaded: the driver has no way to leave it out"); }
    VkDeviceCreateInfo dc = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &ft, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qc, .enabledExtensionCount = nex, .ppEnabledExtensionNames = ex};
    CK(vkCreateDevice(g_pd, &dc, NULL, &g_dev)); g_feat = ft.features;
    { const char *e = getenv("DM_VK_NOBC"); int no = e ? atoi(e) : 0; if (no || !g_feat.textureCompressionBC) { bcx_astc = g_feat.textureCompressionASTC_LDR && no != 2; g_bcx = 1; VLOG("this GPU reads no BC textures: they are converted to %s", bcx_astc ? "ASTC" : "plain colours, which takes four times the memory"); } } g_f12 = f12; g_demote_dev = f13.shaderDemoteToHelperInvocation;
#define F(n) n = (PFN_##n)vkGetDeviceProcAddr(g_dev, #n); if (!n) die("[vk] %s is missing", #n);
    VK_FUNCS(F)
#ifndef _WIN32
    if (!strcmp(ex[0], "VK_KHR_external_memory_fd")) { F(vkGetMemoryFdKHR) }
#endif
    if (host_ext) { p_host_ptr = (PFN_vkGetMemoryHostPointerPropertiesEXT)vkGetDeviceProcAddr(g_dev, "vkGetMemoryHostPointerPropertiesEXT"); if (!p_host_ptr && g_pool_host) die("[vk] vkGetMemoryHostPointerPropertiesEXT is missing"); }
    if (g_can_window) { WIN_FUNCS(F) }
    if (g_can_pace) { p_refresh = (PFN_vkGetRefreshCycleDurationGOOGLE)vkGetDeviceProcAddr(g_dev, "vkGetRefreshCycleDurationGOOGLE"); p_shown = (PFN_vkGetPastPresentationTimingGOOGLE)vkGetDeviceProcAddr(g_dev, "vkGetPastPresentationTimingGOOGLE"); if (!p_refresh || !p_shown) g_can_pace = 0; }
    if (pace_fps()) VLOG("frames are given their time on the screen, %u a second: %s (DM_VK_PACE)", pace_fps(), g_can_pace ? "yes" : "no, the driver cannot");
#undef F
#define F(n) n = (PFN_##n)gip(in, #n); if (!n) die("[vk] %s is missing", #n);
    if (g_can_window) { SURF_FUNCS(F) }
#undef F
#undef G
    vkGetDeviceQueue(g_dev, g_qfam, 0, &g_q); sp_init();
    VkSemaphoreTypeCreateInfo st = {VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE}; VkSemaphoreCreateInfo sc = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &st};
    CK(vkCreateSemaphore(g_dev, &sc, NULL, &g_tl));
    pthread_t t; if (pthread_create(&t, NULL, completion_thread, NULL)) die("[vk] completion thread"); pthread_detach(t);
    VLOG("%s, Vulkan %u.%u.%u, driver %#x", g_props.deviceName, VK_API_VERSION_MAJOR(g_props.apiVersion), VK_API_VERSION_MINOR(g_props.apiVersion), VK_API_VERSION_PATCH(g_props.apiVersion), g_props.driverVersion);
}
void mtl_init(void) { static pthread_once_t o = PTHREAD_ONCE_INIT; pthread_once(&o, vk_start); }
static int log_level(void) { static int v = -1; if (v < 0) { const char *e = getenv("DM_VK_LOG"); v = e ? atoi(e) : 0; } return v; }

// ================= What goes once the GPU is past it =================
typedef struct imem { struct chunk *c; VkDeviceMemory own; uint64_t off, size; } imem;
typedef struct dead { struct dead *next; uint64_t fence; VkBuffer buf; VkDeviceMemory mem; VkImage img; VkImageView view; VkBufferView bv; imem im; void *host[2]; } dead;
static dead *g_dead;   // under g_mu
static void imem_free(imem *m), mem_room(void);
// What a kept descriptor set may name and is on its way out (sets.inc): once it is destroyed the driver may give its handle to something else, and the sets with it have to be gone by then. Written under g_mu
enum { NGONE = 4096 }; static struct { _Atomic uint64_t h; _Atomic int view; } g_gone[NGONE]; static _Atomic uint64_t g_ngone;
static void gone_note(uint64_t h, int view) { uint64_t n = atomic_load_explicit(&g_ngone, memory_order_relaxed); atomic_store_explicit(&g_gone[n % NGONE].h, h, memory_order_relaxed); atomic_store_explicit(&g_gone[n % NGONE].view, view, memory_order_relaxed); atomic_store_explicit(&g_ngone, n + 1, memory_order_release); }
// After the submission being recorded, or the next one: either may still name it
static void bury(dead d) {
    dead *n = malloc(sizeof *n); if (!n) die("[vk] memory"); *n = d; pthread_mutex_lock(&g_mu); n->fence = atomic_load(&g_fence) + 1; n->next = g_dead; g_dead = n;
    if (d.view) gone_note((uint64_t)d.view, 1); if (d.buf) gone_note((uint64_t)d.buf, 0); if (d.bv) gone_note((uint64_t)d.bv, 0); pthread_mutex_unlock(&g_mu); }
static void dead_sweep(uint64_t done) {
    dead *go = NULL; pthread_mutex_lock(&g_mu);
    for (dead **p = &g_dead; *p;) { dead *d = *p; if (d->fence <= done) { *p = d->next; d->next = go; go = d; } else p = &d->next; }
    pthread_mutex_unlock(&g_mu);
    for (dead *n; go; go = n) { n = go->next;
        if (go->view) vkDestroyImageView(g_dev, go->view, NULL);
        if (go->bv) vkDestroyBufferView(g_dev, go->bv, NULL);
        if (go->img) vkDestroyImage(g_dev, go->img, NULL);
        if (go->buf) vkDestroyBuffer(g_dev, go->buf, NULL);
        if (go->mem) vkFreeMemory(g_dev, go->mem, NULL);
        if (go->im.size) imem_free(&go->im);
        free(go->host[0]); free(go->host[1]); free(go); }
}

// ================= Memory pools =================
// Memory from the driver. Refused: what the GPU is done with is given back first, and empty pieces, then it is asked again; a game that would end here goes on after a pause. No lock but g_pnew_mu held.
// DM_VK_TEST_OOM=<n> (test): every n-th is refused once
static VkResult mem_get(const VkMemoryAllocateInfo *ma, VkDeviceMemory *m) {
    static int every = -1; static _Atomic int count; if (every < 0) { const char *e = getenv("DM_VK_TEST_OOM"); every = e ? atoi(e) : 0; }
    VkResult r = every > 0 && atomic_fetch_add(&count, 1) % every == every - 1 ? VK_ERROR_OUT_OF_DEVICE_MEMORY : vkAllocateMemory(g_dev, ma, NULL, m);
    for (int i = 0; i < 4 && (r == VK_ERROR_OUT_OF_DEVICE_MEMORY || r == VK_ERROR_OUT_OF_HOST_MEMORY); i++) {
        RED_FEW(12, "%llu MB of memory refused (%d): making room, try %d", (unsigned long long)(ma->allocationSize >> 20), (int)r, i + 1); mem_room(); if (i) { struct timespec t = {0, 100000000 * i}; nanosleep(&t, NULL); } r = vkAllocateMemory(g_dev, ma, NULL, m); }
    return r;
}
typedef struct block { uintptr_t lo, hi; VkBuffer buf; VkDeviceMemory mem; VkDeviceAddress va; int live; uint64_t id; } block;   // id: never given twice, as a handle may be
typedef struct { const uint8_t *mem; uint64_t size; block *b; } pool_ent;
static pthread_mutex_t g_pmu = PTHREAD_MUTEX_INITIALIZER, g_pnew_mu = PTHREAD_MUTEX_INITIALIZER;   // the tables; one pool made at a time (taken first)
static block **g_blk; static int g_nblk, g_cblk;   // sorted by address, never overlapping
static pool_ent *g_pool; static int g_npool, g_cpool; static uint64_t g_blk_bytes, g_blk_made, g_blk_drops;

static _Atomic uint64_t g_blk_ver = 1;   // goes up, under g_pmu, with every change to the table or to a block's number of live pools
static void blk_changed(void) { atomic_fetch_add_explicit(&g_blk_ver, 1, memory_order_release); }
static int blk_after(uintptr_t a) { int lo = 0, hi = g_nblk; while (lo < hi) { int m = (lo + hi) / 2; if (g_blk[m]->hi > a) hi = m; else lo = m + 1; } return lo; }   // the first block ending past a
static block *blk_at(uintptr_t a) { int i = blk_after(a); return i < g_nblk && g_blk[i]->lo <= a ? g_blk[i] : NULL; }
static void blk_drop(int i) { g_blk_drops++; block *b = g_blk[i]; memmove(g_blk + i, g_blk + i + 1, (size_t)(--g_nblk - i) * sizeof *g_blk); g_blk_bytes -= b->hi - b->lo; bury((dead){.buf = b->buf, .mem = b->mem}); free(b); }
static block *blk_make(uintptr_t lo, uintptr_t hi) {
    block *b = calloc(1, sizeof *b); if (!b) die("[vk] memory"); uint64_t n = hi - lo; b->lo = lo; b->hi = hi;
#ifndef _WIN32
again:;
#endif
    VkExternalMemoryHandleTypeFlagBits POOL_HANDLE = g_pool_host ? VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT : VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
    VkExternalMemoryBufferCreateInfo eb = {VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO, .handleTypes = POOL_HANDLE};
    VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, &eb, .size = n, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT
        | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
        | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
    CK(vkCreateBuffer(g_dev, &bc, NULL, &b->buf)); VkMemoryRequirements mr; vkGetBufferMemoryRequirements(g_dev, b->buf, &mr);
    VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    if (g_pool_host) {   // on a PC always
    VkImportMemoryHostPointerInfoEXT hp = {VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT, &af, POOL_HANDLE, (void *)lo}; VkMemoryHostPointerPropertiesEXT pp = {VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
    CK(p_host_ptr(g_dev, POOL_HANDLE, (void *)lo, &pp));
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &hp, mr.size > n ? mr.size : n, mem_type(mr.memoryTypeBits & pp.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT)};
    CK(mem_get(&ma, &b->mem)); CK(vkBindBufferMemory(g_dev, b->buf, b->mem, 0));
    }
#ifndef _WIN32
    else {
    VkMemoryDedicatedAllocateInfo dd = {VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, &af, .buffer = b->buf};   // Adreno exports dedicated memory only
    VkExportMemoryAllocateInfo ea = {VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, &dd, .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT};
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &ea, mr.size,
        mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT)};
    CK(mem_get(&ma, &b->mem)); CK(vkBindBufferMemory(g_dev, b->buf, b->mem, 0));
    VkMemoryGetFdInfoKHR gf = {VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR, .memory = b->mem, .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT}; int fd = -1; VkResult got = vkGetMemoryFdKHR(g_dev, &gf, &fd);
    uint8_t *tmp = got < 0 ? MAP_FAILED : mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (tmp == MAP_FAILED && p_host_ptr) { RED_FEW(1, "the GPU's memory cannot be mapped (%d, errno %d): the game's is used", (int)got, errno); if (got >= 0) close(fd); vkDestroyBuffer(g_dev, b->buf, NULL); vkFreeMemory(g_dev, b->mem, NULL); g_pool_host = 1; goto again; } CK(got);
    if (tmp == MAP_FAILED) die("[vk] mapping %#llx bytes of pool memory: errno %d", (unsigned long long)n, errno);
    memcpy(tmp, (const void *)lo, n);   // what the game wrote before it made the pool
    if (mmap((void *)lo, n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0) != (void *)lo) die("[vk] mapping pool memory at %#lx: errno %d", (unsigned long)lo, errno);
    munmap(tmp, n); close(fd);
    }
#endif
    VkBufferDeviceAddressInfo bi = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b->buf}; b->va = vkGetBufferDeviceAddress(g_dev, &bi);
    return b;
}
static void pool_add(const void *mem, uint64_t size, uint32_t flags) {
    if (!mem || !size) return;
    mtl_init(); uintptr_t lo = (uintptr_t)mem & ~(g_page - 1), hi = ((uintptr_t)mem + size + g_page - 1) & ~(g_page - 1);
    pthread_mutex_lock(&g_pnew_mu); pthread_mutex_lock(&g_pmu);
    block *b = blk_at(lo);
    if (!b || b->hi < hi) {
        int live = 0; b = NULL;
        for (int again = 1; again;) { again = 0; for (int i = blk_after(lo); i < g_nblk && g_blk[i]->lo < hi; i++) if (g_blk[i]->live) { live += g_blk[i]->live;
            if (g_blk[i]->lo < lo) lo = g_blk[i]->lo, again = 1;
            if (g_blk[i]->hi > hi) hi = g_blk[i]->hi, again = 1;
            if (again) { live = 0; break; } } }
        pthread_mutex_unlock(&g_pmu);
        if (live) { RED_FEW(8, "pool %p+%#llx reaches past live pools: they move to one block %#lx..%#lx", mem, (unsigned long long)size, (unsigned long)lo, (unsigned long)hi); mtl_finish(); }
        uint64_t side_t = now_ns(); b = blk_make(lo, hi); b->live = live; dm_side(DM_SIDE_POOL, now_ns() - side_t, hi - lo);
        pthread_mutex_lock(&g_pmu);
        for (int i; (i = blk_after(lo)) < g_nblk && g_blk[i]->lo < hi;) { for (int k = 0; k < g_npool; k++) if (g_pool[k].b == g_blk[i]) g_pool[k].b = b; blk_drop(i); }
        if (g_nblk == g_cblk) { g_cblk = g_cblk ? 2 * g_cblk : 256; if (!(g_blk = realloc(g_blk, (size_t)g_cblk * sizeof *g_blk))) die("[vk] memory"); }
        int at = blk_after(lo); memmove(g_blk + at + 1, g_blk + at, (size_t)(g_nblk++ - at) * sizeof *g_blk); g_blk[at] = b; g_blk_bytes += hi - lo; b->id = ++g_blk_made;
    }
    b->live++; blk_changed();
    if (g_npool == g_cpool) { g_cpool = g_cpool ? 2 * g_cpool : 256; if (!(g_pool = realloc(g_pool, (size_t)g_cpool * sizeof *g_pool))) die("[vk] memory"); }
    g_pool[g_npool++] = (pool_ent){mem, size, b};
    if (log_level() || g_npool <= 4) VLOG("pool %p+%#llx flags %#x: %d pools in %d blocks, %llu MB", mem, (unsigned long long)size, flags, g_npool, g_nblk, (unsigned long long)(g_blk_bytes >> 20));
    pthread_mutex_unlock(&g_pmu); pthread_mutex_unlock(&g_pnew_mu);
}
void mtl_pool_add(const void *mem, uint64_t size) { pool_add(mem, size, 0); }
void mtl_pool_add_flags(const void *mem, uint64_t size, uint32_t flags) { pool_add(mem, size, flags); }
void mtl_pool_del(const void *mem) {
    pthread_mutex_lock(&g_pmu);
    for (int i = g_npool; i--;) if (g_pool[i].mem == mem) { g_pool[i].b->live--; blk_changed(); g_pool[i] = g_pool[--g_npool]; break; }
    pthread_mutex_unlock(&g_pmu);
}
void mtl_pool_replace(const void *const *del, int ndel, const void *const *add, const uint64_t *size, int nadd) {
    (void)size; RED_FEW(4, "a sparse pool's mapping changed (%d out, %d in): not supported yet", ndel, nadd); (void)add; for (int i = 0; i < ndel; i++) mtl_pool_del(del[i]);
}
// The host is about to take guest memory back (hle_svc.c guest_release): what is mapped there next is not this memory any more
void mtl_guest_released(uintptr_t lo, uintptr_t hi) {
    pthread_mutex_lock(&g_pmu);
    for (int i; (i = blk_after(lo)) < g_nblk && g_blk[i]->lo < hi;) {
        if (g_blk[i]->live) { RED_FEW(8, "guest memory %#lx..%#lx given back with %d live pools in it", (unsigned long)lo, (unsigned long)hi, g_blk[i]->live);
            for (int k = g_npool; k--;) if (g_pool[k].b == g_blk[i]) g_pool[k] = g_pool[--g_npool]; }
        blk_drop(i); blk_changed();
    }
    pthread_mutex_unlock(&g_pmu);
}
int mtl_pool_span(uint64_t a, uint64_t *lo, uint64_t *hi) { pthread_mutex_lock(&g_pmu); block *b = blk_at(a); int ok = b && b->live; if (ok) { *lo = b->lo; *hi = b->hi; } pthread_mutex_unlock(&g_pmu); return ok; }
int mtl_addr_known(uint64_t a, uint64_t len) { uint64_t lo, hi; return mtl_pool_span(a, &lo, &hi) && (len == MTL_LEN_UNKNOWN || len <= hi - a); }
// What the replay looks up again and again, without a lock (2026-12-23). A draw in Tartarus' hall asks ~20 times which block an address lies in and ~10 times what an ID is; each took a lock (a texture's handle is read as
// two words, so three of them) and searched 370 blocks. Here lies what a lookup gave last, by address or ID, with the number of the table's version it is from: as long as that has not moved, the answer is the same.
// All of this runs on the replay, under hle_nvn.c's g_sub_mu. DM_PERF 32: looked up each time, as before. DM_VK_LOOKCHECK=1 (test): both, and they must agree
typedef struct { uintptr_t lo, hi; uint64_t ver, id; VkBuffer buf; int live; } blk_memo; enum { NBMEMO = 512 }; static blk_memo g_bmemo[NBMEMO];
static int g_look_old, g_look_check; static uint64_t g_look_bad, g_look_n; static void look_begin(void);   // look_begin: every submission
static __attribute__((noinline)) const blk_memo *blk_look(uint64_t a, blk_memo *m) {
    pthread_mutex_lock(&g_pmu); block *b = blk_at(a); if (b) *m = (blk_memo){b->lo, b->hi, atomic_load_explicit(&g_blk_ver, memory_order_relaxed), b->id, b->buf, b->live}; pthread_mutex_unlock(&g_pmu); return b ? m : NULL;
}
static __attribute__((noinline)) void blk_check(uint64_t a, const blk_memo *m) {
    pthread_mutex_lock(&g_pmu); block *b = blk_at(a); if (m->ver == atomic_load(&g_blk_ver) && (!b || b->lo != m->lo || b->hi != m->hi || b->buf != m->buf || b->id != m->id || b->live != m->live) && g_look_bad++ < 8) LOG("[RED] [vk] the block of %#llx is remembered wrong", (unsigned long long)a); pthread_mutex_unlock(&g_pmu);
}
static inline __attribute__((always_inline)) const blk_memo *blk_seen(uint64_t a) {
    blk_memo *m = &g_bmemo[(a >> 16 ^ a >> 25) & (NBMEMO - 1)]; if (m->ver != atomic_load_explicit(&g_blk_ver, memory_order_acquire) || a - m->lo >= m->hi - m->lo || g_look_old) return blk_look(a, m);
    if (g_look_check) blk_check(a, m); return m;
}
// The buffer and offset of a GPU address; *left = the bytes from there to the block's end. 0 = in no pool
static int addr_find(uint64_t a, VkBuffer *buf, uint64_t *off, uint64_t *left) { const blk_memo *b = blk_seen(a); if (!b) return 0; *buf = b->buf; *off = a - b->lo; *left = b->hi - a; return 1; }
int mtl_addr(uint64_t a, uint64_t len, void **buf, uint64_t *off) {   // any thread
    pthread_mutex_lock(&g_pmu); block *b = blk_at(a); int ok = b && (len == MTL_LEN_UNKNOWN || len <= b->hi - a); if (b) { *off = a - b->lo; if (ok) *buf = (void *)b->buf; } pthread_mutex_unlock(&g_pmu); return ok; }

// ================= Submissions =================
typedef struct { int kind; volatile uint32_t *val; uint32_t mode, v; uint64_t addr, count; } post_op;   // 1 event, 2 counter record (mode 1: of the samples counted), 3 the samples of query v, 4 samples start at 0 again, 5 count samples more
typedef struct stage { struct stage *next; VkBuffer buf; VkDeviceMemory mem; uint8_t *p; uint64_t size, used; } stage;
enum { NSUB = 24, STAGE_MIN = 8 << 20, NQUERY = 2048 };
typedef struct { VkCommandPool pool; VkCommandBuffer cb, up; int upon; uint64_t fence, t_done, t_sub; post_op *ops; int nops, cops; stage *st; struct dpool *dp; VkPipeline bound; VkQueryPool qp; uint32_t nq, nqr; VkQueryPool tq; uint32_t nts; _Atomic int left; } sub;
// Counter reports carry the GPU's time where they stand in the command stream (NVNcounterData.timestamp): a timestamp query each (post_op v = its index + 1), read back with the submission's
// last one, and placed on the guest clock from the moment the completion thread sees the submission end. Unreal's dynamic resolution steers by the difference between a frame's first and
// last report. Before this every report of a submission had that end time. DM_VK_STAMPS=0: the old way. One that comes inside a render pass is written when the pass ends (a timestamp
// in the middle of a pass may change how a tiler runs it)
static int g_rp;   // a pass is open (defined with the passes)
enum { NSTAMP = 128 }; uint32_t g_ts_bits; static int g_stamps = -1; static uint32_t g_stamp_pend[NSTAMP]; static int g_nstamp_pend;
static int g_sub_work;   // draws and dispatches recorded into the open submission (split_early)
static VkSemaphore g_sub_wait, g_sub_signal;   // for the next commit: the window's
static _Atomic uint64_t g_busy_all, g_busy_ns, g_nsubs;   // without timers: from a submission (or the one before it ending) to its end, as the completion thread sees it
static sub g_sub[NSUB]; static sub *C; static VkCommandBuffer g_gsec[NSUB][8]; static int g_gsec_used;   // g_gsec: the gathered passes' command lists (gather_open)   // C: the one being recorded
static stage *g_stage_free; static int g_wrote;   // under g_mu; work recorded since the last barrier: 1 passes that wrote to their targets alone, 2 anything else
static struct { uint64_t subs, presents, draws, dispatches, clears, b2b, b2t, t2b, t2t, uploads, upload_bytes, images, skipped, drawn, rewritten, split, zeq, st_sent, st_kept, areas, vpcov, zfree, zbroken, chain, ahead, ahead_rp; } N; unsigned vk_chained(void) { return (unsigned)N.chain; } unsigned vk_depths_left(void) { return (unsigned)N.zfree; } unsigned vk_depths_broken(void) { return (unsigned)N.zbroken; } unsigned vk_areas(void) { return (unsigned)N.areas; } unsigned vk_covered_parts(void) { return (unsigned)N.vpcov; }   // for the self-test
static void dy_forget(void);   // nvn_vk_draw.inc: what the command list is known to have set
static uint64_t g_frame; static struct { _Atomic uint64_t tag, fence, t; } g_fr[256];
// DM_VK_CPUTIME=1: where the recording thread's time goes, by part, in ms a frame with every 300th present; and which binding kind made a draw's descriptor set new (2026-12-20: the thread
// took ~11.5 ms of CPU a frame for ~371 draws, ~31 us a draw, and made ~1.8 sets a draw; this says which part to cut). Off: one load and a test at each point
enum { CT_EXEC, CT_DRAW, CT_SETS, CT_UPD, CT_PIPE, CT_STATE, CT_PASS, CT_CMDS, CT_DISP, CT_SUBMIT, CT_STATEREC, CT_RT, CT_COPY, CT_UB, CT_N };
static const char *const CT_NAME[CT_N] = {"replay", "draws", "descriptors", "set writes", "pipelines", "dynamic state", "passes", "draw commands", "dispatches", "submissions", "state commands", "target changes", "copies and clears", "uniform updates"};
static uint64_t g_ct[CT_N], g_set_new_sh, g_set_why[32], g_set_nb; static int g_ct_on = -1;
// The same for every single frame, always on, for the "[longframe]" lines: what the recording thread waited for or did beside recording. ns since the start; the recording thread's alone (the pipelines' are in PA)
enum { HI_GPU, HI_SCREEN, HI_TEX, HI_MEM, HI_SUBMIT, HI_N }; static uint64_t g_hi[HI_N]; static uint32_t g_hi_mem; static uint64_t hi_ns(void);
#define HI(k, what) do { uint64_t h_ = hi_ns(); what; g_hi[k] += hi_ns() - h_; } while (0)
static uint64_t ct0(void) { if (g_ct_on < 0) { const char *e = getenv("DM_VK_CPUTIME"); g_ct_on = e && *e == '1'; } return g_ct_on ? now_ns() : 0; }
static void ct1(int k, uint64_t t) { if (t) g_ct[k] += now_ns() - t; }

// DM_VK_TRACE=1: a time is written after every command of a submission; when one does not end, the log names the first command without one (kind: 1000 a draw, 1001 a dispatch, else the queue's command)
enum { NTRACE = 8192 }; typedef struct { uint32_t kind, n[3]; uint64_t sh[2], rec, ub[2]; } trace_op;   // rec: where the amounts of an indirect one lie
static struct { VkQueryPool qp; trace_op op[NTRACE]; uint32_t n; } *g_trace;   // by submission, NSUB
static uint64_t g_trace_rec, g_trace_ub[2]; static void trace_bufs(uint64_t ub, uint64_t ub0);   // nvn_vk_draw.inc
// DM_PERF's switches as this submission has them (perf.c). A query pool is reset by the CPU (16) or by a command: the pools of a submission are only touched once the GPU is done with it and its results are read
static uint64_t hi_ns(void) { return now_ns(); }
#include "split.inc"
static int g_perf; static void qreset(VkQueryPool q, uint32_t first, uint32_t n) { if (g_perf & DM_PERF_QRESET && g_f12.hostQueryReset) vkResetQueryPool(g_dev, q, first, n); else vkCmdResetQueryPool(C->cb, q, first, n); }
static void trace_start(void) {
    static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_TRACE"); on = e && atoi(e); if (on && !(g_trace = calloc(NSUB, sizeof *g_trace))) on = 0; } if (!on) return;
    int i = (int)(C - g_sub); if (!g_trace[i].qp) { VkQueryPoolCreateInfo q = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = NTRACE}; CK(vkCreateQueryPool(g_dev, &q, NULL, &g_trace[i].qp)); }
    qreset(g_trace[i].qp, 0, NTRACE); g_trace[i].n = 0;
}
static void trace(uint32_t kind, uint32_t x, uint32_t y, uint32_t z, uint64_t a, uint64_t b) {
    if (!g_trace) return;
    int i = (int)(C - g_sub); uint32_t k = g_trace[i].n; if (k == NTRACE) return;
    g_trace[i].op[k] = (trace_op){kind, {x, y, z}, {a, b}, g_trace_rec, {g_trace_ub[0], g_trace_ub[1]}}; g_trace_rec = g_trace_ub[0] = g_trace_ub[1] = 0; vkCmdWriteTimestamp2(C->cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, g_trace[i].qp, k); g_trace[i].n = k + 1;
}
static void trace_tell(int i) {
    if (!g_trace) return;
    uint32_t n = g_trace[i].n, told = 0, done = 0; LOG("[vk trace] %u commands", n);
    for (uint32_t k = 0; k < n; k++) { uint64_t r[2] = {0, 0}; vkGetQueryPoolResults(g_dev, g_trace[i].qp, k, 1, 16, r, 16, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT); if (r[1]) { done++; continue; }
        if (!told) for (uint32_t j = k < 6 ? 0 : k - 6; j < k; j++) { const trace_op *o = &g_trace[i].op[j]; LOG("[vk trace] %u ended: %u (%u %u %u) %016llx %016llx", j, o->kind, o->n[0], o->n[1], o->n[2], (unsigned long long)o->sh[0], (unsigned long long)o->sh[1]); }
        if (!told) { for (uint32_t j = 0; j < k; j++) { const trace_op *o = &g_trace[i].op[j]; if (o->kind == 1001 || o->kind == 11) LOG("[vk trace] before: %u kind %u (%u %u %u) %016llx", j, o->kind, o->n[0], o->n[1], o->n[2], (unsigned long long)o->sh[0]); if (o->kind == 1001 && j + 12 > k) trace_bufs(o->ub[0], o->ub[1]); }
            LOG("[vk trace] the one that did not end:"); trace_bufs(g_trace[i].op[k].ub[0], g_trace[i].op[k].ub[1]); }
        if (told++ < 12) { const trace_op *o = &g_trace[i].op[k]; LOG("[vk trace] %u NOT ended: %u (%u %u %u) %016llx %016llx", k, o->kind, o->n[0], o->n[1], o->n[2], (unsigned long long)o->sh[0], (unsigned long long)o->sh[1]); } }
    for (uint32_t k = 0; k < n; k++) { const trace_op *o = &g_trace[i].op[k]; if (!o->rec) continue; const uint32_t *w = (const uint32_t *)(uintptr_t)o->rec;   // the pools are the game's own memory: what the GPU read there, unless it changed since
        LOG("[vk trace] %u amounts at %#llx: %u %u %u %u %u  (%u %016llx %016llx)", k, (unsigned long long)o->rec, w[0], w[1], w[2], w[3], w[4], o->kind, (unsigned long long)o->sh[0], (unsigned long long)o->sh[1]); }
    LOG("[vk trace] %u ended, %u not", done, n - done);
}

// DM_VK_TIMES=<frames>: what the GPU spends its time on. Every render pass (named by its first draw's pixel shader) and dispatch is timed; after that many presented frames the log gets a table, the
// longest first: milliseconds a frame, how often a frame, draws a frame, size and number of colour targets. "between" is the time outside them: copies, and waiting for other submissions
enum { NTIME = 1024, NSUM = 2048 }; typedef struct { uint64_t sh; uint32_t w, h, n, aw, ah, pad; } time_key; typedef struct { time_key k; uint32_t draws; uint64_t tris; } time_op; typedef struct { time_key k; uint64_t ns, times, draws, gap, tris; } time_sum;
static struct { VkQueryPool qp; time_op op[NTIME]; uint32_t n; } *g_time; static int g_time_frames, g_time_open; static _Atomic uint32_t g_vp_n, g_vp_min, g_vp_max; static _Atomic uint64_t g_vp_sum;   // the main pass (6 targets): the width it is drawn at, which dynamic resolution moves inside targets of a fixed size
// The size the 3D picture is really drawn at, which dynamic resolution moves: one line every 600 presents in every log, as it says at once how much room the GPU had. A frame may hold more than one: the engine draws
// its scene captures (the figure in the pause menu, 1920 wide whatever the resolution) before the picture of the place, so the last one is the place's; behind the pause menu there is none (unseen.inc)
__attribute__((weak)) int dm_unseen(void) { return 0; }
static struct { uint32_t now, beside, n, lo, hi, sides, side_hi, none; uint64_t sum; } g_vw; static _Atomic uint32_t g_vw_last; unsigned dm_view_width(void) { return g_vw_last; }   // the last whole frame's: for hle_uecvar.c (DM_UE_LOD) and unseen.inc
static _Atomic uint32_t g_vw_side; unsigned dm_side_width(void) { return g_vw_side; }   // a scene capture of the last 30 frames, 0: none
static void view_frame(uint64_t present) {   // the replay, at a present
    static uint64_t left; if (dm_unseen()) left = present + 4;   // the frames on their way when it changed
    uint32_t w = g_vw.now, b = g_vw.beside; g_vw.now = g_vw.beside = 0; if (left && present <= left) { g_vw.none++; if (w > b) b = w; w = 0; }
    static uint64_t side; if (b) { side = present; g_vw_side = b; } else if (present - side > 30) g_vw_side = 0;
    if (w) { g_vw_last = w; g_vw.n++; g_vw.sum += w; if (!g_vw.lo || w < g_vw.lo) g_vw.lo = w; if (w > g_vw.hi) g_vw.hi = w; } if (b) { g_vw.sides++; if (b > g_vw.side_hi) g_vw.side_hi = b; }
    if (present % 600) return; char s[96] = "", t[96] = ""; if (g_vw.sides) snprintf(s, sizeof s, "; another beside it in %u, up to %u wide", g_vw.sides, g_vw.side_hi); if (g_vw.none) snprintf(t, sizeof t, "; behind a menu and left out in %u", g_vw.none);
    if (g_vw.n || g_vw.sides) LOG("[vk] the 3D picture was drawn %u wide on average (%u to %u) in %u of the last 600 frames%s%s", g_vw.n ? (unsigned)(g_vw.sum / g_vw.n) : 0, g_vw.lo, g_vw.hi, g_vw.n, s, t); memset(&g_vw, 0, sizeof g_vw);
}
static void time_view(uint32_t w) { if (w >= 200 && w != g_vw.now) { if (g_vw.now > g_vw.beside) g_vw.beside = g_vw.now; g_vw.now = w; } if (!g_time) return; g_vp_n++; g_vp_sum += w; if (!g_vp_min || w < g_vp_min) g_vp_min = w; if (w > g_vp_max) g_vp_max = w; }
static void time_start(void) {
    static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_TIMES"); on = g_time_frames = e ? atoi(e) : 0; if (on > 0 && !(g_time = calloc(NSUB, sizeof *g_time))) on = 0; } if (on <= 0) return;
    int i = (int)(C - g_sub); if (!g_time[i].qp) { VkQueryPoolCreateInfo q = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 2 * NTIME}; CK(vkCreateQueryPool(g_dev, &q, NULL, &g_time[i].qp)); }
    qreset(g_time[i].qp, 0, 2 * NTIME); g_time[i].n = 0; g_time_open = 0;
}
static uint32_t g_time_aw, g_time_ah;   // the render area of the pass about to open
static void time_open(uint64_t sh, uint32_t w, uint32_t h, uint32_t n) {
    if (!g_time || g_time[C - g_sub].n == NTIME) return;
    typeof(g_time[0]) *t = &g_time[C - g_sub]; t->op[t->n] = (time_op){{sh, w, h, n, g_time_aw, g_time_ah, 0}, 0}; g_time_aw = g_time_ah = 0; vkCmdWriteTimestamp2(C->cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, t->qp, 2 * t->n); g_time_open = 1;
}
static void time_draw(uint64_t sh, uint64_t tris) { if (!g_time_open) return; time_op *o = &g_time[C - g_sub].op[g_time[C - g_sub].n]; if (!o->draws++) o->k.sh = sh; o->tris += tris; }
static void time_close(void) { if (!g_time_open) return; typeof(g_time[0]) *t = &g_time[C - g_sub]; vkCmdWriteTimestamp2(C->cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, t->qp, 2 * t->n + 1); t->n++; g_time_open = 0; }
// Copies are timed too, each from its barrier to the next one: named c0b1000000000000 + the line that asked for it. "between" is then what is left: waiting for submissions, resets, reports
static int g_time_copy; static void time_copy_end(void) { if (g_time_copy) { g_time_copy = 0; time_close(); } }
static int time_cmp(const void *a, const void *b) { uint64_t x = ((const time_sum *)a)->ns, y = ((const time_sum *)b)->ns; return x < y ? 1 : x > y ? -1 : 0; }
static void time_read(int i, uint64_t frame) {   // the completion thread, the submission done
    static time_sum *s; static int ns; static uint64_t from, last, busy, between, subs, v[2 * NTIME]; if (!g_time) return;
    if (!s) { s = calloc(NSUM, sizeof *s); from = frame; if (!s) return; }
    uint32_t n = g_time[i].n; const double tick = (double)g_props.limits.timestampPeriod;
    if (n && !vkGetQueryPoolResults(g_dev, g_time[i].qp, 0, 2 * n, sizeof v, v, 8, VK_QUERY_RESULT_64_BIT)) for (uint32_t k = 0; k < n; k++) {
        uint64_t d = v[2 * k + 1] > v[2 * k] ? (uint64_t)((double)(v[2 * k + 1] - v[2 * k]) * tick) : 0, gap = last && v[2 * k] > last ? (uint64_t)((double)(v[2 * k] - last) * tick) : 0; last = v[2 * k + 1]; busy += d; between += gap; if (!k) subs += gap;
        const time_op *o = &g_time[i].op[k]; int j = 0; while (j < ns && memcmp(&s[j].k, &o->k, sizeof o->k)) j++;
        if (j == ns) { if (ns == NSUM) continue; memset(&s[ns], 0, sizeof *s); s[ns++].k = o->k; }
        s[j].ns += d; s[j].gap += gap; s[j].times++; s[j].draws += o->draws; s[j].tris += o->tris; }
    if (frame < from + (uint64_t)g_time_frames) return;
    double f = (double)(frame - from); qsort(s, (size_t)ns, sizeof *s, time_cmp); LOG("[vk times] frames %llu to %llu: %.2f ms a frame in passes and dispatches, %.2f between, %.2f of that between submissions", (unsigned long long)from, (unsigned long long)frame, (double)busy / 1e6 / f, (double)between / 1e6 / f, (double)subs / 1e6 / f);
    for (int j = 0; j < ns && j < 60; j++) LOG("[vk times] %7.3f ms, %6.3f before it, %6.1f x %7.1f draws  %016llx %5u x %-5u %s %u%s, area %u x %u, %.0f triangles", (double)s[j].ns / 1e6 / f, (double)s[j].gap / 1e6 / f, (double)s[j].times / f, (double)s[j].draws / f, (unsigned long long)s[j].k.sh, s[j].k.w, s[j].k.h, s[j].k.n >> 8 ? "groups x" : "targets", s[j].k.n >> 8 ? s[j].k.n >> 8 : s[j].k.n & 63, s[j].k.n & 64 ? " and depth" : "", s[j].k.aw, s[j].k.ah, (double)s[j].tris / f);
    uint32_t vn = g_vp_n; if (vn) LOG("[vk times] main pass drawn %.0f wide (%u to %u)", (double)g_vp_sum / vn, (unsigned)g_vp_min, (unsigned)g_vp_max); g_vp_n = g_vp_min = g_vp_max = 0; g_vp_sum = 0;
    ns = 0; busy = between = subs = 0; from = frame;
}
// DM_VK_PASSLOG=1: of every 500th frame, its passes and the line that ended each
static int g_plog = -1; static int plog(void) { if (g_plog < 0) { const char *e = getenv("DM_VK_PASSLOG"); g_plog = e ? atoi(e) > 1 ? 2 : 1 : 0; } return g_plog && (g_plog == 2 || N.presents % 500 == 250); }   // 2: every frame
static void rp_end_(int line); static VkCommandBuffer xfer_(int line);
#define rp_end() rp_end_(__LINE__)
#define xfer() xfer_(__LINE__)
static int ab_turn_off(void);
static void pads_turn(void), occ_start(void), dsets_begin(void), upd_note(uint64_t at, uint64_t n, const void *data);
// The first bytes of a texture that was made just now go into a command list of their own that runs before the submission's (C->up): nothing recorded so far can have used it. Up to 2026-12-23 they were
// copied where the first draw with the texture stood, which ended the pass that was open there: its targets were written to memory and read back for every new texture, and every level had a barrier for
// itself. A room or an enemy that comes with 20 to 50 textures cost as many passes. DM_VK_AHEAD=0: as before
static int ahead_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_AHEAD"); on = !(e && *e == '0'); VLOG("new textures: %s (DM_VK_AHEAD)", on ? "copied before the submission's passes" : "copied where they are first used"); } return on; }
static VkCommandBuffer up_cb(void) {
    if (!C->upon) { VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT}; CK(vkBeginCommandBuffer(C->up, &bi)); C->upon = 1; } return C->up;
}
static void up_end(void) {   // everything in it before everything in the submission
    VkMemoryBarrier2 mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_SHADER_READ_BIT};
    VkDependencyInfo di = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb}; vkCmdPipelineBarrier2(C->up, &di); CK(vkEndCommandBuffer(C->up));
}
void mtl_sub_begin(void) {
    mtl_init(); uint64_t f = atomic_load(&g_fence) + 1; C = &g_sub[f % NSUB]; g_perf = dm_perf(); look_begin(); sp_begin(g_perf & DM_PERF_SPLIT);
    if (C->fence > atomic_load(&g_done)) HI(HI_GPU, pthread_mutex_lock(&g_mu); while (C->fence > atomic_load(&g_done)) pthread_cond_wait(&g_cv, &g_mu); pthread_mutex_unlock(&g_mu));
    if (!C->pool) {
        VkCommandPoolCreateInfo pc = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, .queueFamilyIndex = g_qfam}; CK(vkCreateCommandPool(g_dev, &pc, NULL, &C->pool));
        VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = C->pool, .commandBufferCount = 2}; VkCommandBuffer two[2]; CK(vkAllocateCommandBuffers(g_dev, &ca, two)); C->cb = two[0]; C->up = two[1]; C->upon = 0;
    } else CK(vkResetCommandPool(g_dev, C->pool, 0));
    C->nops = 0; VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT}; CK(vkBeginCommandBuffer(C->cb, &bi));
    g_wrote = 2;   // the submission before it
    C->bound = VK_NULL_HANDLE; dy_forget(); dsets_begin(); occ_start(); trace_start(); time_start(); g_gsec_used = 0;
    if (g_stamps < 0) { const char *e = getenv("DM_VK_STAMPS"); g_stamps = g_ts_bits && !(e && !strcmp(e, "0")); VLOG("counter reports: %s", g_stamps ? "GPU timestamps where they stand" : g_ts_bits ? "the submission's end (DM_VK_STAMPS=0)" : "the submission's end (the queue has no timestamps)"); }
    C->nts = 0; g_nstamp_pend = 0; g_sub_work = 0;
    pads_turn();
    if (g_stamps) { if (!C->tq) { VkQueryPoolCreateInfo q = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = NSTAMP}; CK(vkCreateQueryPool(g_dev, &q, NULL, &C->tq)); } qreset(C->tq, 0, NSTAMP); }
}
static void stamp_flush(void) { for (int k = 0; k < g_nstamp_pend; k++) vkCmdWriteTimestamp2(C->cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, C->tq, g_stamp_pend[k]); g_nstamp_pend = 0; }
static uint32_t stamp_take(void) {   // a timestamp for a counter report: its index + 1, or 0 (none: the submission's end time)
    if (!g_stamps || C->nts >= NSTAMP - 1) return 0;   // the last one is the submission's end
    uint32_t k = C->nts++; if (g_rp) g_stamp_pend[g_nstamp_pend++] = k; else vkCmdWriteTimestamp2(C->cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, C->tq, k);
    return k + 1;
}
void mtl_sub_ready(uint64_t ns) { (void)ns; }
// Everything recorded so far before everything recorded from here on. All images stay in the GENERAL layout, so this is the only barrier there is
// After passes that wrote to their targets alone, the next one's vertices need not wait: a tiled GPU sorts them into tiles while it still draws the pass before. A vertex shader that reads a picture
// drawn since the last whole barrier (g_vis: the last pass before it) asks for one (draw). DM_VK_WIDE=1: every barrier is whole
static uint64_t g_pass_id, g_vis; static int g_rp_opening, g_whole;
unsigned vk_passes(void) { return (unsigned)g_pass_id; } uint64_t vk_test_tex_ns(void) { return g_hi[HI_TEX] + g_hi[HI_SUBMIT]; } void vk_test_presents(unsigned n) { N.presents += n; } unsigned vk_ahead_in_pass(void) { return (unsigned)N.ahead_rp; }   // for the self-test
static void barrier(void) {
    time_copy_end();
    if (!g_wrote && !g_whole) return;
    static int wide = -1; if (wide < 0) wide = getenv("DM_VK_WIDE") != NULL;
    int full = wide || g_whole || g_wrote & 2; g_wrote = g_whole = 0; if (full) g_vis = g_pass_id - (g_rp_opening ? 1 : 0);
    const VkPipelineStageFlags2 rt = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags2 rw = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, rr = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    VkMemoryBarrier2 mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_UNIFORM_READ_BIT | VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT | VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT};
    if (!full) { mb.srcStageMask = rt; mb.srcAccessMask = rw; mb.dstStageMask = rt | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT; mb.dstAccessMask = rw | rr | VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT; }
    VkDependencyInfo di = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb}; vkCmdPipelineBarrier2(C->cb, &di);
}
static void gather_flush(void);
static VkCommandBuffer xfer_(int line) { rp_end_(line); gather_flush(); barrier(); g_wrote = 2; if (g_time) { g_time_aw = g_time_ah = 0; time_open(0xc0b1000000000000ull | (uint64_t)line, 0, 0, 0); g_time_copy = g_time_open; } return C->cb; }   // for one transfer command
uint64_t mtl_sub_commit(void) {
    uint64_t ct = ct0(); time_copy_end(); rp_end(); gather_flush(); time_copy_end(); stamp_flush();
    if (C->nts) vkCmdWriteTimestamp2(C->cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, C->tq, C->nts);   // the end: what the others are placed from
    VkMemoryBarrier2 mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT, .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT | VK_ACCESS_2_HOST_WRITE_BIT};
    VkDependencyInfo di = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb}; vkCmdPipelineBarrier2(C->cb, &di);
    CK(vkEndCommandBuffer(C->cb)); if (C->upon) up_end();
    uint64_t f = atomic_load(&g_fence) + 1;
    s_submit su = {C->cb, C->upon ? C->up : VK_NULL_HANDLE, g_sub_wait, g_sub_signal, f, &C->t_sub, &C->left}; g_sub_wait = g_sub_signal = VK_NULL_HANDLE; C->upon = 0; HI(HI_SUBMIT, sp_submit(&su));
    unsigned k = g_frame % 256; if (atomic_load(&g_fr[k].tag) != g_frame + 1) { atomic_store(&g_fr[k].t, 0); atomic_store(&g_fr[k].tag, g_frame + 1); } atomic_store(&g_fr[k].fence, f);
    pthread_mutex_lock(&g_mu); C->fence = f; C = NULL; atomic_store(&g_fence, f); pthread_cond_broadcast(&g_sub_cv); pthread_mutex_unlock(&g_mu);
    N.subs++; ct1(CT_SUBMIT, ct); return f;
}
static void counter_publish(uint64_t addr, uint64_t counter, uint64_t ts) {
    if (addr & 7) { memcpy((void *)addr, &counter, 8); memcpy((void *)(addr + 8), &ts, 8); return; }
    _Atomic uint64_t *d = (_Atomic uint64_t *)addr; atomic_store_explicit(&d[0], counter, memory_order_relaxed); atomic_store_explicit(&d[1], ts, memory_order_release);
}
// Results of a submission that has ended. A driver that dropped a part of it (an Adreno after a fault) never writes them: waiting for them (VK_QUERY_RESULT_WAIT_BIT) held the game for good (2026-12-21)
static VkResult query_read(VkQueryPool q, uint32_t first, uint32_t n, uint64_t *out, uint64_t f) {
    VkResult r; for (int i = 0; (r = vkGetQueryPoolResults(g_dev, q, first, n, 8 * (size_t)n, out, 8, VK_QUERY_RESULT_64_BIT)) == VK_NOT_READY && i < 2000; i++) { struct timespec t = {0, 500000}; nanosleep(&t, NULL); }
    if (r == VK_NOT_READY) { RED_FEW(16, "submission %llu ended and left queries unwritten (%u from %u): a part of it was not drawn", (unsigned long long)f, n, first); static int once; if (once++ < 3) trace_tell((int)(f % NSUB)); }
    return r;
}
static void *completion_thread(void *arg) {
    (void)arg; pthread_setname_np("vk-done");
    for (uint64_t f = 1;; f++) {
        pthread_mutex_lock(&g_mu); while (atomic_load(&g_fence) < f) pthread_cond_wait(&g_sub_cv, &g_mu); pthread_mutex_unlock(&g_mu);
        VkSemaphoreWaitInfo wi = {VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, .semaphoreCount = 1, .pSemaphores = &g_tl, .pValues = &f}; VkResult r;
        while ((r = vkWaitSemaphores(g_dev, &wi, 5000000000ull)) == VK_TIMEOUT) { RED_FEW(8, "submission %llu has run for 5 s", (unsigned long long)f); static int once; if (!once++) trace_tell((int)(f % NSUB)); }
        if (r < 0) die("[vk] the GPU was lost in submission %llu (%d)", (unsigned long long)f, (int)r);
        { static uint64_t prev; uint64_t td = now_ns(), t0 = g_sub[f % NSUB].t_sub > prev ? g_sub[f % NSUB].t_sub : prev; if (td > t0) atomic_fetch_add(&g_busy_ns, td - t0), atomic_fetch_add(&g_busy_all, td - t0); atomic_fetch_add(&g_nsubs, 1); prev = td; }
        time_read((int)(f % NSUB), N.presents); sub *s = &g_sub[f % NSUB]; uint64_t ts = nvn_timestamp_from_ns(guest_ns());
        static uint64_t samples; static uint64_t sv[NSTAMP]; uint32_t nsv = 0;
        if (s->nts && !query_read(s->tq, 0, s->nts + 1, sv, f)) nsv = s->nts + 1;
        uint64_t gend = guest_ns(), mask = g_ts_bits >= 64 ? ~0ull : (1ull << g_ts_bits) - 1; const double tick = (double)g_props.limits.timestampPeriod;
        for (int i = 0; i < s->nops; i++) { const post_op *o = &s->ops[i]; uint64_t n = 0;
            if (o->kind == 2 && o->v && o->v < nsv) { uint64_t back = (uint64_t)((double)((sv[nsv - 1] - sv[o->v - 1]) & mask) * tick); counter_publish(o->addr, o->mode ? samples : o->count, nvn_timestamp_from_ns(back < gend ? gend - back : gend)); continue; }
            if (o->kind == 3) { VkResult q = query_read(s->qp, o->v, 1, &n, f); samples += q ? 1000 : n; }
            else if (o->kind == 4) samples = 0; else if (o->kind == 5) samples += o->count; else if (o->kind == 2) counter_publish(o->addr, o->mode ? samples : o->count, ts); }
        for (int i = 0; i < s->nops; i++) if (s->ops[i].kind == 1) nvn_event_publish_gpu(s->ops[i].val, s->ops[i].mode, s->ops[i].v, f);   // after every other write the game may look for then
        for (int i = 0; i < 256; i++) if (atomic_load(&g_fr[i].fence) == f) atomic_store(&g_fr[i].t, now_ns());
        pthread_mutex_lock(&g_mu);
        for (stage *t = s->st, *n; t; t = n) { n = t->next; t->used = 0; t->next = g_stage_free; g_stage_free = t; }
        s->st = NULL; atomic_store(&g_done, f); pthread_cond_broadcast(&g_cv); pthread_mutex_unlock(&g_mu);
        dead_sweep(f); nvn_queue_gpu_progress();
    }
    return NULL;
}
static void post(post_op o) { if (C->nops == C->cops) { C->cops = C->cops ? 2 * C->cops : 64; if (!(C->ops = realloc(C->ops, (size_t)C->cops * sizeof *C->ops))) die("[vk] memory"); } C->ops[C->nops++] = o; }
void mtl_sub_event(volatile uint32_t *val, uint32_t mode, uint32_t v) { post((post_op){1, val, mode, v}); }
// Occlusion queries: the samples of all draws count up until the game resets them, and a report reads the sum. A Vulkan query covers the draws of one pass between two reports; the completion thread
// adds them up in the order of the commands. Nothing is counted until the game asks for the first time (that answer is "visible"). DM_VK_NOOCC=1: always visible
static int g_occ, g_occ_open; static uint32_t g_occ_few = 64;
static void occ_start(void) { C->nq = C->nqr = 0; }
static void occ_pass(void) {   // before a pass opens: queries may be reset only outside one. As many as twice what recent submissions used
    uint32_t few = g_occ_few; if (g_occ < 1 || (C->nq && C->nq - 1 < C->nqr / 2) || C->nqr == NQUERY) return;
    if (!C->qp) { VkQueryPoolCreateInfo q = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_OCCLUSION, .queryCount = NQUERY}; CK(vkCreateQueryPool(g_dev, &q, NULL, &C->qp)); }
    if (C->nq) few = g_occ_few = few < NQUERY ? few * 2 : few;
    uint32_t n = C->nqr + few > NQUERY ? NQUERY - C->nqr : few; qreset(C->qp, C->nqr, n); C->nqr += n; if (!C->nq) C->nq = 1;   // 1 + the queries used
}
static void occ_end(void) {   // g_occ_open: 1 a query runs, 2 these draws count as visible
    if (g_occ_open == 1) { vkCmdEndQuery(C->cb, C->qp, C->nq - 1); post((post_op){3, .v = C->nq - 1}); C->nq++; }
    g_occ_open = 0;
}
static void occ_draw(void) {   // before a draw, its pass open
    if (g_occ < 1 || g_occ_open) return;
    if (C->nq && C->nq <= C->nqr) { vkCmdBeginQuery(C->cb, C->qp, C->nq - 1, 0); g_occ_open = 1; return; }
    post((post_op){5, .count = 1000}); g_occ_open = 2; if (C->nq && g_occ_few < 2 * C->nqr && g_occ_few < NQUERY) g_occ_few *= 2;   // the pass began before counting did, or has more queries than were made ready
}
static void occ_want(void) { if (!g_occ) g_occ = getenv("DM_VK_NOOCC") ? -1 : 1; }
void mtl_sub_counter(uint64_t addr, uint32_t type) {
    if (type != NVN_COUNTER_TYPE_SAMPLES_PASSED) { post((post_op){2, .addr = addr, .v = stamp_take()}); return; }
    if (g_occ < 1) post((post_op){5, .count = 1000});   // the draws so far were not counted
    occ_want(); occ_end();
    post((post_op){2, .addr = addr, .mode = 1, .v = stamp_take()});
}
static void sub_counter_reset(uint64_t type) { if (type == NVN_COUNTER_TYPE_SAMPLES_PASSED) { occ_want(); occ_end(); post((post_op){4}); } }
void mtl_sub_report_value(uint64_t addr, uint32_t v) { post((post_op){2, .addr = addr, .count = v, .v = stamp_take()}); }

static int wait_fence(uint64_t f, uint64_t ns) {
    if (atomic_load(&g_done) >= f) return 1;
    if (!ns) return 0;
    uint64_t end = ns == UINT64_MAX || ns > UINT64_MAX - now_ns() ? UINT64_MAX : now_ns() + ns; int ok;
    pthread_mutex_lock(&g_mu);
    while (!(ok = atomic_load(&g_done) >= f)) {
        if (end == UINT64_MAX) { pthread_cond_wait(&g_cv, &g_mu); continue; }
        uint64_t t = now_ns(); if (t >= end) break;
        struct timespec ts = {(time_t)((end - t) / 1000000000), (long)((end - t) % 1000000000)}; pthread_cond_timedwait_relative_np(&g_cv, &g_mu, &ts);
    }
    pthread_mutex_unlock(&g_mu); return ok;
}
uint64_t mtl_completed_fence(void) { return atomic_load(&g_done); }
uint64_t mtl_last_fence(void) { return atomic_load(&g_fence); }
int mtl_wait(uint64_t f, uint64_t ns) { return wait_fence(f, ns); }
int mtl_wait_acq(uint64_t f, uint64_t ns) { return wait_fence(f, ns); }
void mtl_finish(void) { wait_fence(atomic_load(&g_fence), UINT64_MAX); }
void mtl_drain(void) { mtl_finish(); }
void mtl_suspend_drain(void) { mtl_finish(); }
void mtl_prepare(void) { mtl_init(); }
void mtl_set_frame(uint64_t f) { g_frame = f; }
int mtl_gpu_done(uint64_t f, uint64_t *t1) {
    unsigned k = f % 256; if (atomic_load(&g_fr[k].tag) != f + 1) return -1;
    if (atomic_load(&g_fr[k].fence) > atomic_load(&g_done)) return 0;
    *t1 = atomic_load(&g_fr[k].t); return 1;
}
double mtl_gpu_ms(uint64_t f) { (void)f; return -1; }
double mtl_gpu_queue_ms(uint64_t f) { (void)f; return -1; }
int mtl_gpu_span(uint64_t f, uint64_t *t0, uint64_t *t1) { (void)f; *t0 = *t1 = 0; return 0; }

// Host memory the GPU reads during the submission being recorded (or writes, for a readback)
static uint8_t *stage_take(uint64_t n, VkBuffer *buf, uint64_t *off) {
    stage *s = C->st; uint64_t at = s ? (s->used + 255) & ~255ull : 0;
    if (!s || at + n > s->size) {
        pthread_mutex_lock(&g_mu); stage **p = &g_stage_free; while (*p && (*p)->size < n) p = &(*p)->next;
        if ((s = *p)) *p = s->next;
        pthread_mutex_unlock(&g_mu);
        if (!s) {
            s = calloc(1, sizeof *s); if (!s) die("[vk] memory");
            s->size = n > STAGE_MIN ? (n + 0xfffff) & ~0xfffffull : STAGE_MIN;
            VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = s->size, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT}; CK(vkCreateBuffer(g_dev, &bc, NULL, &s->buf));
            VkMemoryRequirements mr; vkGetBufferMemoryRequirements(g_dev, s->buf, &mr);
            VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT)};
            HI(HI_MEM, CK(mem_get(&ma, &s->mem))); g_hi_mem++; CK(vkBindBufferMemory(g_dev, s->buf, s->mem, 0)); CK(vkMapMemory(g_dev, s->mem, 0, VK_WHOLE_SIZE, 0, (void **)&s->p));
        }
        s->next = C->st; C->st = s; at = 0;
    }
    s->used = at + n; *buf = s->buf; *off = at; return s->p + at;
}

// ================= Buffer operations =================
void mtl_sub_copy(uint64_t src, uint64_t dst, uint64_t n) {
    N.b2b++;
    while (n) {
        VkBuffer sb, db; uint64_t so, dO, sl, dl; if (!addr_find(src, &sb, &so, &sl) || !addr_find(dst, &db, &dO, &dl)) { RED_FEW(8, "buffer copy %#llx -> %#llx, %llu bytes: outside every pool", (unsigned long long)src, (unsigned long long)dst, (unsigned long long)n); return; }
        uint64_t k = n < sl ? n : sl; if (k > dl) k = dl;
        VkBufferCopy r = {so, dO, k}; vkCmdCopyBuffer(xfer(), sb, db, 1, &r); src += k; dst += k; n -= k;
    }
}
static void update_(uint64_t dst, uint64_t n, const void *data) {
    upd_note(dst, n, data);
    while (n) {
        VkBuffer sb, db; uint64_t so, dO, dl; if (!addr_find(dst, &db, &dO, &dl)) { RED_FEW(8, "buffer update at %#llx: outside every pool", (unsigned long long)dst); return; }
        uint64_t k = n < dl ? n : dl;
        if (!((dO | k) & 3) && k <= 65536) vkCmdUpdateBuffer(xfer(), db, dO, k, data);
        else { memcpy(stage_take(k, &sb, &so), data, k); VkBufferCopy r = {so, dO, k}; vkCmdCopyBuffer(xfer(), sb, db, 1, &r); }
        dst += k; n -= k; data = (const uint8_t *)data + k;
    }
}
void mtl_sub_fill(uint64_t dst, uint64_t n, uint32_t v) {
    while (n) {
        VkBuffer db; uint64_t dO, dl; if (!addr_find(dst, &db, &dO, &dl)) { RED_FEW(8, "buffer fill at %#llx: outside every pool", (unsigned long long)dst); return; }
        uint64_t k = (n < dl ? n : dl) & ~3ull; if ((dO & 3) || !k) { RED_FEW(4, "buffer fill of %llu bytes at %#llx is not in whole words", (unsigned long long)n, (unsigned long long)dst); return; }
        vkCmdFillBuffer(xfer(), db, dO, k, v); dst += k; n = n - k < 4 ? 0 : n - k;
    }
}

// ================= Images =================
// Image memory comes in pieces of 64 MB chunks: the driver allows 4,096 allocations
enum { CHUNK = 64 << 20 };
typedef struct span { struct span *next; uint64_t off, size; } span;
typedef struct chunk { struct chunk *next; VkDeviceMemory mem; uint32_t type; span *free; } chunk;
static chunk *g_chunks; static pthread_mutex_t g_imu = PTHREAD_MUTEX_INITIALIZER; static uint64_t g_img_bytes;
#include "texjob.inc"
// The next chunk is taken by one of the textures' threads once less than SPARE_AT is free: the system clears 64 MB before it hands them out, and that stood in the middle of a frame
enum { SPARE_AT = 32 << 20 }; static VkDeviceMemory g_spare; static uint32_t g_spare_type; static int g_spare_want;   // under g_imu
static void spare_make(void) {
    pthread_mutex_lock(&g_imu); uint32_t type = g_spare_type; int want = g_spare_want == 1; if (want) g_spare_want = 2; pthread_mutex_unlock(&g_imu); if (!want) return;
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, CHUNK, type}; VkDeviceMemory m = VK_NULL_HANDLE; if (vkAllocateMemory(g_dev, &ma, NULL, &m)) m = VK_NULL_HANDLE;
    pthread_mutex_lock(&g_imu); g_spare = m; g_spare_want = m ? 3 : 4; pthread_mutex_unlock(&g_imu);   // 4: refused once, not asked for again
}
static VkDeviceMemory img_alloc(uint64_t n, uint32_t type, VkImage dedicated) {   // g_imu held
    if (!dedicated && n == CHUNK && g_spare && g_spare_type == type) { VkDeviceMemory s = g_spare; g_spare = VK_NULL_HANDLE; g_spare_want = 0; return s; }
    g_hi_mem++;
    VkMemoryDedicatedAllocateInfo dd = {VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = dedicated};
    VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, dedicated ? &dd : NULL, n, type}; VkDeviceMemory m; VkResult r; pthread_mutex_unlock(&g_imu); HI(HI_MEM, r = mem_get(&ma, &m)); pthread_mutex_lock(&g_imu);   // mem_room needs the lock; nothing of the table is held by the caller here
    if (r) die("[vk] %llu MB of image memory refused (%d), %llu MB in use", (unsigned long long)(n >> 20), (int)r, (unsigned long long)(g_img_bytes >> 20)); return m;
}
static int chunk_empty(const chunk *c) { return c->free && !c->free->next && c->free->size == CHUNK; }
static chunk *chunks_cut(int keep) {   // the empty ones but so many, out of the table: chunks_end after g_imu
    chunk *out = NULL; for (chunk **p = &g_chunks; *p;) { chunk *c = *p; if (!chunk_empty(c) || keep-- > 0) { p = &c->next; continue; } *p = c->next; c->next = out; out = c; } return out;
}
static void chunks_end(chunk *c) { for (chunk *n; c; c = n) { n = c->next; vkFreeMemory(g_dev, c->mem, NULL); free(c->free); free(c); } }
static void mem_room(void) {
    wait_fence(atomic_load(&g_fence), UINT64_MAX); dead_sweep(atomic_load(&g_done)); pthread_mutex_lock(&g_imu); VkDeviceMemory s = VK_NULL_HANDLE; if (g_spare_want == 3) { s = g_spare; g_spare = VK_NULL_HANDLE; g_spare_want = 4; } chunk *c = chunks_cut(0); pthread_mutex_unlock(&g_imu);
    chunks_end(c); if (s) vkFreeMemory(g_dev, s, NULL);
}
static imem imem_take(VkImage im) {
    VkMemoryRequirements mr; vkGetImageMemoryRequirements(g_dev, im, &mr); uint32_t type = mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0); imem m = {.size = mr.size};
    pthread_mutex_lock(&g_imu); g_img_bytes += mr.size;
    if (mr.size >= CHUNK / 4) { m.own = img_alloc(mr.size, type, im); pthread_mutex_unlock(&g_imu); CK(vkBindImageMemory(g_dev, im, m.own, 0)); return m; }
    for (chunk *c = g_chunks;; c = c->next) {
        if (!c) { c = calloc(1, sizeof *c); c->free = calloc(1, sizeof *c->free); if (!c->free) die("[vk] memory"); c->free->size = CHUNK; c->type = type; c->mem = img_alloc(CHUNK, type, VK_NULL_HANDLE); c->next = g_chunks; g_chunks = c; }
        if (c->type != type) continue;
        for (span **p = &c->free, *s; (s = *p); p = &s->next) {
            uint64_t at = (s->off + mr.alignment - 1) / mr.alignment * mr.alignment, pad = at - s->off; if (pad + mr.size > s->size) continue;
            uint64_t rest = s->size - pad - mr.size;
            if (pad) { s->size = pad; if (rest) { span *t = malloc(sizeof *t); if (!t) die("[vk] memory"); *t = (span){s->next, at + mr.size, rest}; s->next = t; } }
            else if (rest) { s->off = at + mr.size; s->size = rest; } else { *p = s->next; free(s); }
            m.c = c; m.off = at; VkDeviceMemory mem = c->mem; int ask = 0;
            if (!g_spare_want) { uint64_t left = 0; for (const chunk *q = g_chunks; q; q = q->next) if (q->type == type) for (const span *t = q->free; t; t = t->next) if (t->size >= 1 << 20) left += t->size; if (left < SPARE_AT) { g_spare_want = ask = 1; g_spare_type = type; } }
            pthread_mutex_unlock(&g_imu); if (ask) tj_spare(); CK(vkBindImageMemory(g_dev, im, mem, at)); return m;
        }
    }
}
static void imem_free(imem *m) {
    if (m->own) vkFreeMemory(g_dev, m->own, NULL);   // not under the lock: tens of megabytes take the system a while, and the recording thread may want a piece
    pthread_mutex_lock(&g_imu); g_img_bytes -= m->size;
    if (!m->own) {
        span **p = &m->c->free, *prev = NULL; while (*p && (*p)->off < m->off) { prev = *p; p = &(*p)->next; }
        span *s = malloc(sizeof *s); if (!s) die("[vk] memory");
        *s = (span){*p, m->off, m->size}; *p = s;
        if (s->next && s->off + s->size == s->next->off) { span *t = s->next; s->size += t->size; s->next = t->next; free(t); }
        if (prev && prev->off + prev->size == s->off) { prev->size += s->size; prev->next = s->next; free(s); }
    }
    chunk *gone = !m->own && chunk_empty(m->c) ? chunks_cut(1) : NULL; pthread_mutex_unlock(&g_imu); chunks_end(gone);   // one empty piece stays for what comes next
}

// swz: what each channel of a view reads, where the Vulkan format orders them otherwise; 0 = as they are
typedef struct { VkFormat f; uint8_t swz; } vfmt;   // swz 1: r and b swapped, 2: alpha reads 1
// g_bcx: the GPU reads no BC: such textures are converted on their way to the image (bcconv.h). DM_VK_NOBC=1: as if it did not, 2: and no ASTC
static vfmt fmt_vk(int f) {
    static const VkFormat astc[14] = {VK_FORMAT_ASTC_4x4_UNORM_BLOCK, VK_FORMAT_ASTC_5x4_UNORM_BLOCK, VK_FORMAT_ASTC_5x5_UNORM_BLOCK, VK_FORMAT_ASTC_6x5_UNORM_BLOCK, VK_FORMAT_ASTC_6x6_UNORM_BLOCK, VK_FORMAT_ASTC_8x5_UNORM_BLOCK,
        VK_FORMAT_ASTC_8x6_UNORM_BLOCK, VK_FORMAT_ASTC_8x8_UNORM_BLOCK, VK_FORMAT_ASTC_10x5_UNORM_BLOCK, VK_FORMAT_ASTC_10x6_UNORM_BLOCK, VK_FORMAT_ASTC_10x8_UNORM_BLOCK, VK_FORMAT_ASTC_10x10_UNORM_BLOCK,
        VK_FORMAT_ASTC_12x10_UNORM_BLOCK, VK_FORMAT_ASTC_12x12_UNORM_BLOCK};
#define V(x) {VK_FORMAT_##x, 0}
#define VX(x) {VK_FORMAT_##x, 2}
    static const vfmt T[0xA3] = {
        [0x01] = V(R8_UNORM), V(R8_SNORM), V(R8_UINT), V(R8_SINT), V(R16_SFLOAT), V(R16_UNORM), V(R16_SNORM), V(R16_UINT), V(R16_SINT), V(R32_SFLOAT), V(R32_UINT), V(R32_SINT),
        [0x0D] = V(R8G8_UNORM), V(R8G8_SNORM), V(R8G8_UINT), V(R8G8_SINT), V(R16G16_SFLOAT), V(R16G16_UNORM), V(R16G16_SNORM), V(R16G16_UINT), V(R16G16_SINT), V(R32G32_SFLOAT), V(R32G32_UINT), V(R32G32_SINT),
        [0x25] = V(R8G8B8A8_UNORM), V(R8G8B8A8_SNORM), V(R8G8B8A8_UINT), V(R8G8B8A8_SINT), V(R16G16B16A16_SFLOAT), V(R16G16B16A16_UNORM), V(R16G16B16A16_SNORM), V(R16G16B16A16_UINT), V(R16G16B16A16_SINT),
        [0x2E] = V(R32G32B32A32_SFLOAT), V(R32G32B32A32_UINT), V(R32G32B32A32_SINT),
        [0x31] = V(S8_UINT), V(D16_UNORM), V(X8_D24_UNORM_PACK32), V(D32_SFLOAT), V(D24_UNORM_S8_UINT), V(D32_SFLOAT_S8_UINT), VX(R8G8B8A8_SRGB), V(R8G8B8A8_SRGB),
        // The first-named channel lies in the lowest bits, as in Maxwell's formats; Vulkan names packed formats from the highest bit down
        [0x39] = V(A4B4G4R4_UNORM_PACK16), {VK_FORMAT_A1R5G5B5_UNORM_PACK16, 3}, {VK_FORMAT_A1R5G5B5_UNORM_PACK16, 1}, V(B5G6R5_UNORM_PACK16),
        [0x3D] = V(A2B10G10R10_UNORM_PACK32), V(A2B10G10R10_UINT_PACK32), V(B10G11R11_UFLOAT_PACK32), V(E5B9G9R9_UFLOAT_PACK32),
        [0x41] = V(BC1_RGB_UNORM_BLOCK), V(BC1_RGBA_UNORM_BLOCK), V(BC2_UNORM_BLOCK), V(BC3_UNORM_BLOCK), V(BC1_RGB_SRGB_BLOCK), V(BC1_RGBA_SRGB_BLOCK), V(BC2_SRGB_BLOCK), V(BC3_SRGB_BLOCK),
        [0x49] = V(BC4_UNORM_BLOCK), V(BC4_SNORM_BLOCK), V(BC5_UNORM_BLOCK), V(BC5_SNORM_BLOCK), V(BC7_UNORM_BLOCK), V(BC7_SRGB_BLOCK), V(BC6H_SFLOAT_BLOCK), V(BC6H_UFLOAT_BLOCK),
        [0x6D] = VX(R8G8B8A8_UNORM), VX(R8G8B8A8_SNORM), VX(R8G8B8A8_UINT), VX(R8G8B8A8_SINT), VX(R16G16B16A16_SFLOAT), VX(R16G16B16A16_UNORM), VX(R16G16B16A16_SNORM), VX(R16G16B16A16_UINT), VX(R16G16B16A16_SINT),
        [0x76] = VX(R32G32B32A32_SFLOAT), VX(R32G32B32A32_UINT), VX(R32G32B32A32_SINT),
        [0x95] = V(R5G6B5_UNORM_PACK16), {VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2}, V(A1R5G5B5_UNORM_PACK16), V(R5G5B5A1_UNORM_PACK16), VX(B8G8R8A8_UNORM), V(B8G8R8A8_UNORM), VX(B8G8R8A8_SRGB), V(B8G8R8A8_SRGB),
        [0xA2] = V(R32G32_UINT),
    };
    if (g_bcx && bcx_bc(f)) {
        static const VkFormat x[4][2] = {{VK_FORMAT_R8_UNORM, VK_FORMAT_R8_SNORM}, {VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8_SNORM}, {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB}, {VK_FORMAT_ASTC_4x4_UNORM_BLOCK, VK_FORMAT_ASTC_4x4_SRGB_BLOCK}};
        return (vfmt){f >= 0x4f ? VK_FORMAT_R16G16B16A16_SFLOAT : f >= 0x49 && f <= 0x4c ? x[(f - 0x49) / 2][(f - 0x49) & 1] : x[2 + bcx_astc][f == 0x4e || (f >= 0x45 && f <= 0x48)], 0}; }
    if (f >= 0x79 && f <= 0x94) { int k = (f - 0x79) % 14; return (vfmt){astc[k] + (f >= 0x87), 0}; }
    return f > 0 && f < 0xA3 ? T[f] : (vfmt){0};
}
static VkFormat fmt_srgb_twin(VkFormat f) {
    static const VkFormat p[][2] = {{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB}, {VK_FORMAT_ASTC_4x4_UNORM_BLOCK, VK_FORMAT_ASTC_4x4_SRGB_BLOCK}, {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB}, {VK_FORMAT_BC1_RGB_UNORM_BLOCK, VK_FORMAT_BC1_RGB_SRGB_BLOCK},
        {VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_FORMAT_BC1_RGBA_SRGB_BLOCK}, {VK_FORMAT_BC2_UNORM_BLOCK, VK_FORMAT_BC2_SRGB_BLOCK}, {VK_FORMAT_BC3_UNORM_BLOCK, VK_FORMAT_BC3_SRGB_BLOCK}, {VK_FORMAT_BC7_UNORM_BLOCK, VK_FORMAT_BC7_SRGB_BLOCK}};
    for (size_t i = 0; i < sizeof p / sizeof *p; i++) { if (p[i][0] == f) return p[i][1]; if (p[i][1] == f) return p[i][0]; }
    return VK_FORMAT_UNDEFINED;
}
static int is_depth(int f) { return f >= 0x31 && f <= 0x36; }
static VkImageAspectFlags aspects(VkFormat f) {
    return f == VK_FORMAT_S8_UINT ? VK_IMAGE_ASPECT_STENCIL_BIT : f == VK_FORMAT_D24_UNORM_S8_UINT || f == VK_FORMAT_D32_SFLOAT_S8_UINT ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT
         : f == VK_FORMAT_D16_UNORM || f == VK_FORMAT_D32_SFLOAT || f == VK_FORMAT_X8_D24_UNORM_PACK32 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
}

typedef struct { uint64_t mem; nvn_texdesc d; } img_key;   // textures over the same storage with the same description are one image
typedef struct { VkFormat f; uint8_t type, level, nlevels, asp; uint16_t layer, nlayers, swz, _0; } view_key;   // asp 0: all of them; swz as tex_t.swz, 0: none
typedef struct { view_key k; VkImageView v; } img_view;
typedef struct img {
    img_key k; nvn_texlayout L; const pool_t *pool; int64_t pool_at; VkImage h; imem m; VkFormat f; VkImageAspectFlags asp; VkImageUsageFlags usage; VkSampleCountFlagBits ms;
    uint32_t w, h_, dep, levels, layers; int is3d, cube, bcx;   // bcx: converted from BC
    _Atomic int stale;    // the storage holds bytes the image does not have yet (made, or written by the CPU)
    int gpu;              // the GPU wrote it
    int clr; VkClearColorValue clr_v; VkFormat clr_f;   // nothing has written it since a pass that only cleared it to this (clear_again)
    const void *span; uint64_t stamp, seen, edge; int watched;   // the storage's write protection (nvn_dirty.h): its range, when it was read, when it was last looked at, a hash of its bytes in shared pages
    img_view *v; int nv;
    uint64_t rt_pass;   // the last render pass it was a target of
    uint64_t ur_pass; uint8_t ur_slot, ur_used;   // unread.inc
    VkFormat lf[8]; int nlf; VkImageCreateInfo ic;   // the formats its views may have (0: any), and how it was made
} img;
static nvn_hmap g_img = {.klen = sizeof(img_key)}; static pthread_mutex_t g_img_mu = PTHREAD_MUTEX_INITIALIZER; static _Atomic uint32_t g_img_gen = 1;   // counts images that went

static img_key key_of(const tex_t *t) { img_key k; memset(&k, 0, sizeof k); k.mem = (uintptr_t)t->mem; memcpy(&k.d, &t->d, sizeof k.d); return k; }
// Uses a texture's own description does not tell, from how the game registers it: they must be known when its image is made
enum { WANT_STORAGE = 1, WANT_FORMATS = 2 }; static nvn_hmap g_want = {.klen = sizeof(img_key)};   // and from bit 8 on as many as 7 formats of its views, a byte each
static uintptr_t img_wants(const tex_t *t) { img_key k = key_of(t); pthread_mutex_lock(&g_img_mu); uintptr_t w = (uintptr_t)nvn_hm_get(&g_want, &k); pthread_mutex_unlock(&g_img_mu); return w; }
static void img_want_key(const img_key *k, uintptr_t bits, int vkf) {   // g_img_mu held
    uintptr_t w = (uintptr_t)nvn_hm_get(&g_want, k), o = w; w |= bits;
    if (vkf > 0 && vkf < 256) for (int b = 8; b < 64; b += 8) { int x = (int)(w >> b & 255); if (x == vkf) break; if (!x) { w |= (uintptr_t)vkf << b; break; } }
    if (w != o) nvn_hm_put(&g_want, k, (void *)w);
}
static void img_want(const tex_t *t, uintptr_t bits, int nvnf) {
    img_key k = key_of(t); int vkf = nvnf && nvn_fmt_bpb(nvnf, NULL, NULL) == nvn_fmt_bpb(t->d.format, NULL, NULL) ? (int)fmt_vk(nvnf).f : 0; pthread_mutex_lock(&g_img_mu); uintptr_t w = (uintptr_t)nvn_hm_get(&g_want, &k); int late = nvn_hm_get(&g_img, &k) != NULL && bits & WANT_STORAGE & ~w; img_want_key(&k, bits, vkf); pthread_mutex_unlock(&g_img_mu);
    if (late) RED_FEW(8, "texture %llu (format %#x) is registered for image access after its image was made", (unsigned long long)t->serial, t->d.format);
}
// An image's first barrier: into the layout it keeps
static void img_first(VkImage h, VkImageAspectFlags asp) {
    VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = h, .subresourceRange = {asp, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS}};
    VkDependencyInfo di = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &b}; if (g_rp) N.ahead_rp++;
    if (ahead_on()) { b.srcStageMask = VK_PIPELINE_STAGE_2_NONE; b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT; b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT; vkCmdPipelineBarrier2(up_cb(), &di); N.ahead++; return; }   // its memory was last used by submissions that are over (bury)
    rp_end(); vkCmdPipelineBarrier2(C->cb, &di);
}
static void pads_forget(const img *i), pads_lay(img *i, uint8_t *d, uint64_t row); static int pads_size(const img *i);   // pads.inc
static void img_bury(img *i) { pads_forget(i); atomic_fetch_add(&g_img_gen, 1); for (int k = 0; k < i->nv; k++) bury((dead){.view = i->v[k].v}); bury((dead){.img = i->h, .im = i->m, .host = {i->v, i}}); }   // the replay may hold the record still
static img *img_make(const tex_t *t) {
    vfmt vf = fmt_vk(t->d.format); if (!vf.f) { RED_FEW(16, "texture format %#x has no counterpart (%ux%u)", t->d.format, t->d.width, t->d.height); return NULL; }
    img *i = calloc(1, sizeof *i); if (!i) die("[vk] memory");
    int tg = t->d.target; i->k = key_of(t); i->L = t->L; i->pool = t->pool; i->pool_at = t->off; i->f = vf.f; i->asp = aspects(vf.f); i->is3d = tg == NVN_TEXTURE_TARGET_3D; i->bcx = g_bcx && bcx_bc(t->d.format);
    i->w = t->d.width ? t->d.width : 1; i->h_ = tg == NVN_TEXTURE_TARGET_1D || tg == NVN_TEXTURE_TARGET_1D_ARRAY ? 1 : t->d.height ? t->d.height : 1; i->dep = i->is3d && t->d.depth ? t->d.depth : 1;
    i->levels = t->d.levels ? t->d.levels : 1; i->layers = i->is3d ? 1 : t->L.layers ? t->L.layers : 1; i->ms = t->d.samples > 1 ? (VkSampleCountFlagBits)t->d.samples : VK_SAMPLE_COUNT_1_BIT;
    VkFormatProperties fp; g_fmtprops(g_pd, vf.f, &fp); VkFormatFeatureFlags ff = fp.optimalTilingFeatures; uintptr_t want = img_wants(t); int store = (t->d.flags & NVN_TEXTURE_FLAGS_IMAGE) || (want & WANT_STORAGE), any = store || (want & WANT_FORMATS);
    if (store && !(ff & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) && fmt_srgb_twin(vf.f)) { g_fmtprops(g_pd, fmt_srgb_twin(vf.f), &fp); ff |= fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT; }   // written through its linear twin
    i->usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (ff & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT ? VK_IMAGE_USAGE_SAMPLED_BIT : 0) | (ff & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0)
        | (ff & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : 0) | (store && (ff & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) ? VK_IMAGE_USAGE_STORAGE_BIT : 0);
    if (!(ff & (VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT))) { RED_FEW(16, "texture format %#x (Vulkan %d) is not supported by this GPU", t->d.format, vf.f); free(i); return NULL; }
    i->cube = !i->is3d && i->layers >= 6 && i->w == i->h_ && i->ms == VK_SAMPLE_COUNT_1_BIT;
    // The GPU keeps its compression only for images whose view formats it knows and that all compress alike (a whole 1080p target of 4 bytes: 0.07 ms to write, else 0.24): the image's own, its sRGB twin and
    // those the game registers views in. One more later makes the image anew (img_widen). DM_VK_ANYFMT=1: an image for image access takes any format, as before
    static int anyf = -1; if (anyf < 0) anyf = getenv("DM_VK_ANYFMT") != NULL;
    i->lf[i->nlf++] = vf.f; if (fmt_srgb_twin(vf.f)) i->lf[i->nlf++] = fmt_srgb_twin(vf.f); for (int b = 8; b < 64 && !i->bcx && want >> b & 255 && i->nlf < 8; b += 8) { VkFormat f = (VkFormat)(want >> b & 255); int k = 0; while (k < i->nlf && i->lf[k] != f) k++; if (k == i->nlf) i->lf[i->nlf++] = f; }
    if (anyf && any && !i->bcx) i->nlf = 0;
    VkImageFormatListCreateInfo fl = {VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .viewFormatCount = (uint32_t)i->nlf, .pViewFormats = i->lf}; int more = i->nlf != 1 || any;
    VkImageCreateInfo ic = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, i->asp == VK_IMAGE_ASPECT_COLOR_BIT && more && i->nlf ? &fl : NULL, .imageType = i->is3d ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D, .format = vf.f, .extent = {i->w, i->h_, i->dep}, .mipLevels = i->levels,
        .arrayLayers = i->layers, .samples = i->ms, .usage = i->usage, .flags = (i->asp == VK_IMAGE_ASPECT_COLOR_BIT && more ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | (any ? VK_IMAGE_CREATE_EXTENDED_USAGE_BIT : 0) : 0)
        | (i->cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0) | (i->is3d && (i->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) ? VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT : 0)};
    VkResult r = vkCreateImage(g_dev, &ic, NULL, &i->h);
    if (r) { RED_FEW(16, "image %ux%ux%u format %#x target %d levels %u layers %u refused (%d)", i->w, i->h_, i->dep, t->d.format, tg, i->levels, i->layers, (int)r); free(i); return NULL; }
    if (i->asp != VK_IMAGE_ASPECT_COLOR_BIT) i->nlf = 0; i->ic = ic; i->ic.pNext = NULL; i->m = imem_take(i->h); atomic_store(&i->stale, 1); N.images++;
    img_first(i->h, i->asp);
    if (log_level()) VLOG("image %llu: %ux%ux%u format %#x target %d flags %#x levels %u layers %u samples %d at %p, %llu KB; %llu MB of images", (unsigned long long)t->serial, i->w, i->h_, i->dep, t->d.format, tg, t->d.flags, i->levels, i->layers,
                          t->d.samples, (void *)t->mem, (unsigned long long)(i->m.size >> 10), (unsigned long long)(g_img_bytes >> 20));
    return i;
}
static uint32_t lv(uint32_t s, unsigned l) { s >>= l; return s ? s : 1; }
// CPU writes straight into a texture's storage, without a word to NVN. The pages are write-protected when the bytes are read, and a write since then means new bytes. The first and the last page can hold
// other things the game writes all the time: they count only when the texture's own bytes in them changed
static uint64_t edge_hash(const img *i, uintptr_t *in_lo, uintptr_t *in_hi) {
    uintptr_t lo = (uintptr_t)i->k.mem, hi = lo + i->L.size, pg = (uintptr_t)getpagesize(), a = (lo + pg - 1) & ~(pg - 1), b = hi & ~(pg - 1); if (a >= b) a = b = hi; *in_lo = a; *in_hi = b;
    uint64_t h = 0x9e3779b97f4a7c15ull; for (int k = 0; k < 2; k++) { uintptr_t p = k ? b : lo, e = k ? hi : a; for (; p < e; p += 8) { uint64_t v = 0; memcpy(&v, (const void *)p, e - p < 8 ? e - p : 8); h = (h ^ v) * 0xff51afd7ed558ccdull; h ^= h >> 32; } } return h;
}
static void img_watch(img *i) {   // before its bytes are read
    uintptr_t a, b; const void *m = (const void *)(uintptr_t)i->k.mem; i->span = nvn_dirty_span(m, i->L.size); i->watched = i->span != NULL; if (!i->watched) return;
    i->stamp = i->seen = nvn_dirty_now(); nvn_dirty_protect(m, i->L.size); i->edge = edge_hash(i, &a, &b);
}
static int img_written(img *i) {
    if (!i->watched || i->gpu) return 0;
    uint64_t now = nvn_dirty_now(); if (now == i->seen) return 0;
    const void *m = (const void *)(uintptr_t)i->k.mem; i->seen = now; if (!nvn_dirty_since_cached(&i->span, m, i->L.size, i->stamp)) return 0;
    uintptr_t a, b; uint64_t old = i->edge; int in; now = nvn_dirty_now(); nvn_dirty_protect(m, i->L.size); i->edge = edge_hash(i, &a, &b); in = b > a && nvn_dirty_since_cached(&i->span, (const void *)a, b - a, i->stamp);
    i->stamp = i->seen = now; N.rewritten += in || old != i->edge; return in || old != i->edge;
}
// The same for a texture converted from BC
static void img_upload_bcx(img *i, int fresh) {
    const nvn_texdesc *d = &i->k.d; const uint8_t *mem = (const uint8_t *)(uintptr_t)i->k.mem; VkBufferImageCopy r[16]; uint64_t all = 0; uint32_t nl = i->levels < 16 ? i->levels : 16; int bad = 0, pad = pads_size(i); tj_on();
    for (uint32_t l = 0; l < nl; l++) { uint32_t w = lv(i->w, l), h = lv(i->h_, l), dep = lv(i->dep, l); r[l] = (VkBufferImageCopy){.bufferOffset = all, .imageSubresource = {i->asp, l, 0, i->layers}, .imageExtent = {w, h, dep}}; all = (all + bcx_size(d->format, w, h) * dep * i->layers + 255) & ~255ull; }
    VkBuffer buf; uint64_t off; uint8_t *p = stage_take(all, &buf, &off);
    for (uint32_t l = 0; l < nl && !bad; l++) { uint32_t w = lv(i->w, l), h = lv(i->h_, l), dep = lv(i->dep, l), rows = (h + 3) / 4, wb = (w + 3) / 4 * (uint32_t)nvn_fmt_bpb(d->format, NULL, NULL); uint64_t one = bcx_size(d->format, w, h); uint8_t *q = p + r[l].bufferOffset; r[l].bufferOffset += off;
        for (unsigned a = 0; a < i->layers && !bad; a++, q += one * dep) {
            tj_geo g; if (pad) { size_t n = (size_t)wb * rows; uint8_t *t = malloc(n); if (!t) die("[vk] memory"); if (!(bad = nvn_deswizzle(d, l, a, mem, t, wb))) { pads_lay(i, t, wb); bcx_rows(d->format, t, wb, w, h, 0, rows, q); } free(t); continue; }   // perhaps the game's buttons: one level, one layer
            int lin = d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET); if (!lin && !tj_geom(d, l, a, &g) && g.row_bytes == wb && g.rows == rows && g.slices == dep) { tj_level(&g, mem, q, wb, &C->left, d->format, w, h); continue; }
            if (lin) { size_t row = (size_t)(i->L.layer_size / (d->height ? d->height : 1)); bcx_rows(d->format, mem, row, w, h, 0, rows, q); continue; }
            uint8_t *t = malloc((size_t)wb * rows * dep); if (!t) die("[vk] memory"); if (!(bad = nvn_deswizzle(d, l, a, mem, t, wb))) for (uint32_t z = 0; z < dep; z++) bcx_rows(d->format, t + (size_t)z * wb * rows, wb, w, h, 0, rows, q + one * z); free(t);
        }
    }
    if (bad) { RED_FEW(8, "cannot read the storage of a texture: target %d format %#x flags %#x", d->target, d->format, d->flags); return; }
    vkCmdCopyBufferToImage(fresh && ahead_on() ? up_cb() : xfer(), buf, i->h, VK_IMAGE_LAYOUT_GENERAL, nl, r); N.upload_bytes += all; N.uploads++;
}
// The storage's bytes into the image
static void img_upload(img *i, int fresh) {   // fresh: made just now
    i->clr = 0; uint64_t t0 = hi_ns(); int beside = tj_on();
    const nvn_texdesc *d = &i->k.d; int bw, bh, bpb = nvn_fmt_bpb(d->format, &bw, &bh); const uint8_t *mem = (const uint8_t *)(uintptr_t)i->k.mem;
    if (i->ms != VK_SAMPLE_COUNT_1_BIT || i->asp == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) || d->target == NVN_TEXTURE_TARGET_BUFFER || !bpb) return;   // render targets: no bytes the CPU could have laid out
    if (!mtl_addr_known(i->k.mem, i->L.size)) { RED_FEW(8, "a texture's storage %#llx+%#llx lies in no pool", (unsigned long long)i->k.mem, (unsigned long long)i->L.size); return; }
    img_watch(i); if (i->bcx) { img_upload_bcx(i, fresh); g_hi[HI_TEX] += hi_ns() - t0; return; } VkBufferImageCopy r[16]; uint64_t all = 0, bytes = 0; uint32_t nl = i->levels < 16 ? i->levels : 16; int bad = 0;
#define LV_ uint32_t wb = (lv(i->w, l) + (uint32_t)bw - 1) / (uint32_t)bw * (uint32_t)bpb, rows = (lv(i->h_, l) + (uint32_t)bh - 1) / (uint32_t)bh, dep = lv(i->dep, l); uint64_t one = (uint64_t)wb * rows * dep
    for (uint32_t l = 0; l < nl; l++) { LV_; r[l] = (VkBufferImageCopy){.bufferOffset = all, .imageSubresource = {i->asp, l, 0, i->layers}, .imageExtent = {lv(i->w, l), lv(i->h_, l), dep}}; bytes += one * i->layers; all = (all + one * i->layers + 255) & ~255ull; }
    VkBuffer buf; uint64_t off; uint8_t *p = stage_take(all, &buf, &off), *own = pads_size(i) ? malloc(all) : NULL;   // all levels together: one copy, one barrier. own: perhaps the game's buttons, laid out here first
    for (uint32_t l = 0; l < nl && !bad; l++) { LV_; uint8_t *q = (own ? own : p) + r[l].bufferOffset; r[l].bufferOffset += off;
        for (unsigned a = 0; a < i->layers && !bad; a++) {
            if (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) { size_t row = (size_t)(i->L.layer_size / (d->height ? d->height : 1)); for (uint32_t y = 0; y < rows; y++) memcpy(q + (uint64_t)y * wb, mem + y * row, wb); }
            else if (beside && !own) { tj_geo g; if (!(bad = tj_geom(d, l, a, &g) || g.row_bytes != wb || g.rows != rows || g.slices != dep)) tj_level(&g, mem, q + one * a, wb, &C->left, 0, 0, 0); }
            else bad = nvn_deswizzle(d, l, a, mem, q + one * a, wb);
        }
    }
#undef LV_
    if (own) { if (!bad) { pads_lay(i, own, i->w * 4ull); memcpy(p, own, all); } free(own); }
    if (bad) { RED_FEW(8, "cannot read the storage of a texture: target %d format %#x flags %#x", d->target, d->format, d->flags); return; }
    vkCmdCopyBufferToImage(fresh && ahead_on() ? up_cb() : xfer(), buf, i->h, VK_IMAGE_LAYOUT_GENERAL, nl, r); N.upload_bytes += bytes; N.uploads++; g_hi[HI_TEX] += hi_ns() - t0;
}
// The image of a texture, its content in place. whole: the caller writes all of it, so the old content is not needed
static img *img_of(const tex_t *t, int whole) {
    if (!t || !t->mem || t->d.target == NVN_TEXTURE_TARGET_BUFFER) return NULL;
    img_key k = key_of(t); pthread_mutex_lock(&g_img_mu); img *i = nvn_hm_get(&g_img, &k); pthread_mutex_unlock(&g_img_mu);
    int fresh = !i; if (!i) { if (!(i = img_make(t))) return NULL; pthread_mutex_lock(&g_img_mu); nvn_hm_put(&g_img, &k, i); pthread_mutex_unlock(&g_img_mu); }
    if (img_written(i)) atomic_store(&i->stale, 1);
    if (atomic_exchange(&i->stale, 0) && !whole) img_upload(i, fresh);
    return i;
}
// A view in a format the image was not made for: the image anew with that one too, its content copied
static void img_widen(img *i, VkFormat f) {
    int fits = 0; for (int x = 1; x < 0x90 && !fits; x++) fits = fmt_vk(x).f == f && nvn_fmt_bpb(x, NULL, NULL) == nvn_fmt_bpb(i->k.d.format, NULL, NULL); if (!fits) return;   // another size: no such view
    static int told; VkFormat l[9]; int n = i->nlf; memcpy(l, i->lf, sizeof i->lf); l[n++] = f; VkImageFormatListCreateInfo fl = {VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .viewFormatCount = (uint32_t)n, .pViewFormats = l};
    VkImageCreateInfo ic = i->ic; ic.pNext = n <= 8 ? &fl : NULL; ic.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT; VkImage h, old = i->h; if (vkCreateImage(g_dev, &ic, NULL, &h)) return;
    if (told++ < 40) VLOG("image %ux%ux%u of format %d made again for views of format %d", i->w, i->h_, i->dep, i->f, f);
    imem om = i->m; i->m = imem_take(h); img_first(h, i->asp); VkImageCopy c[16]; uint32_t nc = i->levels < 16 ? i->levels : 16;
    for (uint32_t k = 0; k < nc; k++) c[k] = (VkImageCopy){{i->asp, k, 0, i->layers}, {0}, {i->asp, k, 0, i->layers}, {0}, {lv(i->w, k), lv(i->h_, k), lv(i->dep, k)}};
    vkCmdCopyImage(xfer(), old, VK_IMAGE_LAYOUT_GENERAL, h, VK_IMAGE_LAYOUT_GENERAL, nc, c);
    atomic_fetch_add(&g_img_gen, 1); for (int k = 0; k < i->nv; k++) bury((dead){.view = i->v[k].v}); bury((dead){.img = old, .im = om, .host = {i->v}}); i->v = NULL; i->nv = 0; i->h = h; i->ic.flags = ic.flags;
    if (n <= 8) { memcpy(i->lf, l, sizeof i->lf); i->nlf = n; } else i->nlf = 0;
    pthread_mutex_lock(&g_img_mu); img_want_key(&i->k, WANT_FORMATS, (int)f); pthread_mutex_unlock(&g_img_mu);
}
static VkImageView img_view_of(img *i, view_key k) {
    if (i->bcx && k.f != i->f && k.f != fmt_srgb_twin(i->f)) { RED_FEW(4, "a view of format %d of a texture converted from BC (%d)", k.f, i->f); k.f = i->f; }
    for (int n = 0; n < i->nv; n++) if (!memcmp(&i->v[n].k, &k, sizeof k)) return i->v[n].v;
    if (i->nlf) { int n = 0; while (n < i->nlf && i->lf[n] != k.f) n++; if (n == i->nlf) img_widen(i, k.f); }
    VkImageViewCreateInfo vc = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = i->h, .viewType = (VkImageViewType)k.type, .format = k.f, .subresourceRange = {k.asp ? k.asp : i->asp, k.level, k.nlevels, k.layer, k.nlayers}};
    static const VkComponentSwizzle W[8] = {VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A}; if (k.swz && k.swz != (2 | 3 << 3 | 4 << 6 | 5 << 9)) vc.components = (VkComponentMapping){W[k.swz & 7], W[k.swz >> 3 & 7], W[k.swz >> 6 & 7], W[k.swz >> 9 & 7]};
    VkImageView v; VkResult r = vkCreateImageView(g_dev, &vc, NULL, &v); if (r) { RED_FEW(8, "view of format %d on an image of format %d refused (%d)", k.f, i->f, (int)r); return VK_NULL_HANDLE; }
    if (!(i->v = realloc(i->v, (size_t)(i->nv + 1) * sizeof *i->v))) die("[vk] memory");
    i->v[i->nv++] = (img_view){k, v}; return v;
}
// Textures of a finalized pool, and those over storage the CPU wrote
void mtl_alias_drop_pool(const void *pool) {
    pthread_mutex_lock(&g_img_mu);
    for (uint32_t n = 0; n < g_img.cap;) { img *i = g_img.vals[n]; if (i && i->pool == pool) { img_key k = i->k; nvn_hm_del(&g_img, &k); img_bury(i); } else n++; }
    pthread_mutex_unlock(&g_img_mu);
}
static void img_mark_stale(const tex_t *t) { img_key k = key_of(t); pthread_mutex_lock(&g_img_mu); img *i = nvn_hm_get(&g_img, &k); if (i) atomic_store(&i->stale, 1); pthread_mutex_unlock(&g_img_mu); }
void mtl_tex_cpu_written(const tex_t *t) { img_mark_stale(t); }
void mtl_tex_linear_cpu_written(const tex_t *t) { img_mark_stale(t); }
void mtl_tex_storage_cpu_written(const tex_t *t) { img_mark_stale(t); }
void mtl_tex_gpu_written(const tex_t *t) { (void)t; }
// A texture object's life: the game finalizes copies of it too, which end nothing while the object it was initialized in still holds the texture (nvn_owner.m own_tex_end_locked)
static nvn_hmap g_tex_live = {.klen = 8}; static pthread_mutex_t g_live_mu = PTHREAD_MUTEX_INITIALIZER;
void mtl_tex_init(const tex_t *t) { if (!t->serial) return; pthread_mutex_lock(&g_live_mu); nvn_hm_put(&g_tex_live, &t->serial, (void *)t); pthread_mutex_unlock(&g_live_mu); }
int mtl_tex_release(tex_t *t) {
    if (!t->serial) return 1;
    int ends = 1; pthread_mutex_lock(&g_live_mu); const tex_t *own = nvn_hm_get(&g_tex_live, &t->serial);
    if (own && own != t) { tex_t s; vm_size_t got = 0; if (vm_read_overwrite(mach_task_self(), (vm_address_t)own, sizeof s, (vm_address_t)&s, &got) == KERN_SUCCESS && got == sizeof s && s.magic == MAGIC('T', 'E', 'X', 0) && s.serial == t->serial) ends = 0; }
    if (ends) nvn_hm_del(&g_tex_live, &t->serial);
    pthread_mutex_unlock(&g_live_mu); return ends;   // the image stays with its storage until the pool goes: a texture made again over it finds it
}
void mtl_tex_pin(uint64_t s) { (void)s; }
void mtl_tex_unpin(uint64_t s) { (void)s; }
int mtl_tex_gpu_owned(uint64_t s) { (void)s; return 0; }

// ================= Copies between buffers and textures =================
typedef struct { uint32_t level, layer; } sublevel;
static sublevel sub_of(const view_t *v, int has) { return (sublevel){has && v->set_levels ? v->base_level : 0, has && v->set_layers ? v->min_layer : 0}; }
static int region(const img *i, sublevel s, const NVNcopyRegion *r, VkImageSubresourceLayers *sl, VkOffset3D *o, VkExtent3D *e, const char *what) {
    uint32_t n = r->depth > 0 ? (uint32_t)r->depth : 1, z = r->zoffset > 0 ? (uint32_t)r->zoffset : 0;
    if (s.level >= i->levels || r->xoffset < 0 || r->yoffset < 0 || r->width <= 0 || r->height <= 0) { RED_FEW(8, "%s: level %u of %u, region %d,%d %dx%d", what, s.level, i->levels, r->xoffset, r->yoffset, r->width, r->height); return 0; }
    uint32_t w = lv(i->w, s.level), h = lv(i->h_, s.level), x = (uint32_t)r->xoffset, y = (uint32_t)r->yoffset, rw = (uint32_t)r->width, rh = (uint32_t)r->height;
    if (x >= w || y >= h || (i->is3d ? z + n > lv(i->dep, s.level) : s.layer + z + n > i->layers)) { RED_FEW(8, "%s: region %u,%u,%u %ux%ux%u outside a level of %ux%u, %u layers", what, x, y, z, rw, rh, n, w, h, i->layers); return 0; }
    if (rw > w - x) rw = w - x;   // a block-compressed level's region counts whole blocks; Vulkan wants the texels that exist
    if (rh > h - y) rh = h - y;
    *sl = (VkImageSubresourceLayers){i->asp, s.level, i->is3d ? 0 : s.layer + z, i->is3d ? 1 : n}; *o = (VkOffset3D){(int32_t)x, (int32_t)y, i->is3d ? (int32_t)z : 0}; *e = (VkExtent3D){rw, rh, i->is3d ? n : 1};
    return 1;
}
static int whole(const img *i, sublevel s, const NVNcopyRegion *r) {
    return i->levels == 1 && !s.layer && !r->xoffset && !r->yoffset && !r->zoffset && (uint32_t)r->width >= i->w && (uint32_t)r->height >= i->h_ && (uint32_t)(r->depth > 0 ? r->depth : 1) >= (i->is3d ? i->dep : i->layers);
}
#include "pads.inc"
static void copy_buf_img(const p_copy_b2t *c, uint32_t size, int up) {
    if (!c->tex) return;
    const nvn_texdesc *d = &c->tex->d; int bw, bh, bpb = nvn_fmt_bpb(d->format, &bw, &bh); const p_copy_strides *cs = copy_strides(c, size); if (!bpb) return;
    uint64_t wb = (uint64_t)((c->r.width + bw - 1) / bw) * (uint64_t)bpb, rows = (uint64_t)((c->r.height + bh - 1) / bh), row = cs && cs->row ? (uint64_t)cs->row : wb, im = cs && cs->image ? (uint64_t)cs->image : row * rows, nz = c->r.depth > 0 ? (uint64_t)c->r.depth : 1;
    sublevel s = sub_of(&c->view, c->has_view); img *i = img_of(c->tex, 0); if (!i) return; if (!up) i->ur_used = 1;
    if (i->asp == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) { RED_FEW(4, "copy between a buffer and a depth-stencil texture: not supported yet"); N.skipped++; return; }
    VkBufferImageCopy r = {0}; if (!region(i, s, &c->r, &r.imageSubresource, &r.imageOffset, &r.imageExtent, up ? "buffer to texture" : "texture to buffer")) return;
    uint64_t need = im * (nz - 1) + row * (rows - 1) + wb, off = 0, left = 0; VkBuffer buf; const uint8_t *snap = NULL; int found;
    if (up && (c->flags & DM_COPY_SNAPSHOT)) { if (!cs || im * nz > size - (8 + COPY_STRIDES_OFF + sizeof *cs)) die("[vk] staged texture copy of the wrong size"); snap = (const uint8_t *)(cs + 1); found = 1; }
    else { found = addr_find(c->src, &buf, &off, &left) && left >= need; if (!found) { RED_FEW(8, "texture copy: buffer %#llx+%#llx lies in no pool", (unsigned long long)c->src, (unsigned long long)need); return; } }
    if (i->bcx) {   // a texture converted from BC: in by way of the processor. Out: only the self-test reads one, as it is stored
        uint32_t w = r.imageExtent.width, h = r.imageExtent.height; uint64_t one = bcx_size(d->format, w, h); if (!up) { static int t = -1; if (t < 0) t = getenv("DM_VK_TEST") != NULL; if (t && !(off & 3)) { r.bufferOffset = off; vkCmdCopyImageToBuffer(xfer(), i->h, VK_IMAGE_LAYOUT_GENERAL, buf, 1, &r); } else { RED_FEW(4, "a copy out of a texture converted from BC"); N.skipped++; } return; }
        VkBuffer sb; uint64_t so; uint8_t *p = stage_take(one * nz, &sb, &so); const uint8_t *from = snap ? snap : (const uint8_t *)(uintptr_t)c->src; for (uint64_t z = 0; z < nz; z++) bcx_rows(d->format, from + z * im, row, w, h, 0, (h + 3) / 4, p + z * one);
        r.bufferOffset = so; vkCmdCopyBufferToImage(xfer(), sb, i->h, VK_IMAGE_LAYOUT_GENERAL, 1, &r); i->gpu = 1; i->clr = 0; N.b2t++; if (whole(i, s, &c->r) && pads_size(i)) pads_seen(i, from, row); return; }
    // Vulkan takes strides in whole blocks and rows, and an offset that is a multiple of the block
    int direct = !snap && !(row % (uint64_t)bpb) && !(im % row) && !(off % (uint64_t)bpb) && !(off & 3);
    if (direct) {
        r.bufferOffset = off; r.bufferRowLength = (uint32_t)(row / (uint64_t)bpb) * (uint32_t)bw; r.bufferImageHeight = (uint32_t)(im / row) * (uint32_t)bh;
        if (up) vkCmdCopyBufferToImage(xfer(), buf, i->h, VK_IMAGE_LAYOUT_GENERAL, 1, &r); else vkCmdCopyImageToBuffer(xfer(), i->h, VK_IMAGE_LAYOUT_GENERAL, buf, 1, &r);
    } else if (up && snap) {
        VkBuffer sb; uint64_t so; uint8_t *p = stage_take(wb * rows * nz, &sb, &so); for (uint64_t z = 0; z < nz; z++) for (uint64_t y = 0; y < rows; y++) memcpy(p + (z * rows + y) * wb, snap + z * im + y * row, wb);
        r.bufferOffset = so; vkCmdCopyBufferToImage(xfer(), sb, i->h, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
    } else {   // rows moved one by one through a tight copy on the GPU
        VkBuffer sb; uint64_t so; stage_take(wb * rows * nz, &sb, &so); VkBufferCopy *rc = malloc((size_t)(rows * nz) * sizeof *rc); if (!rc) die("[vk] memory");
        for (uint64_t z = 0; z < nz; z++) for (uint64_t y = 0; y < rows; y++) { uint64_t g = off + z * im + y * row, t = so + (z * rows + y) * wb; rc[z * rows + y] = up ? (VkBufferCopy){g, t, wb} : (VkBufferCopy){t, g, wb}; }
        r.bufferOffset = so;
        if (up) { vkCmdCopyBuffer(xfer(), buf, sb, (uint32_t)(rows * nz), rc); vkCmdCopyBufferToImage(xfer(), sb, i->h, VK_IMAGE_LAYOUT_GENERAL, 1, &r); }
        else { vkCmdCopyImageToBuffer(xfer(), i->h, VK_IMAGE_LAYOUT_GENERAL, sb, 1, &r); vkCmdCopyBuffer(xfer(), sb, buf, (uint32_t)(rows * nz), rc); }
        free(rc);
    }
    if (up) { i->gpu = 1; i->clr = 0; N.b2t++; if (whole(i, s, &c->r) && pads_size(i)) pads_seen(i, snap ? snap : (const uint8_t *)(uintptr_t)c->src, row); } else N.t2b++;
}
static void copy_img_img(const p_copy_t2t *c) {
    if (!c->src || !c->dst) return;
    sublevel ss = sub_of(&c->sv, c->has_sv), ds = sub_of(&c->dv, c->has_dv); img *s = img_of(c->src, 0), *d = img_of(c->dst, 0); if (!s || !d) return; s->ur_used = 1;
    VkImageSubresourceLayers sl, dl; VkOffset3D so, dO; VkExtent3D se, de; if (!region(s, ss, &c->sr, &sl, &so, &se, "texture copy, source") || !region(d, ds, &c->dr, &dl, &dO, &de, "texture copy, destination")) return;
    if (s->bcx != d->bcx) { RED_FEW(4, "a copy between formats %#x and %#x, one of them converted from BC", c->src->d.format, c->dst->d.format); N.skipped++; return; }
    N.t2t++; d->gpu = 1; d->clr = 0; int bw, bh, sb = nvn_fmt_bpb(c->src->d.format, &bw, &bh), db = nvn_fmt_bpb(c->dst->d.format, NULL, NULL);
    if ((c->flags & DM_COPY_RESOLVE) || s->ms != d->ms) { VkImageResolve r = {sl, so, dl, dO, se}; vkCmdResolveImage(xfer(), s->h, VK_IMAGE_LAYOUT_GENERAL, d->h, VK_IMAGE_LAYOUT_GENERAL, 1, &r); return; }
    int mirror = c->flags & (NVN_COPY_FLAGS_MIRROR_X_BIT | NVN_COPY_FLAGS_MIRROR_Y_BIT | NVN_COPY_FLAGS_MIRROR_Z_BIT), same = c->sr.width == c->dr.width && c->sr.height == c->dr.height;
    if (!mirror && sb == db && s->asp == d->asp && (same || bw > 1)) { VkImageCopy r = {sl, so, dl, dO, se}; vkCmdCopyImage(xfer(), s->h, VK_IMAGE_LAYOUT_GENERAL, d->h, VK_IMAGE_LAYOUT_GENERAL, 1, &r); return; }
    if (s->asp != d->asp) { RED_FEW(4, "texture copy between formats %#x and %#x: not supported yet", c->src->d.format, c->dst->d.format); N.skipped++; return; }
    VkImageBlit b = {sl, {so, {so.x + (int32_t)se.width, so.y + (int32_t)se.height, so.z + (int32_t)se.depth}}, dl, {dO, {dO.x + (int32_t)de.width, dO.y + (int32_t)de.height, dO.z + (int32_t)de.depth}}};
#define FLIP(m) do { int32_t t_ = b.srcOffsets[0].m; b.srcOffsets[0].m = b.srcOffsets[1].m; b.srcOffsets[1].m = t_; } while (0)
    if (c->flags & NVN_COPY_FLAGS_MIRROR_X_BIT) FLIP(x);
    if (c->flags & NVN_COPY_FLAGS_MIRROR_Y_BIT) FLIP(y);
    vkCmdBlitImage(xfer(), s->h, VK_IMAGE_LAYOUT_GENERAL, d->h, VK_IMAGE_LAYOUT_GENERAL, 1, &b, (c->flags & NVN_COPY_FLAGS_LINEAR_FILTER_BIT) && s->asp == VK_IMAGE_ASPECT_COLOR_BIT ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
}
// A region of an image the GPU wrote, for the CPU, after all the GPU was given so far. Any thread; g_img_mu held, so that the image stays. 0 = not possible
static int img_read(img *i, unsigned level, unsigned layer0, const NVNcopyRegion *r, uint8_t *dst, size_t row, size_t im) {
    static VkCommandPool cp; static VkCommandBuffer cb; static VkFence fe; static VkBuffer buf; static VkDeviceMemory mem; static uint8_t *p; static uint64_t cap;   // under g_img_mu
    int bw, bh, bpb = nvn_fmt_bpb(i->k.d.format, &bw, &bh); if (bpb < 1 || i->bcx || i->ms != VK_SAMPLE_COUNT_1_BIT || level >= i->levels || i->asp == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) return 0;
    uint32_t w = lv(i->w, level), h = lv(i->h_, level), nz = r->depth > 0 ? (uint32_t)r->depth : 1, z = layer0 + (uint32_t)r->zoffset, rw = (uint32_t)r->width, rh = (uint32_t)r->height;
    if (r->xoffset < 0 || r->yoffset < 0 || r->zoffset < 0 || (uint32_t)r->xoffset + rw > w || (uint32_t)r->yoffset + rh > h || z + nz > (i->is3d ? lv(i->dep, level) : i->layers)) return 0;
    uint64_t wb = (uint64_t)(rw + (uint32_t)bw - 1) / (uint32_t)bw * (uint32_t)bpb, rows = (rh + (uint32_t)bh - 1) / (uint32_t)bh, n = wb * rows * nz;
    if (!cp) { VkCommandPoolCreateInfo pc = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = g_qfam}; CK(vkCreateCommandPool(g_dev, &pc, NULL, &cp)); VkFenceCreateInfo fc = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; CK(vkCreateFence(g_dev, &fc, NULL, &fe));
        VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .commandBufferCount = 1}; CK(vkAllocateCommandBuffers(g_dev, &ca, &cb)); }
    if (n > cap) { if (buf) { vkDestroyBuffer(g_dev, buf, NULL); vkFreeMemory(g_dev, mem, NULL); } cap = n < 1 << 20 ? 1 << 20 : n; VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = cap, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT}; CK(vkCreateBuffer(g_dev, &bc, NULL, &buf));
        VkMemoryRequirements mr; vkGetBufferMemoryRequirements(g_dev, buf, &mr); VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT)};
        CK(vkAllocateMemory(g_dev, &ma, NULL, &mem)); CK(vkBindBufferMemory(g_dev, buf, mem, 0)); CK(vkMapMemory(g_dev, mem, 0, VK_WHOLE_SIZE, 0, (void **)&p)); }
    CK(vkResetCommandPool(g_dev, cp, 0)); VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT}; CK(DIRECT(vkBeginCommandBuffer)(cb, &bi));
    VkMemoryBarrier2 mb[2] = {{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, .dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT},
        {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT, .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT}};
    VkDependencyInfo di = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb[0]}; DIRECT(vkCmdPipelineBarrier2)(cb, &di);
    VkBufferImageCopy c = {.imageSubresource = {i->asp, level, i->is3d ? 0 : z, i->is3d ? 1 : nz}, .imageOffset = {r->xoffset, r->yoffset, i->is3d ? (int32_t)z : 0}, .imageExtent = {rw, rh, i->is3d ? nz : 1}}; i->ur_used = 1; DIRECT(vkCmdCopyImageToBuffer)(cb, i->h, VK_IMAGE_LAYOUT_GENERAL, buf, 1, &c);
    di.pMemoryBarriers = &mb[1]; DIRECT(vkCmdPipelineBarrier2)(cb, &di); CK(DIRECT(vkEndCommandBuffer)(cb)); VkCommandBufferSubmitInfo cs = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = cb}; VkSubmitInfo2 si = {VK_STRUCTURE_TYPE_SUBMIT_INFO_2, .commandBufferInfoCount = 1, .pCommandBufferInfos = &cs};
    sp_submitted(atomic_load(&g_fence)); pthread_mutex_lock(&g_qmu); CK(vkQueueSubmit2(g_q, 1, &si, fe)); pthread_mutex_unlock(&g_qmu); CK(vkWaitForFences(g_dev, 1, &fe, 1, UINT64_MAX)); CK(vkResetFences(g_dev, 1, &fe));
    for (uint32_t k = 0; k < nz; k++) for (uint64_t y = 0; y < rows; y++) memcpy(dst + k * im + y * row, p + (k * rows + y) * wb, wb);
    return 1;
}
// The bytes of a texture for a CPU read: the image's when the GPU wrote it, else its storage's
void mtl_read_texels(const tex_t *t, unsigned level, unsigned layer0, const NVNcopyRegion *r, uint8_t *dst, size_t row, size_t im) {
    int bw, bh, bpb = nvn_fmt_bpb(t->d.format, &bw, &bh); img_key k = key_of(t); pthread_mutex_lock(&g_img_mu); img *i = nvn_hm_get(&g_img, &k); int gpu = i && i->gpu && !atomic_load(&i->stale), got = gpu && img_read(i, level, layer0, r, dst, row, im); pthread_mutex_unlock(&g_img_mu);
    if (got) return;
    if (gpu) RED_FEW(8, "the CPU reads texture %llu (format %#x, %d samples), which the GPU wrote: it gets the storage's old bytes", (unsigned long long)t->serial, t->d.format, t->d.samples);
    uint32_t w = (lv(t->d.width, level) + (uint32_t)bw - 1) / (uint32_t)bw * (uint32_t)bpb, h = (lv(t->d.height, level) + (uint32_t)bh - 1) / (uint32_t)bh, is3d = t->d.target == NVN_TEXTURE_TARGET_3D, dz = is3d ? lv(t->d.depth, level) : 1;
    uint8_t *tmp = malloc((size_t)w * h * dz); if (!tmp) return;
    int nz = r->depth > 0 ? r->depth : 1; size_t x = (size_t)(r->xoffset / bw) * (size_t)bpb, wb = (size_t)((r->width + bw - 1) / bw) * (size_t)bpb, rows = (size_t)((r->height + bh - 1) / bh), y0 = (size_t)(r->yoffset / bh);
    for (int z = 0; z < nz; z++) {
        if ((!is3d || !z) && nvn_deswizzle(&t->d, level, is3d ? 0 : layer0 + (unsigned)(r->zoffset + z), t->mem, tmp, w)) break;
        const uint8_t *s = tmp + (is3d ? (size_t)(r->zoffset + z) * w * h : 0); for (size_t y = 0; y < rows && y0 + y < h; y++) if (x + wb <= w) memcpy(dst + (size_t)z * im + y * row, s + (y0 + y) * w + x, wb);
    }
    free(tmp);
}

// ================= Render state =================
typedef struct {
    int nrt; tex_t color[8], depth; view_t cview[8], dview; uint8_t has_color[8], has_cview[8], has_depth, has_dview, no_rt;   // no_rt: the game has set no targets since, see set_rt. The records' textures are copied: the game may reuse its command memory
    p_scissor sc; uint8_t has_sc, has_vp, rc_skip; const prog_t *bst[5], *cprog;   // the programs of the five graphics stages, and compute's
    blend_st blend[8]; color_st cst; chmask_st chmask; ms_st ms; poly_st poly; ds_st ds; uint32_t attr[32]; int nattr; vs_st stream[16]; NVNbufferRange vbuf[16];
    p_bind_buf ubo[NVN_RESOURCE_STAGES][16], ssbo[NVN_RESOURCE_STAGES][16]; uint64_t tex[NVN_RESOURCE_STAGES][256], samp[NVN_RESOURCE_STAGES][128], img[NVN_RESOURCE_STAGES][32];
    int st_vmask[2], st_wmask[2], st_ref[2], vp_origin, depth_clamp, rast_discard, tex_base, samp_base; float vp[1][4], dr[2], blend_color[4]; p_poly_offset po; p_prim_restart restart; uint8_t push[2][DMSH_PUSH_SIZE * DMSH_PUSH_BLOCKS];
} state;
static state S; static uint32_t g_key_gen, g_drv_gen, g_ssbo_gen;   // count changes of what a pipeline's key (draw_key) and the driver's segments (drv_get: c2, c0) are made from; whoever puts another state in place counts too (state_new)
static void state_new(void) { g_key_gen++; g_drv_gen++; g_ssbo_gen++; }
typedef struct qstate { struct qstate *next; uint64_t serial; state s; } qstate; static qstate *g_qs, *g_qcur;   // the state of a queue lasts from one submission to the next
static int g_rp; static VkExtent2D g_rp_size; static uint32_t g_rp_layers; static struct { int n; VkFormat cf[8], df, sf; uint32_t samples; } g_rpf;   // the open pass: its size, its formats
static int g_queue_ll, g_origin_ll;
void mtl_set_origin_lower_left(int on) { g_origin_ll = on != 0; }
void mtl_set_queue_origin_lower_left(int on) { g_queue_ll = on != 0; }
static void state_init(state *s);

void mtl_queue_activate(uint64_t serial) {
    if (g_qcur && g_qcur->serial == serial) return;
    if (g_qcur) g_qcur->s = S;
    qstate *q = g_qs; while (q && q->serial != serial) q = q->next;
    if (!q) { q = calloc(1, sizeof *q); if (!q) die("[vk] memory"); q->serial = serial; state_init(&q->s); q->next = g_qs; g_qs = q; }
    g_qcur = q; S = q->s; state_new();
}
void mtl_queue_forget(uint64_t serial) { for (qstate **p = &g_qs; *p; p = &(*p)->next) if ((*p)->serial == serial) { qstate *q = *p; *p = q->next; if (g_qcur == q) { g_qcur = NULL; state_init(&S); state_new(); } free(q); return; } }
// DM_VK_STEPS=<folder>: when a file "go" appears in it, the next frame's passes and dispatches are written there, each target after each pass as <n>_<what>.raw with a line in steps.txt (look.py shows them)
typedef struct { VkBuffer b; VkDeviceMemory m; uint8_t *p; uint64_t n, at; uint64_t cap; FILE *t; int on, k; struct { uint64_t at, n; char f[64]; } e[4096]; int ne; } steps_t;
static steps_t g_steps; static uint64_t g_step_sh[2]; static int g_step_each;   // g_step_each: DM_VK_STEPDRAW ends the pass before the next draw
static void step_img(img *i, uint32_t level, uint32_t layer, const char *what) {
    if (!i || g_steps.ne >= 4096) return;
    uint32_t w = lv(i->w, level), h = lv(i->h_, level); uint64_t n = (uint64_t)w * h * (i->f >= 107 && i->f <= 109 ? 16 : (i->f >= 91 && i->f <= 97) || (i->f >= 101 && i->f <= 103) ? 8 : 4); if (i->ms > 1) { fprintf(g_steps.t, "%d %s multisampled\n", g_steps.k, what); return; }
    if (g_steps.at + n > g_steps.cap) return;
    VkBufferImageCopy r = {.bufferOffset = g_steps.at, .imageSubresource = {i->asp & VK_IMAGE_ASPECT_DEPTH_BIT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, level, i->is3d ? 0 : layer, 1}, .imageOffset = {0, 0, i->is3d ? (int32_t)layer : 0}, .imageExtent = {w, h, 1}};
    barrier(); vkCmdCopyImageToBuffer(C->cb, i->h, VK_IMAGE_LAYOUT_GENERAL, g_steps.b, 1, &r); g_wrote = 2; typeof(g_steps.e[0]) *e = &g_steps.e[g_steps.ne++]; e->at = g_steps.at; e->n = n; snprintf(e->f, sizeof e->f, "%04d_%s.raw", g_steps.k, what);
    fprintf(g_steps.t, "%d %s %s %u %u %d level %u layer %u of %u image %p shaders %016llx %016llx\n", g_steps.k, e->f, what, w, h, (int)i->f, level, layer, i->layers, (void *)i, (unsigned long long)g_step_sh[0], (unsigned long long)g_step_sh[1]); g_steps.at += n;
}
static void step_frame(void) {   // at a present, outside a submission
    static const char *dir; static int init; if (!init) { init = 1; dir = getenv("DM_VK_STEPS"); } if (!dir || !*dir) return;
    char f[512]; if (g_steps.on) {
        g_steps.on = 0; wait_fence(atomic_load(&g_fence), UINT64_MAX); for (int i = 0; i < g_steps.ne; i++) { snprintf(f, sizeof f, "%s/%s", dir, g_steps.e[i].f); FILE *o = fopen(f, "wb"); if (o) { fwrite(g_steps.p + g_steps.e[i].at, 1, g_steps.e[i].n, o); fclose(o); } }
        fclose(g_steps.t); vkDestroyBuffer(g_dev, g_steps.b, NULL); vkFreeMemory(g_dev, g_steps.m, NULL); VLOG("%d pictures of a frame's steps written", g_steps.ne); return; }
    snprintf(f, sizeof f, "%s/go", dir); if (unlink(f)) return;
    memset(&g_steps, 0, sizeof g_steps); g_steps.cap = 1800ull << 20; VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = g_steps.cap, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT}; CK(vkCreateBuffer(g_dev, &bc, NULL, &g_steps.b));
    VkMemoryRequirements mr; vkGetBufferMemoryRequirements(g_dev, g_steps.b, &mr); VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT)};
    CK(vkAllocateMemory(g_dev, &ma, NULL, &g_steps.m)); CK(vkBindBufferMemory(g_dev, g_steps.b, g_steps.m, 0)); CK(vkMapMemory(g_dev, g_steps.m, 0, VK_WHOLE_SIZE, 0, (void **)&g_steps.p)); snprintf(f, sizeof f, "%s/steps.txt", dir); if ((g_steps.t = fopen(f, "w"))) g_steps.on = 1;
}
static struct { img *i; uint32_t level, layer; } g_rp_im[9]; static int g_rp_nim;
// A pass ends at a game's barrier only when something after it needs what the pass wrote: a draw that reads one of its targets, or a shader of it that wrote to memory. Otherwise the pass goes on over the
// barrier: ending it stores and loads every target. DM_VK_SPLIT=1: every barrier ends it
static int g_split, g_reads_rt, g_reads_vs, g_pass_wrote;   // g_reads_vs: a vertex shader reads a picture drawn since the last whole barrier, 1 in an earlier pass, 2 in this one
static int keep_passes(void) { static int on = -1; if (on < 0) on = getenv("DM_VK_SPLIT") == NULL; return on; }
// Clears of whole targets wait for the pass that follows and become its load operations: a tiled GPU then reads nothing back from memory for them. What ends a pass performs those still waiting
static struct { uint32_t color; VkImageAspectFlags ds; VkClearValue c[8], z; VkExtent2D e; uint32_t n; int part; VkRect2D r; } g_pend;   // part: one colour target, only the rectangle r of it; done first thing in the pass
 static int rp_begin(void);
// A pass for nothing but clears, of pictures that still are what the same clear made them: not needed. Persona clears two layers of its interface (1920 x 1080) each frame and mostly draws nothing into them, 0.4 ms on an
// Adreno 740. Pictures a shader can write as images are left out: such a write is not noted with every use. DM_VK_RECLEAR=1: cleared every time
static int clear_keeps(const img *i) { return i->levels == 1 && i->layers == 1 && !i->is3d && i->ms == VK_SAMPLE_COUNT_1_BIT && i->asp == VK_IMAGE_ASPECT_COLOR_BIT && !(i->usage & VK_IMAGE_USAGE_STORAGE_BIT); }
static uint32_t g_drop, g_cov; static unsigned g_clears_out; unsigned vk_clears_left_out(void) { return g_clears_out; }   // for the self-test
static int clear_again(void) {
    static int off = -1; if (off < 0) { const char *e = getenv("DM_VK_RECLEAR"); off = e && *e == '1'; VLOG("pictures cleared again with nothing drawn in between: %s", off ? "cleared (DM_VK_RECLEAR=1)" : "left as they are (DM_VK_RECLEAR=1: cleared)"); }
    if (off || g_pend.ds || g_pend.part || !g_pend.color || ab_turn_off()) return 0;
    int same = 1; g_rp_opening = 1;   // an upload may be due: it must not end up here again
    for (int k = 0; k < 8 && same; k++) if (g_pend.color >> k & 1) { img *i = k < S.nrt && S.has_color[k] ? img_of(&S.color[k], 0) : NULL; VkFormat f = i ? i->f : 0; if (i && S.has_cview[k] && S.cview[k].set_format) { vfmt x = fmt_vk(S.cview[k].format); if (x.f) f = x.f; }
        same = i && i->clr && clear_keeps(i) && i->clr_f == f && !memcmp(&i->clr_v, &g_pend.c[k].color, sizeof i->clr_v); }
    g_rp_opening = 0; if (!same) return 0;
    g_drop = g_cov = 0; unsigned n = ++g_clears_out; if (n == 1 || !(n % 20000)) VLOG("%u passes left out that would only have cleared pictures again", n); if (plog()) LOG("[vk pass]    cleared already"); return 1;
}
static void clear_pass(void) {   // clears wait and no draw came for them
    if (clear_again()) { memset(&g_pend, 0, sizeof g_pend); return; }
    typeof(g_pend) p = g_pend; if (!rp_begin()) { memset(&g_pend, 0, sizeof g_pend); return; }
    if (!p.ds && !p.part) for (int k = 0; k < S.nrt; k++) if (p.color >> k & 1 && S.has_color[k]) { img *i = img_of(&S.color[k], 0); if (i && clear_keeps(i) && i->w == g_rp_size.width && i->h_ == g_rp_size.height) { i->clr = 1;   // beside a smaller target only a part of it was cleared
        i->clr_v = p.c[k].color; i->clr_f = g_rpf.cf[k]; } }
}
static void rp_end_(int line) { if (g_rp && plog()) LOG("[vk pass] ended by line %d", line); if (!g_rp && (g_pend.color || g_pend.ds) && !g_rp_opening) clear_pass(); if (g_rp) { occ_end(); vkCmdEndRendering(C->cb); time_close(); g_rp = 0; stamp_flush(); g_wrote |= g_pass_wrote ? 2 : 1; g_split = g_pass_wrote = 0; if (g_steps.on) { char s[16]; g_steps.k++; for (int i = 0; i < g_rp_nim; i++) { snprintf(s, sizeof s, "p%d", i); step_img(g_rp_im[i].i, g_rp_im[i].level, g_rp_im[i].layer, s); } } } }
static int g_rt_measure;   // rt_ext asks for the size alone: nothing is drawn, a picture still clear stays so
static VkImageView rt_view(const tex_t *t, const view_t *v, int has, VkExtent2D *e, uint32_t *layers, img **out, VkFormat *fo) {
    img *i = img_of(t, 0); if (!i) return VK_NULL_HANDLE;
    sublevel s = sub_of(v, has); uint32_t all = i->is3d ? lv(i->dep, s.level) : i->layers, nl = has && v->set_layers && v->nlayers ? v->nlayers : all - (s.layer < all ? s.layer : 0); VkFormat f = i->f;   // a 3D texture's slices are layers
    if (has && v->set_format) { vfmt x = fmt_vk(v->format); if (x.f) f = x.f; }
    if (!(i->usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT))) { RED_FEW(4, "format %#x cannot be rendered to", t->d.format); return VK_NULL_HANDLE; }
    view_key k = {.f = f, .type = nl > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D, .level = (uint8_t)s.level, .nlevels = 1, .layer = (uint16_t)s.layer, .nlayers = (uint16_t)nl};
    uint32_t w = lv(i->w, s.level), h = lv(i->h_, s.level); if (w < e->width) e->width = w; if (h < e->height) e->height = h; if (nl < *layers) *layers = nl;
    if (g_steps.on && g_rp_nim < 9) { g_rp_im[g_rp_nim].i = i; g_rp_im[g_rp_nim].level = s.level; g_rp_im[g_rp_nim++].layer = s.layer; if (nl > 1 && g_rp_nim < 9) { g_rp_im[g_rp_nim] = g_rp_im[g_rp_nim - 1]; g_rp_im[g_rp_nim++].layer = s.layer + nl / 2; } }   // of a layered target, the first and the middle one
    i->gpu = 1; if (!g_rt_measure) i->clr = 0; i->rt_pass = g_pass_id; *out = i; VkImageView x = img_view_of(i, k); *fo = x ? f : VK_FORMAT_UNDEFINED; return x;
}
// What the draw that opens a pass promises about it (pass_fit): the depth, the stencil are only read and need not be stored; everything lies in an area smaller than the targets. And the targets
// whose contents the game discarded (bits 0-7, 8 the depth and stencil): nothing to load. DM_VK_WHOLE=1: none of it
enum { RO_D = 1, RO_S = 2, RO_AREA = 4, RO_N = 8 };   // RO_N: no draw of the pass tests depth or stencil, so neither is read into the tiles (VK_EXT_load_store_op_none: what is in memory stays, and a shader may read it). Unreal's lights and copies set a depth they do not use
#define LOAD_OP_NONE_ ((VkAttachmentLoadOp)1000400000)
 static struct { int ro; VkRect2D a; } g_fit, g_rpo; static uint32_t g_drop; static uint64_t g_rp_sig;
// Unreal's dynamic resolution keeps its targets and draws into a corner of them through a smaller viewport, with no scissor: the hall in Tartarus is 669 x 378 in targets of 1344 x 756, and each pass read and wrote four
// times the pixels it drew. Triangles are cut off at the viewport, so it bounds a pass that starts without a clear as a scissor does. g_cvp: the first draw covers that part whole, which is then not loaded (g_cva: exactly
// it). A pass that starts with a clear keeps its whole area: the rest has to be cleared too, and that was slower (2026-12-21). DM_VK_VPAREA=0: scissors only
static int whole_passes(void); static int g_cvp; static VkRect2D g_cva; static int vp_area(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_VPAREA"); on = !(e && *e == '0') && !whole_passes(); VLOG("a pass covers %s (DM_VK_VPAREA)", on ? "its viewport" : "its scissor"); } return on; }
static uint32_t g_cov; static int cover_test(void);   // g_cov: the targets of g_drop a whole-target draw covers (vk_cover.inc)
static int whole_passes(void) { static int on = -1; if (on < 0) on = getenv("DM_VK_WHOLE") != NULL; return on; }
static struct { uint64_t sig; int need; } g_need[1024];   // passes that broke a promise, by their targets' formats and first shaders: they open as they should have the next time
static int *need_of(uint64_t sig) { typeof(g_need[0]) *e = &g_need[(sig ^ sig >> 20 ^ sig >> 40) & 1023]; if (e->sig != sig) { e->sig = sig; e->need = 0; } return &e->need; }
// A render pass over the current targets, stored and loaded but for what the above says and those just cleared
static int gather_hits(const tex_t *t, int write);
#include "unread.inc"
static int rp_open(void) {
    { int hit = 0; for (int k = 0; k < S.nrt; k++) if (S.has_color[k]) hit |= gather_hits(&S.color[k], 1); if (S.has_depth) hit |= gather_hits(&S.depth, (g_fit.ro & (RO_D | RO_S)) != (RO_D | RO_S) || g_pend.ds || g_drop >> 8); if (hit) gather_flush(); }   // a depth the pass only reads may stay read by the gathered draws
    g_pass_id++;
    VkRenderingAttachmentInfo ca[8], da = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}, sa; VkExtent2D e = {~0u, ~0u}; uint32_t layers = ~0u; int any = 0, hd = 0, hs = 0; img *im; VkFormat f; memset(&g_rpf, 0, sizeof g_rpf); g_rpf.n = S.nrt; memset(UR.i, 0, sizeof UR.i);
    for (int k = 0; k < S.nrt; k++) { ca[k] = (VkRenderingAttachmentInfo){VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageLayout = VK_IMAGE_LAYOUT_GENERAL, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD, .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
        if (S.has_color[k]) { ca[k].imageView = rt_view(&S.color[k], &S.cview[k], S.has_cview[k], &e, &layers, &im, &g_rpf.cf[k]); if (ca[k].imageView) { any = 1; g_rpf.samples = im->ms; UR.i[k] = im; } } }
    if (S.has_depth) { da.imageLayout = VK_IMAGE_LAYOUT_GENERAL; da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; da.storeOp = VK_ATTACHMENT_STORE_OP_STORE; da.imageView = rt_view(&S.depth, &S.dview, S.has_dview, &e, &layers, &im, &f);
        if (da.imageView) { hd = (im->asp & VK_IMAGE_ASPECT_DEPTH_BIT) != 0; hs = (im->asp & VK_IMAGE_ASPECT_STENCIL_BIT) != 0; g_rpf.samples = im->ms; if (hd) g_rpf.df = f; if (hs) g_rpf.sf = f; UR.i[8] = im; } }
    if (!any && !hd && !hs) return 0;
    typeof(g_pend) pc = g_pend; if (pc.part) { g_pend.color = 0; if (g_fit.ro & RO_AREA && (pc.r.offset.x < g_fit.a.offset.x || pc.r.offset.y < g_fit.a.offset.y || pc.r.offset.x + pc.r.extent.width > g_fit.a.offset.x + g_fit.a.extent.width || pc.r.offset.y + pc.r.extent.height > g_fit.a.offset.y + g_fit.a.extent.height)) g_fit.ro &= ~RO_AREA; }
    if (g_cvp && (!(g_fit.ro & RO_AREA) || g_pend.color || g_pend.ds || g_fit.a.offset.x + g_fit.a.extent.width > e.width || g_fit.a.offset.y + g_fit.a.extent.height > e.height)) { g_cvp = 0; g_drop &= ~g_cov; }   // only a part is covered, and the pass is larger
    for (int k = 0; k < S.nrt; k++) if (g_pend.color >> k & 1) { ca[k].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; ca[k].clearValue = g_pend.c[k]; }
    sa = da; if (g_pend.ds & VK_IMAGE_ASPECT_DEPTH_BIT) { da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; da.clearValue = g_pend.z; } if (g_pend.ds & VK_IMAGE_ASPECT_STENCIL_BIT) { sa.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; sa.clearValue = g_pend.z; }
    for (int k = 0; k < S.nrt; k++) if (g_drop >> k & 1 && ca[k].loadOp == VK_ATTACHMENT_LOAD_OP_LOAD) ca[k].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    for (int k = 0; k < S.nrt; k++) if (ca[k].loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE && cover_test()) { ca[k].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; ca[k].clearValue.color = (VkClearColorValue){{1, 0, 1, 1}}; }   // the self-test: a pixel the draw missed shows, and one read after the game discarded it
    if (g_drop >> 8 & 1) { if (da.loadOp == VK_ATTACHMENT_LOAD_OP_LOAD) da.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; if (sa.loadOp == VK_ATTACHMENT_LOAD_OP_LOAD) sa.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; }
    VkRect2D area = {{0, 0}, e}; if (g_pend.color || g_pend.ds || (g_drop && !g_cvp)) g_fit.ro &= ~RO_AREA; if ((g_pend.ds & VK_IMAGE_ASPECT_DEPTH_BIT) || g_drop >> 8) g_fit.ro &= ~RO_D; if ((g_pend.ds & VK_IMAGE_ASPECT_STENCIL_BIT) || g_drop >> 8) g_fit.ro &= ~RO_S;
    if (g_fit.ro & RO_AREA) { if (g_fit.a.offset.x + g_fit.a.extent.width > e.width || g_fit.a.offset.y + g_fit.a.extent.height > e.height) g_fit.ro &= ~RO_AREA; else area = g_fit.a; }
    if (g_fit.ro & RO_N && ((g_fit.ro & (RO_D | RO_S)) != (RO_D | RO_S) || da.loadOp != VK_ATTACHMENT_LOAD_OP_LOAD || sa.loadOp != VK_ATTACHMENT_LOAD_OP_LOAD || !(hd || hs))) g_fit.ro &= ~RO_N;
    if (g_fit.ro & RO_N) { da.loadOp = sa.loadOp = LOAD_OP_NONE_; N.zfree++; }
    if (g_fit.ro & RO_D) da.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
    if (g_fit.ro & RO_S) sa.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
    g_rpo.ro = g_fit.ro; g_rpo.a = area; g_fit.ro = 0; g_drop = g_cov = 0; if (g_rpo.ro & RO_AREA) N.areas++; if (g_cvp) N.vpcov++; g_cvp = 0;
    memset(&g_pend, 0, sizeof g_pend); VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = area, .layerCount = layers, .colorAttachmentCount = (uint32_t)S.nrt, .pColorAttachments = ca, .pDepthAttachment = hd ? &da : NULL, .pStencilAttachment = hs ? &sa : NULL};
    if (unread_on()) unread_open(ca, hd || hs ? &da : NULL, area, e);
    barrier(); occ_pass(); g_time_aw = area.extent.width; g_time_ah = area.extent.height; time_open(0, e.width, e.height, (uint32_t)S.nrt | (hd ? 64u : 0)); vkCmdBeginRendering(C->cb, &ri); if (plog()) LOG("[vk pass] %ux%u, %d targets, first at %p, loads %d%d", e.width, e.height, S.nrt, S.nrt && S.has_color[0] ? (void *)S.color[0].mem : NULL, S.nrt ? (int)ca[0].loadOp : 9, hd ? (int)da.loadOp : 9); g_rp = 1; g_rp_size = e; g_rp_layers = layers;
    if (pc.part) { VkClearAttachment a = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)__builtin_ctz(pc.color), pc.c[__builtin_ctz(pc.color)]}; VkClearRect cr = {pc.r, 0, layers}; vkCmdClearAttachments(C->cb, 1, &a, 1, &cr); }
    return 1;
}
static int rp_begin(void) {
    if (g_rp) return 1;
    g_rp_nim = 0; g_rp_opening = 1; int r = rp_open(); g_rp_opening = 0; return r;
}
static VkImageAspectFlags stencil_writes(void) {
    if (!S.ds.st || !((S.st_wmask[0] | S.st_wmask[1]) & 255)) return 0;
    const int o[6] = {S.ds.fail_f, S.ds.zpass_f, S.ds.zfail_f, S.ds.fail_b, S.ds.zpass_b, S.ds.zfail_b}; for (int i = 0; i < 6; i++) if (o[i] > 1) return 1;
    return 0;
}
static int tex_ext(const tex_t *t, const view_t *v, int has, VkExtent2D *e);
static void pass_fit(uint64_t a, uint64_t b, int tri) {   // tri: triangles, filled: nothing outside the viewport
      // before a draw with these shaders opens its pass or goes on in the open one
    if (whole_passes()) return;
    int w = S.has_depth ? (S.ds.dt && S.ds.dw ? RO_D : 0) | (stencil_writes() ? RO_S : 0) | (S.ds.dt || S.ds.st ? RO_N : 0) : 0; int64_t x0 = S.sc.x, y0 = S.sc.y, x1 = x0 + S.sc.w, y1 = y0 + S.sc.h; int sc = S.has_sc && !S.rast_discard;
    if (tri && S.has_vp && !S.rast_discard && vp_area()) { float l = S.vp[0][0], t = S.vp[0][1], r = l + S.vp[0][2], m = t + S.vp[0][3]; if (r < l) { float q = l; l = r; r = q; } if (m < t) { float q = t; t = m; m = q; }
        if (l > -32768 && t > -32768 && r < 65536 && m < 65536) { int64_t q0 = (int64_t)floorf(l), q1 = (int64_t)floorf(t), q2 = (int64_t)ceilf(r), q3 = (int64_t)ceilf(m); if (!sc) x0 = q0, y0 = q1, x1 = q2, y1 = q3; else { if (q0 > x0) x0 = q0; if (q1 > y0) y0 = q1; if (q2 < x1) x1 = q2; if (q3 < y1) y1 = q3; } sc = 1; } }
    if (g_rp) {
        int bad = g_rpo.ro & w; if (g_rpo.ro & RO_AREA && (!sc || (x1 > x0 && y1 > y0 && (x0 < g_rpo.a.offset.x || y0 < g_rpo.a.offset.y || x1 > (int64_t)g_rpo.a.offset.x + g_rpo.a.extent.width || y1 > (int64_t)g_rpo.a.offset.y + g_rpo.a.extent.height)))) bad |= RO_AREA;
        if (!bad) return;
        *need_of(g_rp_sig) |= bad; rp_end();
    }
    g_rp_sig = (a ^ b * 0x9E3779B97F4A7C15ull) + (uint64_t)S.nrt * 0xD6E8FEB86659FD93ull + (uint64_t)S.has_depth + (S.nrt && S.has_color[0] ? (uint64_t)S.color[0].d.format << 8 ^ (uint64_t)S.color[0].d.width << 20 : 0); if (!g_rp_sig) g_rp_sig = 1;
    int need = *need_of(g_rp_sig) | w; g_fit.ro = S.has_depth ? (RO_D | RO_S | (g_load_none ? RO_N : 0)) & ~need : 0;
    if (!(need & RO_AREA) && sc) {   // by 32 pixels, the steps in which tiles are laid out; only where it saves a third
        VkExtent2D e = {~0u, ~0u}; int any = 0; for (int k = 0; k < S.nrt; k++) if (S.has_color[k]) any |= tex_ext(&S.color[k], &S.cview[k], S.has_cview[k], &e); if (S.has_depth) any |= tex_ext(&S.depth, &S.dview, S.has_dview, &e);
        if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; x0 &= ~31ll; y0 &= ~31ll; x1 = (x1 + 31) & ~31ll; y1 = (y1 + 31) & ~31ll; if (x1 > e.width) x1 = e.width; if (y1 > e.height) y1 = e.height;
        if (any && x1 > x0 && y1 > y0 && (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0) * 3 < (uint64_t)e.width * e.height * 2) { g_fit.ro |= RO_AREA; g_fit.a = g_cvp ? g_cva : (VkRect2D){{(int32_t)x0, (int32_t)y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}}; }
    }
}
static int tex_ext(const tex_t *t, const view_t *v, int has, VkExtent2D *e) { img *i = img_of(t, 0); if (!i) return 0; sublevel s = sub_of(v, has); uint32_t w = lv(i->w, s.level), h = lv(i->h_, s.level); if (w < e->width) e->width = w; if (h < e->height) e->height = h; return 1; }
static int same_tex(const tex_t *a, const view_t *av, int ah, const tex_t *b, const view_t *bv, int bh) { return !memcmp(a, b, sizeof *a) && ah == bh && (!ah || !memcmp(av, bv, sizeof *av)); }
static int same_rt(const p_set_rt *r) {   // the targets that are set already
    if (r->n != S.nrt || (r->depth != NULL) != (S.has_depth != 0)) return 0;
    for (int i = 0; i < r->n && i < 8; i++) if ((r->color[i] != NULL) != (S.has_color[i] != 0) || (r->color[i] && (memcmp(r->color[i], &S.color[i], sizeof S.color[i]) || r->has_cview[i] != S.has_cview[i] || (r->has_cview[i] && memcmp(&r->cview[i], &S.cview[i], sizeof S.cview[i]))))) return 0;
    return !r->depth || (!memcmp(r->depth, &S.depth, sizeof S.depth) && r->has_dview == S.has_dview && (!r->has_dview || !memcmp(&r->dview, &S.dview, sizeof S.dview)));
}
static VkExtent2D rt_ext(uint32_t *n, int *any) {   // the size and the layers of a pass over the targets that are set
    VkExtent2D e = {~0u, ~0u}; img *im; VkFormat f; *n = ~0u; *any = 0; g_rp_opening = g_rt_measure = 1;   // a copy rt_view makes goes before the clears that wait already
    for (int k = 0; k < S.nrt; k++) if (S.has_color[k] && rt_view(&S.color[k], &S.cview[k], S.has_cview[k], &e, n, &im, &f)) *any = 1;
    if (S.has_depth && rt_view(&S.depth, &S.dview, S.has_dview, &e, n, &im, &f)) *any = 1;
    g_rp_opening = g_rt_measure = 0; return e;
}
// Gathered passes. Unreal draws each light into the two small volumes that light translucent things, in two passes of their own between the light's other passes: 18 passes of 32 x 32 x 32 for 9 lights,
// each stored and loaded whole, each a break in the GPU's work. Their draws go into a command list of their own per pair of targets (a secondary one), and all of a pair's draws run as one pass when
// something needs them: before a pass over those targets or over a picture the draws read, a draw or dispatch that reads them, any copy or update (they may change what the draws read), the end of the
// submission. The draws do not count for occlusion queries. DM_VK_GATHER=0: off
typedef struct { img *t[2]; tex_t tex[2]; view_t vw[2]; uint8_t hv[2]; VkImageView v[2]; VkFormat f[2]; VkExtent2D e; uint32_t layers; VkCommandBuffer cb; VkPipeline bound; int draws; } gather_t;
static gather_t g_gat[4]; static int g_ngat, g_gathering, g_ghit; static img *g_gread[64]; static int g_ngread;   // g_gread: what the gathered draws read; g_ghit: a shader about to be bound reads a gathered target
static VkCommandBuffer g_gprim; static VkPipeline g_gprim_bound; static struct { VkExtent2D size; uint32_t layers; typeof(g_rpf) f; } g_gsave;
static int gather_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_GATHER"); on = !(e && *e == '0'); } return on; }
static int gather_hits(const tex_t *t, int write) {
    if (!g_ngat) return 0; img *i = img_of(t, 0); if (!i) return 0;
    for (int g = 0; g < g_ngat; g++) if (g_gat[g].t[0] == i || g_gat[g].t[1] == i) return 1;
    for (int k = 0; write && k < g_ngread; k++) if (g_gread[k] == i) { if (plog()) LOG("[vk pass]    gathered draws read a target of this pass (%ux%u)", i->w, i->h_); return 1; }
    return 0;
}
static img *g_rds[48]; static int g_nrds;   // the images this draw's shaders read, for cover_targets; more than fit: any
static void gather_note(img *i) {   // reg_view: an image a shader reads
    if (!i) return; i->ur_used = 1;
    if (g_nrds < 48) g_rds[g_nrds++] = i; else g_nrds = 49;
    for (int g = 0; g < g_ngat; g++) if (g_gat[g].t[0] == i || g_gat[g].t[1] == i) g_ghit = 1;
    if (g_gathering) { for (int k = 0; k < g_ngread; k++) if (g_gread[k] == i) return; if (g_ngread < 64) g_gread[g_ngread++] = i; else g_ghit = 1; }   // a draw that may be gathered: what it reads
}
static void gather_flush(void) {   // outside a pass
    if (!g_ngat || g_gathering) return;
    int n = g_ngat; g_ngat = 0; g_ngread = 0;
    for (int g = 0; g < n; g++) { gather_t *x = &g_gat[g]; CK(vkEndCommandBuffer(x->cb));
        VkRenderingAttachmentInfo ca[2]; for (int k = 0; k < 2; k++) ca[k] = (VkRenderingAttachmentInfo){VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = x->v[k], .imageLayout = VK_IMAGE_LAYOUT_GENERAL, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD, .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
        VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO, .flags = VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT, .renderArea = {{0, 0}, x->e}, .layerCount = x->layers, .colorAttachmentCount = 2, .pColorAttachments = ca};
        g_pass_id++; barrier(); time_open(0, x->e.width, x->e.height, 2); vkCmdBeginRendering(C->cb, &ri); vkCmdExecuteCommands(C->cb, 1, &x->cb); C->bound = VK_NULL_HANDLE; dy_forget(); vkCmdEndRendering(C->cb); time_close();
        if (plog()) LOG("[vk pass] %ux%u, 2 targets gathered, %d draws", x->e.width, x->e.height, x->draws);
        static int told; if (!told++) VLOG("gathered passes in use: the first had %d draws", x->draws);
        x->t[0]->rt_pass = x->t[1]->rt_pass = g_pass_id; g_wrote |= 1; }
    g_whole = 1;   // a vertex shader may read them: their passes were not known when its draw was looked at
}
// A draw over two volumes and nothing else: into their gathered list (1), its state set up as for a pass. gather_close after it
static int gather_open(int writes_mem) {
    g_gathering = 0; if (!gather_on() || !keep_passes() || whole_passes() || g_steps.on || g_rp || writes_mem || S.nrt != 2 || !S.has_color[0] || !S.has_color[1] || S.has_depth || g_pend.color || g_pend.ds || g_drop) return 0;
    img *i0 = img_of(&S.color[0], 0), *i1 = img_of(&S.color[1], 0); if (!i0 || !i1 || !i0->is3d || !i1->is3d || i0->w > 64 || i1->w > 64 || i0->ms > 1 || i1->ms > 1) return 0;
    for (int k = 0; k < g_ngread; k++) if (g_gread[k] == i0 || g_gread[k] == i1) return 0;
    int g = 0; while (g < g_ngat && !(same_tex(&g_gat[g].tex[0], &g_gat[g].vw[0], g_gat[g].hv[0], &S.color[0], &S.cview[0], S.has_cview[0]) && same_tex(&g_gat[g].tex[1], &g_gat[g].vw[1], g_gat[g].hv[1], &S.color[1], &S.cview[1], S.has_cview[1]))) g++;
    if (g == g_ngat) {
        for (int h = 0; h < g_ngat; h++) for (int k = 0; k < 2; k++) if (g_gat[h].t[k] == i0 || g_gat[h].t[k] == i1) return 0;   // the same pictures in other views: not here
        if (g_ngat == 4 || g_gsec_used == 8) return 0;
        gather_t *x = &g_gat[g]; memset(x, 0, sizeof *x); x->e = (VkExtent2D){~0u, ~0u}; x->layers = ~0u; uint64_t keep[2] = {i0->rt_pass, i1->rt_pass};
        for (int k = 0; k < 2; k++) { x->tex[k] = S.color[k]; x->vw[k] = S.cview[k]; x->hv[k] = S.has_cview[k]; x->v[k] = rt_view(&S.color[k], &S.cview[k], S.has_cview[k], &x->e, &x->layers, &x->t[k], &x->f[k]); }
        i0->rt_pass = keep[0]; i1->rt_pass = keep[1]; if (!x->v[0] || !x->v[1] || x->t[0] != i0 || x->t[1] != i1) return 0;
        int c = (int)(C - g_sub); if (!g_gsec[c][g_gsec_used]) { VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = C->pool, .level = VK_COMMAND_BUFFER_LEVEL_SECONDARY, .commandBufferCount = 1}; sp_drain(); CK(vkAllocateCommandBuffers(g_dev, &ca, &g_gsec[c][g_gsec_used])); }
        x->cb = g_gsec[c][g_gsec_used++];
        VkCommandBufferInheritanceRenderingInfo ir = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO, .colorAttachmentCount = 2, .pColorAttachmentFormats = x->f, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        VkCommandBufferInheritanceInfo ii = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO, &ir}; VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT, .pInheritanceInfo = &ii};
        CK(vkBeginCommandBuffer(x->cb, &bi)); g_ngat++;
    }
    gather_t *x = &g_gat[g]; x->draws++;
    g_gsave.size = g_rp_size; g_gsave.layers = g_rp_layers; g_gsave.f = g_rpf; memset(&g_rpf, 0, sizeof g_rpf); g_rpf.n = 2; g_rpf.cf[0] = x->f[0]; g_rpf.cf[1] = x->f[1]; g_rpf.samples = 1; g_rp_size = x->e; g_rp_layers = x->layers;
    g_gprim = C->cb; g_gprim_bound = C->bound; C->cb = x->cb; C->bound = x->bound; g_gathering = 1; return 1;
}
static void gather_close(void) {
    if (!g_gathering) return;
    for (int g = 0; g < g_ngat; g++) if (g_gat[g].cb == C->cb) g_gat[g].bound = C->bound;
    C->cb = g_gprim; C->bound = g_gprim_bound; g_gathering = 0; g_rp_size = g_gsave.size; g_rp_layers = g_gsave.layers; g_rpf = g_gsave.f;
}
// New targets. Clears that wait move along to them when they are the same pictures there (Unreal clears a target alone, then sets it again with the depth); the others are done now
static void rt_take(const p_set_rt *r);
static void set_rt_now(const p_set_rt *r) {
    static struct { int nrt; tex_t color[8], depth; view_t cview[8], dview; uint8_t has_color[8], has_cview[8], has_depth, has_dview; } o; typeof(g_pend) old, go; int move = !g_rp && (g_pend.color || g_pend.ds) && keep_passes() && !whole_passes(); g_drop = 0;
    if (!move) rp_end();
    else { o.nrt = S.nrt; memcpy(o.color, S.color, sizeof o.color); memcpy(o.cview, S.cview, sizeof o.cview); memcpy(o.has_color, S.has_color, 8); memcpy(o.has_cview, S.has_cview, 8); o.depth = S.depth; o.dview = S.dview; o.has_depth = S.has_depth; o.has_dview = S.has_dview; }
    for (int pass = 0;; pass++) {
        rt_take(r);
        if (!move || pass) break;
        old = g_pend; memset(&go, 0, sizeof go); int ok = 1; uint32_t n; int any; memset(&g_pend, 0, sizeof g_pend);
        for (int i = 0; i < o.nrt; i++) if (old.color >> i & 1) { int j = 0; while (j < S.nrt && !(S.has_color[j] && same_tex(&S.color[j], &S.cview[j], S.has_cview[j], &o.color[i], &o.cview[i], o.has_cview[i]))) j++; if (j < S.nrt) { go.color |= 1u << j; go.c[j] = old.c[i]; } else ok = 0; }
        if (old.ds) { if (S.has_depth && o.has_depth && same_tex(&S.depth, &S.dview, S.has_dview, &o.depth, &o.dview, o.has_dview)) { go.ds = old.ds; go.z = old.z; } else ok = 0; }
        if (ok) { VkExtent2D e = rt_ext(&n, &any); if (any && e.width == old.e.width && e.height == old.e.height && n == old.n) { go.e = e; go.n = n; go.part = old.part; go.r = old.r; g_pend = go; return; } }
        S.nrt = o.nrt; memcpy(S.color, o.color, sizeof o.color); memcpy(S.cview, o.cview, sizeof o.cview); memcpy(S.has_color, o.has_color, 8); memcpy(S.has_cview, o.has_cview, 8); S.depth = o.depth; S.dview = o.dview; S.has_depth = o.has_depth; S.has_dview = o.has_dview;
        g_pend = old; rp_end();   // not all of them: done on the old targets
    }
}
// Unreal sets no targets after each of its passes and then, often, the same ones again: the scene's pass over six pictures and the depth came in four parts, each stored and loaded whole. No targets are only
// noted (S.no_rt); the pass and the clears that wait stay until other ones come, or a draw that really has none. DM_VK_PART=1: every change counts at once
static void set_rt(const p_set_rt *r) {
    static int part = -1; if (part < 0) part = getenv("DM_VK_PART") != NULL || !keep_passes(); int none = !r->depth; for (int i = 0; i < r->n && i < 8; i++) if (r->color[i]) none = 0;
    if (none && !part) { S.no_rt = 1; return; }
    int was = S.no_rt; S.no_rt = 0; if (was && same_rt(r)) return;
    set_rt_now(r);
}
static void rt_none(void) { if (!S.no_rt) return; p_set_rt r; memset(&r, 0, sizeof r); S.no_rt = 0; set_rt_now(&r); }   // before a draw without targets
static void clear_rt(const VkClearAttachment *a) {
    if (g_rp && (g_rpo.ro & RO_AREA || (a->aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT && g_rpo.ro & RO_D) || (a->aspectMask & VK_IMAGE_ASPECT_STENCIL_BIT && g_rpo.ro & RO_S))) { *need_of(g_rp_sig) |= g_rpo.ro & (a->aspectMask & VK_IMAGE_ASPECT_COLOR_BIT ? RO_AREA : 7); rp_end(); }
    static int now = -1; if (now < 0) now = getenv("DM_VK_CLEAR_NOW") != NULL;   // for tests: no waiting
    if (!g_rp && !now) {   // nothing drawn since the last pass: can it wait?
        uint32_t n; int any; VkExtent2D e = rt_ext(&n, &any); if (!any) return;
        int64_t x0 = S.sc.x < 0 ? 0 : S.sc.x, y0 = S.sc.y < 0 ? 0 : S.sc.y, x1 = (int64_t)S.sc.x + S.sc.w, y1 = (int64_t)S.sc.y + S.sc.h; if (x1 > e.width) x1 = e.width; if (y1 > e.height) y1 = e.height; int c = !!(a->aspectMask & VK_IMAGE_ASPECT_COLOR_BIT), all = !S.has_sc || (x0 == 0 && y0 == 0 && x1 == e.width && y1 == e.height);
        if (!all && (x1 <= x0 || y1 <= y0)) return;
        if (all && g_pend.part && c && g_pend.color == 1u << a->colorAttachment) g_pend.part = g_pend.color = 0;   // this one covers it
        if (all && !g_pend.part) {
            if (c) { g_pend.color |= 1u << a->colorAttachment; g_pend.c[a->colorAttachment] = a->clearValue; }
            else { if ((g_pend.ds & a->aspectMask) != g_pend.ds) { if (!(a->aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT)) { float d = g_pend.z.depthStencil.depth; g_pend.z = a->clearValue; g_pend.z.depthStencil.depth = d; } else { uint32_t s = g_pend.z.depthStencil.stencil; g_pend.z = a->clearValue; g_pend.z.depthStencil.stencil = s; } } else g_pend.z = a->clearValue; g_pend.ds |= a->aspectMask; }
            g_pend.e = e; g_pend.n = n; N.clears++; return; }
        static int part = -1; if (part < 0) part = getenv("DM_VK_PART") != NULL || whole_passes() || !keep_passes();
        if (!all && !part && c && !g_pend.color && !g_pend.ds) { g_pend.part = 1; g_pend.r = (VkRect2D){{(int32_t)x0, (int32_t)y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}}; g_pend.color = 1u << a->colorAttachment; g_pend.c[a->colorAttachment] = a->clearValue; g_pend.e = e; g_pend.n = n; N.clears++; return; }
    }
    if (!rp_begin()) return;
    int64_t x0 = S.sc.x, y0 = S.sc.y, x1 = x0 + S.sc.w, y1 = y0 + S.sc.h; if (!S.has_sc) x0 = y0 = 0, x1 = g_rp_size.width, y1 = g_rp_size.height;   // no scissor set yet: all of it
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_rp_size.width) x1 = g_rp_size.width;
    if (y1 > g_rp_size.height) y1 = g_rp_size.height;
    if (x1 <= x0 || y1 <= y0) return;
    VkClearRect r = {{{(int32_t)x0, (int32_t)y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}}, 0, g_rp_layers}; vkCmdClearAttachments(C->cb, 1, a, 1, &r); N.clears++;
}
static int fmt_int(int f) { static const uint8_t u[] = {0x03, 0x08, 0x0B, 0x0F, 0x14, 0x17, 0x27, 0x2C, 0x2F, 0x3E, 0x6F, 0x74, 0x77}; for (size_t i = 0; i < sizeof u; i++) { if (f == u[i]) return 1; if (f == u[i] + 1 && f != 0x3F) return 2; } return 0; }   // 1 unsigned, 2 signed
static void clear_color(const p_clear_color *c) {
    if (S.no_rt || c->index < 0 || c->index >= S.nrt || !S.has_color[c->index]) return;
    if (c->mask == 0x100) { if (!g_rp && !(g_pend.color >> c->index & 1) && !whole_passes()) g_drop |= 1u << c->index; return; }   // discarded
    if (S.rc_skip) return;
    if ((c->mask & 15) != 15) RED_FEW(4, "a clear of channels %#x alone clears all four for now", c->mask);
    VkClearAttachment a = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)c->index}; int f = S.has_cview[c->index] && S.cview[c->index].set_format ? S.cview[c->index].format : S.color[c->index].d.format, t = fmt_int(f);
    for (int i = 0; i < 4; i++) if (t == 1) a.clearValue.color.uint32[i] = (uint32_t)c->rgba[i]; else if (t) a.clearValue.color.int32[i] = (int32_t)c->rgba[i]; else a.clearValue.color.float32[i] = c->rgba[i];
    clear_rt(&a);
}
static void clear_ds(const p_clear_ds *c) {
    if (S.no_rt || !S.has_depth) return;
    if (c->stencil_mask == 0x100 && !c->depth_mask) { if (!g_rp && !g_pend.ds && !whole_passes()) g_drop |= 256; return; }   // discarded
    VkImageAspectFlags have = aspects(fmt_vk(S.depth.d.format).f), w = (c->depth_mask ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) | (c->stencil_mask ? VK_IMAGE_ASPECT_STENCIL_BIT : 0); w &= have; if (!w) return;
    if ((w & VK_IMAGE_ASPECT_STENCIL_BIT) && (c->stencil_mask & 0xff) != 0xff) RED_FEW(4, "a stencil clear with mask %#x clears all bits for now", c->stencil_mask);
    VkClearAttachment a = {w, 0, {.depthStencil = {c->depth < 0 ? 0 : c->depth > 1 ? 1 : c->depth, (uint32_t)c->stencil & 0xff}}}; clear_rt(&a);
}
static void clear_tex(const p_clear_tex *c) {
    if (!c->tex) return;
    img *i = img_of(c->tex, 0); VkImageSubresourceLayers sl; VkOffset3D o; VkExtent3D e; sublevel s = sub_of(&c->view, c->has_view); if (!i || !region(i, s, &c->r, &sl, &o, &e, "texture clear")) return;
    if (i->asp != VK_IMAGE_ASPECT_COLOR_BIT) { RED_FEW(4, "ClearTexture on a depth texture: not supported yet"); N.skipped++; return; }
    int all = !o.x && !o.y && !o.z && e.width == lv(i->w, s.level) && e.height == lv(i->h_, s.level) && (!i->is3d || e.depth == lv(i->dep, s.level)), f = c->has_view && c->view.set_format ? c->view.format : c->tex->d.format;
    VkClearColorValue v; memcpy(&v, &c->c, sizeof v); int it = fmt_int(c->tex->d.format); i->gpu = 1; i->clr = 0; N.clears++;
    if (!c->is_uint && it) for (int k = 0; k < 4; k++) v.uint32[k] = it == 1 ? (uint32_t)c->c.f[k] : (uint32_t)(int32_t)c->c.f[k];
    if (c->is_uint && !it && (c->c.u[0] | c->c.u[1] | c->c.u[2] | c->c.u[3])) RED_FEW(4, "ClearTexture with integer values in a view of format %#x over format %#x: the bits are not converted yet", f, c->tex->d.format);
    if ((c->mask & 15) != 15) RED_FEW(4, "ClearTexture of channels %#x alone clears all four for now", c->mask);
    if (all) { VkImageSubresourceRange r = {i->asp, sl.mipLevel, 1, sl.baseArrayLayer, sl.layerCount}; vkCmdClearColorImage(xfer(), i->h, VK_IMAGE_LAYOUT_GENERAL, &v, 1, &r); return; }
    if (i->is3d || !(i->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) { RED_FEW(4, "ClearTexture of a part of a 3D or unrenderable texture: not supported yet"); N.skipped++; return; }
    view_key k = {.f = i->f, .type = sl.layerCount > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D, .level = (uint8_t)s.level, .nlevels = 1, .layer = (uint16_t)sl.baseArrayLayer, .nlayers = (uint16_t)sl.layerCount};
    rp_end(); barrier();
    VkRenderingAttachmentInfo a = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = img_view_of(i, k), .imageLayout = VK_IMAGE_LAYOUT_GENERAL, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .clearValue.color = v};
    VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {{o.x, o.y}, {e.width, e.height}}, .layerCount = sl.layerCount, .colorAttachmentCount = 1, .pColorAttachments = &a};   // a pass's clear covers its render area alone
    if (a.imageView) { vkCmdBeginRendering(C->cb, &ri); vkCmdEndRendering(C->cb); g_wrote = 2; }
}

// ================= Programs =================
// The queue reads a program at execution, after the game may have changed or freed its object: each is kept as it was when recorded, by its serial, for good (about 0.2 KB each)
static nvn_hmap g_prog = {.klen = 8}; static pthread_mutex_t g_prog_mu = PTHREAD_MUTEX_INITIALIZER;
const prog_t *own_prog_record(const prog_t *p) {
    static prog_t none[16]; static int nnone; if (!p) return NULL;
    pthread_mutex_lock(&g_prog_mu); const prog_t *r = NULL;
    if (!p->serial) { for (int i = 0; i < nnone && !r; i++) if (!memcmp(&none[i], p, sizeof *p)) r = &none[i]; if (!r) { none[nnone % 16] = *p; r = &none[nnone % 16]; if (nnone < 16) nnone++; } }   // never given shaders
    else if (!(r = nvn_hm_get(&g_prog, &p->serial))) { prog_t *c = malloc(sizeof *c); if (!c) die("[vk] memory"); *c = *p; nvn_hm_put(&g_prog, &p->serial, c); r = c; }
    pthread_mutex_unlock(&g_prog_mu); return r;
}
const prog_t *own_prog_find(uint64_t s) { if (!s) return NULL; pthread_mutex_lock(&g_prog_mu); const prog_t *r = nvn_hm_get(&g_prog, &s); pthread_mutex_unlock(&g_prog_mu); return r; }
void mtl_prog_snapshot(prog_t *copy, const prog_t *src) { *copy = *src; }
void mtl_prog_snapshot_pin(prog_t *copy, const prog_t *src) { *copy = *src; }
void mtl_prog_unpin(prog_t *p) { (void)p; }
void mtl_prog_release(prog_t *p) { (void)p; }
void mtl_prog_forget(const prog_t *p) { (void)p; }
void mtl_prog_prefetch(const prog_t *p) { (void)p; }
static void prog_seen(const prog_t *p, int stages) {   // which shaders the game asks for (DM_VK_LOG=1): the keys name them in the translated library
    static nvn_hmap seen = {.klen = 8}; if (!log_level() || !p || !p->serial || nvn_hm_get(&seen, &p->serial)) return;
    nvn_hm_put(&seen, &p->serial, (void *)1); char s[200]; int n = 0; s[0] = 0;
    for (unsigned i = 0; i < p->nstage && n < 160; i++) { uint8_t k[8]; if (prog_key(p, i, k)) { n += snprintf(s + n, sizeof s - (size_t)n, " "); for (int b = 0; b < 8; b++) n += snprintf(s + n, sizeof s - (size_t)n, "%02x", k[b]); } }
    VLOG("program %llu, stages %#x, %u shaders:%s", (unsigned long long)p->serial, stages, p->nstage, s);
}

#include "nvn_vk_draw.inc"

// ================= Replay =================
void mtl_exec_rest(const uint64_t *h, int n) { (void)h; (void)n; }
// The tables of textures and addresses the next draws bring along (uniform slot 13) were written by another core and are nowhere near this one: a draw waited for the memory of its own. Here they are asked for some draws early
enum { AHEAD = 2048 };   // bytes of records, some four draws
static inline const uint8_t *ahead(const uint8_t *q, const uint8_t *p) {
    while (q < p + AHEAD) {
        op_hdr h; memcpy(&h, q, sizeof h); if (h.op == OP_END || h.op == OP_JUMP || h.op == OP_CALL || h.size < 8) return (const uint8_t *)UINTPTR_MAX;   // what comes after is somewhere else
        if (h.op == OP_BIND_UBO_SMALL) { p_bind_ubo_small b; memcpy(&b, q + 8, sizeof b); if (b.index == 13 && b.stage < 2) for (uint32_t i = 0; i < b.size && i < 384; i += 64) __builtin_prefetch((const void *)(uintptr_t)(b.addr + i)); }
        q += h.size; }
    return q;
}
static void exec(const uint8_t *p) {
    static uint64_t told; const uint8_t *q = p;
    for (;;) {
        op_hdr h; memcpy(&h, p, sizeof h); const void *a = p + 8; uint64_t ct = ct0(); if (q < p + AHEAD) q = ahead(q, p);
        int ck = !ct ? 0 : h.op == OP_DRAW || h.op == OP_DRAW_IDX || h.op == OP_MULTI_DRAW ? CT_DRAW : h.op == OP_DISPATCH ? CT_DISP : h.op == OP_SET_RT ? CT_RT : h.op == OP_UPDATE_UB ? CT_UB : (h.op >= OP_COPY_B2B && h.op <= OP_CLEAR_TEX) || h.op == OP_CLEAR_COLOR || h.op == OP_CLEAR_DS ? CT_COPY : CT_STATEREC;
        switch (h.op) {
            case OP_END: return;
            case OP_BEGIN: break;
            case OP_JUMP: { const uint8_t *t; memcpy(&t, a, 8); p = q = t; continue; }
            case OP_CALL: { const uint8_t *t; memcpy(&t, a, 8); exec(t); break; }
            case OP_SIGNAL_EVENT: { volatile uint32_t *v; uint32_t m[2]; memcpy(&v, a, 8); memcpy(m, (const uint8_t *)a + 8, 8); mtl_sub_event(v, m[0], m[1]); break; }
            case OP_RESET_COUNTER: { uint64_t t; memcpy(&t, a, 8); sub_counter_reset(t); break; }
            case OP_REPORT_COUNTER: { uint64_t t[2]; memcpy(t, a, 16); mtl_sub_counter(t[1], (uint32_t)t[0]); break; }
            case OP_REPORT_VALUE: { const p_report_value *v = a; mtl_sub_report_value(v->addr, v->value); break; }
            case OP_FENCE_SYNC: { sync_t *s; memcpy(&s, a, 8); s->fence = atomic_load(&g_fence) + 1; s->fenced = 1; break; }
            case OP_COPY_B2B: { uint64_t v[3]; memcpy(v, a, 24); mtl_sub_copy(v[0], v[1], v[2]); break; }
            case OP_UPDATE_UB: { uint64_t v[2]; memcpy(v, a, 16); update_(v[0], v[1], (const uint8_t *)a + 16); break; }
            case OP_CLEAR_BUF: { const p_clear_buf *b = a; mtl_sub_fill(b->addr, b->size, b->value); break; }
            case OP_COPY_B2T: copy_buf_img(a, h.size, 1); break;
            case OP_COPY_T2B: copy_buf_img(a, h.size, 0); break;
            case OP_COPY_T2T: copy_img_img(a); break;
            case OP_CLEAR_TEX: clear_tex(a); break;
            case OP_SET_RT: { const p_set_rt *r = a; if (plog()) LOG("[vk pass]    set %d: %p(%d %d) %p(%d %d), depth %p%s%s", r->n, r->n && r->color[0] ? (void *)r->color[0]->mem : NULL, r->n && r->has_cview[0] ? r->cview[0].base_level : -1, r->n && r->has_cview[0] ? r->cview[0].min_layer : -1, r->n > 1 && r->color[1] ? (void *)r->color[1]->mem : NULL, r->n > 1 && r->has_cview[1] ? r->cview[1].base_level : -1, r->n > 1 && r->has_cview[1] ? r->cview[1].min_layer : -1, r->depth ? (void *)r->depth->mem : NULL, same_rt(r) ? ", the same" : "", g_rp ? ", in a pass" : ""); if (keep_passes() && !S.no_rt && same_rt(r)) break;
                set_rt(r); break; }
            case OP_CLEAR_COLOR: clear_color(a); break;
            case OP_CLEAR_DS: clear_ds(a); break;
            case OP_BARRIER: { if (plog()) LOG("[vk pass]    barrier %#x", *(const uint32_t *)a); int32_t b; memcpy(&b, a, 4); if (b && g_rp && !g_pass_wrote && keep_passes()) g_split = 1; else if (b) { if (g_rp || !keep_passes()) rp_end(); barrier(); } break; }
            case OP_DRAW: { p_draw t; draw_arrays(draw_rec(a, h.size, &t)); break; }
            case OP_DRAW_IDX: { p_draw_idx t; draw_elements(draw_idx_rec(a, h.size, &t)); break; }
            case OP_MULTI_DRAW: draw_multi(a); break;
            case OP_DISPATCH: dispatch(a); break;
            default: if (state_rec(h.op, a)) break;
                if (h.op < 64 && log_level() && !(told >> h.op & 1)) { told |= 1ull << h.op; VLOG("command %u is not replayed yet", h.op); } break;
        }
        if (ct && h.op != OP_CALL && h.op != OP_BEGIN) ct1(ck, ct);
        if (g_trace && ((h.op >= OP_COPY_B2B && h.op <= OP_CLEAR_TEX) || h.op == OP_CLEAR_COLOR || h.op == OP_CLEAR_DS)) trace(h.op, 0, 0, 0, 0, 0);
        if (h.size < 8) die("[vk] command %u of %u bytes", h.op, h.size);
        p += h.size;
    }
}
void mtl_exec(const uint8_t *p) { uint64_t ct = ct0(); pre_scan(p); exec(p); ct1(CT_EXEC, ct); }

// ================= Present =================
#include "pace.inc"
#include "fgen.inc"
#include "nvn_vk_win.inc"
// DM_VK_SHOT=<folder>[,every N] writes every Nth to a picture. A thread of its own waits for the copy and writes the file: done on the present, as before 2026-12-20, it stalled that frame
// ~120 ms (the GPU wait, then 2 million 3-byte writes), and the A/B runs, which take one every 31 frames, measured ~3.3 ms a frame too much. DM_VK_SHOT_SYNC=1: on the present again
typedef struct { stage *s; const uint8_t *p; uint64_t fence, n; uint32_t w, h; int bgr, ten; char dir[400]; } shot_job;
static void *shot_write(void *a) {
    shot_job *j = a; wait_fence(j->fence, UINT64_MAX); char f[512]; snprintf(f, sizeof f, "%s/present_%06llu.ppm", j->dir, (unsigned long long)j->n); FILE *o = fopen(f, "wb");
    uint8_t *row = malloc((size_t)j->w * 3);
    if (o && row) { fprintf(o, "P6\n%u %u\n255\n", j->w, j->h);
        for (uint32_t y = 0; y < j->h; y++) { for (uint32_t x = 0; x < j->w; x++) { uint32_t v; memcpy(&v, j->p + 4ull * ((uint64_t)y * j->w + x), 4); uint8_t *c = row + 3 * x; c[0] = (uint8_t)v; c[1] = (uint8_t)(v >> 8); c[2] = (uint8_t)(v >> 16);
                if (j->bgr) { uint8_t t = c[0]; c[0] = c[2]; c[2] = t; } if (j->ten) { c[0] = (uint8_t)(v >> 2); c[1] = (uint8_t)(v >> 12); c[2] = (uint8_t)(v >> 22); } }
            fwrite(row, 3, j->w, o); } }
    if (o) fclose(o);
    free(row); j->s->used = 0; pthread_mutex_lock(&g_mu); j->s->next = g_stage_free; g_stage_free = j->s; pthread_mutex_unlock(&g_mu); free(j); return NULL;
}
static void shot(const tex_t *t, const char *dir, uint64_t n) {
    mtl_sub_begin(); img *i = img_of(t, 0); VkBuffer b; uint64_t off; uint8_t *p = NULL;
    int bgr = i && (i->f == VK_FORMAT_B8G8R8A8_UNORM || i->f == VK_FORMAT_B8G8R8A8_SRGB), ten = i && i->f == VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    if (i && (bgr || ten || i->f == VK_FORMAT_R8G8B8A8_UNORM || i->f == VK_FORMAT_R8G8B8A8_SRGB)) {
        p = stage_take((uint64_t)i->w * i->h_ * 4, &b, &off); VkBufferImageCopy r = {.bufferOffset = off, .imageSubresource = {i->asp, 0, 0, 1}, .imageExtent = {i->w, i->h_, 1}};
        vkCmdCopyImageToBuffer(xfer(), i->h, VK_IMAGE_LAYOUT_GENERAL, b, 1, &r);
        shot_job *j = calloc(1, sizeof *j); if (!j) die("[vk] memory");
        j->s = C->st; C->st = j->s->next; j->fence = mtl_sub_commit();   // the stage is held back from the completion thread until it is written out
        j->p = p; j->n = n; j->w = i->w; j->h = i->h_; j->bgr = bgr; j->ten = ten; snprintf(j->dir, sizeof j->dir, "%s", dir);
        static int sync = -1; if (sync < 0) { const char *e = getenv("DM_VK_SHOT_SYNC"); sync = e && *e == '1'; }
        pthread_t th; if (sync || pthread_create(&th, NULL, shot_write, j)) shot_write(j); else pthread_detach(th);
    } else { mtl_sub_commit(); RED_FEW(4, "present of format %#x: no picture", t->d.format); }
}
// What a long frame's recording was made of, for the front end's line about it, which comes 8 frames later (hle_nvn.c). Until 2026-12-23 that line had no time for the GPU or for textures
void dm_perf_self(uint64_t *run, uint64_t *wait);   // perf.c: this thread's time on a core, and waiting for one
typedef struct { _Atomic uint64_t f; float all, run, wait, gpu, pipe, tj, hi[HI_N]; uint32_t mem; } hi_rec; static hi_rec g_hir[64];
static void hi_frame(void) {
    static uint64_t t0, run0, wait0, gpu0, pipe0, tj0, h0[HI_N]; static uint32_t m0; uint64_t t = now_ns(), run, wait, gpu = atomic_load(&g_busy_all), tj = atomic_load(&TJ.busy); dm_perf_self(&run, &wait);
    if (t0) { hi_rec *r = &g_hir[g_frame % 64]; atomic_store(&r->f, 0); r->all = (float)(t - t0) / 1e6f; r->run = (float)(run - run0) / 1e6f; r->wait = (float)(wait - wait0) / 1e6f; r->gpu = (float)(gpu - gpu0) / 1e6f; r->pipe = (float)(ND.pipe_ns - pipe0) / 1e6f; r->tj = (float)(tj - tj0) / 1e6f;
        for (int k = 0; k < HI_N; k++) r->hi[k] = (float)(g_hi[k] - h0[k]) / 1e6f; r->mem = g_hi_mem - m0; atomic_store_explicit(&r->f, g_frame + 1, memory_order_release); }
    t0 = t; run0 = run; wait0 = wait; gpu0 = gpu; pipe0 = ND.pipe_ns; tj0 = tj; m0 = g_hi_mem; memcpy(h0, g_hi, sizeof h0);
}
int vk_frame_tell(uint64_t f, char *b, size_t n) {   // any thread; 0: not known
    const hi_rec *p = &g_hir[f % 64]; if (atomic_load_explicit(&p->f, memory_order_acquire) != f + 1) { *b = 0; return 0; } hi_rec r; memcpy(&r, p, sizeof r); if (atomic_load(&p->f) != f + 1) { *b = 0; return 0; }
    snprintf(b, n, "recording %.1f ms: %.1f on a core, %.1f waiting for one, %.1f for the GPU, %.1f for the screen; in it textures %.1f (their threads %.1f), %u pieces of memory %.1f, pipelines %.1f, submitting %.1f; GPU busy %.1f",
             (double)r.all, (double)r.run, (double)r.wait, (double)r.hi[HI_GPU], (double)r.hi[HI_SCREEN], (double)r.hi[HI_TEX], (double)r.tj, r.mem, (double)r.hi[HI_MEM], (double)r.pipe, (double)r.hi[HI_SUBMIT], (double)r.gpu); return 1;
}
void vk_tables(char *b, size_t n) {   // any thread, for the memory line (perf.c): what is held at the moment. Only looked at, so a count may be a moment old
    snprintf(b, n, "%u images of %llu MB, %d pools in %d blocks of %llu MB, %d light lists, %u buffer views, %u sets kept, %u pipelines, %u programs", g_img.n, (unsigned long long)(g_img_bytes >> 20), g_npool, g_nblk, (unsigned long long)(g_blk_bytes >> 20), wide_n(), vk_bufv_count(), kept_n(), g_pipes.n, g_prog.n);
}
// A session of hours would write 20 MB of these lines an hour: past LONG_MOST only the frames that anybody notices get one, and their number says how many went without
enum { LONG_MOST = 12 << 20 };
void dm_longframe_note(const char *what) {   // the front end's line; its "GPU", texture and hybrid parts are Metal's
    static uint64_t wrote; static unsigned left; const char *w = strstr(what, "whole frame "); if (wrote > LONG_MOST && (!w || atof(w + 12) < 100)) { if (!(++left % 5000)) LOG("[longframe] %u more frames over 20 ms, without a line of their own", left); return; }
    char b[400]; const char *e = strstr(what, "; draws with a hybrid"); unsigned long long f; int n = e ? (int)(e - what) : (int)strlen(what); if (sscanf(what, "frame %llu", &f) != 1 || !vk_frame_tell(f, b, sizeof b)) *b = 0;
    char c[600]; if (sscanf(what, "frame %llu", &f) != 1 || !dm_side_tell(f, c, sizeof c)) *c = 0; LOG("[longframe] %.*s%s%s%s%s", n, what, *b ? "; " : "", b, *c ? "; " : "", c); wrote += (size_t)n + strlen(b) + strlen(c) + 16;
}
static _Atomic uint64_t g_presents, g_pfence[16];   // the newest presents' submissions
uint64_t mtl_present(const tex_t *t, double period, const int crop[4], unsigned flags, uint64_t *copy) {
    (void)period; if (copy) *copy = 0;
    uint64_t n = atomic_fetch_add(&g_presents, 1) + 1; N.presents++; view_frame(n);
    if (n == 1) VLOG("first present: %ux%u format %#x", t->d.width, t->d.height, t->d.format);
    static const char *dir; static uint64_t every; static int init;
    if (!init) { init = 1; const char *e = getenv("DM_VK_SHOT"); if (e && *e) { char *d = strdup(e), *k = strchr(d, ','); every = 60; if (k) { *k = 0; every = strtoull(k + 1, NULL, 10); if (!every) every = 60; } dir = d; } }
    if (dir && (n == 1 || !(n % every))) shot(t, dir, n);
    step_frame(); win_present(t, crop, flags); dm_perf_frame(atomic_load(&g_busy_all)); hi_frame(); atomic_store(&g_pfence[n % 16], atomic_load(&g_fence));
    if (!(n % 100)) { static uint64_t t0; uint64_t t = now_ns(); if (t0) VLOG("%.2f ms a frame over 100 frames; the GPU busy about %.2f of them (%.1f submissions a frame)", (double)(t - t0) / 1e8, (double)atomic_exchange(&g_busy_ns, 0) / 1e8, (double)atomic_exchange(&g_nsubs, 0) / 100); else atomic_store(&g_busy_ns, 0), atomic_store(&g_nsubs, 0); t0 = t; }
    if (n == 10 || !(n % 300)) VLOG("present %llu: submits %llu (%llu early), draws %llu (%llu depth-equal eased), dispatches %llu, clears %llu, copies b2b %llu b2t %llu t2b %llu t2t %llu, uploads %llu (%llu MB), images %llu (%llu MB), pools %d (%llu MB), skipped %llu; drawn %llu, pipelines %llu in %.1f s, shaders %llu (%llu missing), sets %llu, kept %llu",
        (unsigned long long)n, (unsigned long long)N.subs, (unsigned long long)N.split, (unsigned long long)N.draws, (unsigned long long)N.zeq, (unsigned long long)N.dispatches, (unsigned long long)N.clears, (unsigned long long)N.b2b, (unsigned long long)N.b2t, (unsigned long long)N.t2b,
        (unsigned long long)N.t2t, (unsigned long long)N.uploads, (unsigned long long)(N.upload_bytes >> 20), (unsigned long long)N.images, (unsigned long long)(g_img_bytes >> 20), g_npool, (unsigned long long)(g_blk_bytes >> 20), (unsigned long long)N.skipped,
        (unsigned long long)N.drawn, (unsigned long long)ND.pipes, (double)ND.pipe_ns / 1e9, (unsigned long long)ND.shaders, (unsigned long long)ND.miss, (unsigned long long)ND.sets, (unsigned long long)ND.reuse);
    if (!(n % 300)) { static uint64_t a, b; VLOG("draw state: %.0f calls a frame, %.0f more left out as already set", (double)(N.st_sent - a) / 300, (double)(N.st_kept - b) / 300); a = N.st_sent; b = N.st_kept; { static uint64_t c, d; static uint64_t z, q; VLOG("passes over a part of their targets: %.1f a frame, %.1f of them not loaded; a depth not loaded: %.1f; targets drawn over whole, after a draw that reads the pass before: %.1f", (double)(N.areas - c) / 300, (double)(N.vpcov - d) / 300, (double)(N.zfree - z) / 300, (double)(N.chain - q) / 300); c = N.areas; d = N.vpcov; z = N.zfree; q = N.chain; } if (N.ahead_rp || wide_n()) { static uint64_t u, o; VLOG("new textures: %llu, %llu of them where a pass was open; light grids and the like: %d buffers, %llu MB, %llu times one used again", (unsigned long long)(N.images - u), (unsigned long long)(N.ahead_rp - o), wide_n(), (unsigned long long)(wide_bytes() >> 20), (unsigned long long)wide_again()); u = N.images; o = N.ahead_rp; } kept_tell(); pre_tell(); unread_tell(); vk_split_tell(300); pcache_save(); }
    if (!(n % 300) && g_ct_on > 0) { static uint64_t last; char b[1400]; int k = 0;
        for (int i = 0; i < CT_N; i++) k += snprintf(b + k, sizeof b - k, "%s%s %.2f", i ? ", " : "", CT_NAME[i], (double)g_ct[i] / 300e6);
        k += snprintf(b + k, sizeof b - k, "; sets new %llu (%llu for another shader, %.1f bindings differing a set), first differing kind:", (unsigned long long)(ND.sets - last), (unsigned long long)g_set_new_sh, g_set_nb ? (double)g_set_nb / (double)(ND.sets - last - g_set_new_sh + 1) : 0.0);
        for (int i = 0; i < 32; i++) if (g_set_why[i]) k += snprintf(b + k, sizeof b - k, " %d:%llu", i, (unsigned long long)g_set_why[i]);
        VLOG("cpu ms a frame: %s", b); memset(g_ct, 0, sizeof g_ct); memset(g_set_why, 0, sizeof g_set_why); g_set_new_sh = g_set_nb = 0; last = ND.sets; }
    return n;
}
void mtl_present_wait(uint64_t t) { (void)t; }
void mtl_present_wait_texture(uint64_t t, uint64_t c) { (void)t; (void)c; }
int mtl_present_texture_ready(uint64_t t, uint64_t c) { (void)t; (void)c; return 1; }
int mtl_present_wait_timeout(uint64_t t, uint64_t ns) { (void)t; (void)ns; return 1; }
void mtl_present_flush(void) {}
void mtl_present_progress(uint64_t *queued, uint64_t *done) { *queued = *done = atomic_load(&g_presents); }
// The game goes on when the GPU has finished the present before its last one; the swapchain's own queue then holds it to the screen's rate
static uint64_t pace_fence(void) { uint64_t n = atomic_load(&g_presents); return n < 3 ? 0 : atomic_load(&g_pfence[(n - 1) % 16]); }
int mtl_present_screen_ready(void) { return atomic_load(&g_done) >= pace_fence(); }
int mtl_present_screen_wait_timeout(double period, uint64_t ns, uint64_t *waited) { (void)period; uint64_t t = now_ns(); int ok = wait_fence(pace_fence(), ns); if (waited) *waited = now_ns() - t; return ok; }
uint64_t mtl_present_screen_wait(double period) { uint64_t w; mtl_present_screen_wait_timeout(period, UINT64_MAX, &w); return w; }
int mtl_snap_acquire_ready(void) { return 1; }
int mtl_snap_acquire_wait_timeout(uint64_t ns, uint64_t *waited) { (void)ns; if (waited) *waited = 0; return 1; }
int mtl_fps_target(void) { return 60; }
void mtl_stats(uint64_t *passes, uint64_t *draws) { *passes = 0; *draws = N.draws; }
uint64_t mtl_upload_bytes(void) { return N.upload_bytes; }
// For the long-frame log and the texture summary (hle_nvn.c): build.py's stand-ins returned without writing these, so those lines printed whatever was on the stack (2026-12-21:
// "new pipelines 3916922992 + shader libraries 2184607186, 18443388525319.2 ms"). Pipelines made here and their time; texture uploads; the Metal-only parts are 0
void mtl_create_stats(uint64_t *lib, uint64_t *pso) { *lib = 0; *pso = ND.pipes; }
void mtl_create_ns(uint64_t *lib_ns, uint64_t *pso_ns) { *lib_ns = 0; *pso_ns = ND.pipe_ns; }
void mtl_pkg_stats(uint64_t *uploads, uint64_t *reuploads) { *uploads = N.uploads; *reuploads = 0; }
void mtl_hybrid_stats(uint64_t *draws, uint64_t *made, uint64_t *none) { *draws = *made = *none = 0; }
void mtl_pkg_edge_stats(uint64_t *a, uint64_t *b, uint64_t *p, uint64_t *f, uint64_t *fb) { *a = *b = *p = *f = *fb = 0; }
void mtl_wt_stats(uint64_t *b, uint64_t *n) { *b = *n = 0; }
void mtl_spare_stats(uint64_t *h, uint64_t *t, uint64_t *m) { *h = *t = *m = 0; }
