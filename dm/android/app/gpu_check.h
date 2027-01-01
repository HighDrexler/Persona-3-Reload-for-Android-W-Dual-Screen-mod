// What the device's own graphics driver has of what the renderer needs (nvn_vk.c vk_start), said before the player copies 23 GB. "name|version|what is missing|notes"; an empty third part: it can run
#pragma once
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <dlfcn.h>
static void gpu_check(char *t, size_t cap) {
    char lack[300] = "", note[160] = ""; void *so = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL); PFN_vkGetInstanceProcAddr gip = so ? (PFN_vkGetInstanceProcAddr)dlsym(so, "vkGetInstanceProcAddr") : NULL; VkInstance in = NULL; VkPhysicalDevice pd; uint32_t n = 1;
    PFN_vkCreateInstance mk = gip ? (PFN_vkCreateInstance)gip(NULL, "vkCreateInstance") : NULL; VkApplicationInfo ai = {VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3}; VkInstanceCreateInfo ci = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai};
    if (!mk || mk(&ci, NULL, &in) < 0) { snprintf(t, cap, "unknown|0.0|Vulkan|"); return; }
#define I(f) PFN_##f f = (PFN_##f)gip(in, #f)
    I(vkDestroyInstance); I(vkEnumeratePhysicalDevices); I(vkGetPhysicalDeviceProperties); I(vkGetPhysicalDeviceProperties2); I(vkGetPhysicalDeviceFeatures2); I(vkEnumerateDeviceExtensionProperties);
#undef I
    if (!vkEnumeratePhysicalDevices || !vkGetPhysicalDeviceProperties || vkEnumeratePhysicalDevices(in, &n, &pd) < 0 || !n) { snprintf(t, cap, "unknown|0.0|a Vulkan GPU|"); goto out; }
    VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(pd, &p);
#define LACK(c, s) do { if (c) snprintf(lack + strlen(lack), sizeof lack - strlen(lack), "%s%s", *lack ? ", " : "", s); } while (0)
    if (p.apiVersion < VK_API_VERSION_1_3 || !vkGetPhysicalDeviceFeatures2 || !vkGetPhysicalDeviceProperties2) LACK(1, "Vulkan 1.3");
    else {
        VkPhysicalDeviceVulkan13Features f3 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES}; VkPhysicalDeviceVulkan12Features f2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &f3}; VkPhysicalDeviceFeatures2 f = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f2}; vkGetPhysicalDeviceFeatures2(pd, &f);
        VkPhysicalDeviceSubgroupSizeControlProperties sg = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES}; VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &sg}; vkGetPhysicalDeviceProperties2(pd, &p2);
        LACK(!f3.synchronization2 || !f3.dynamicRendering || !f2.timelineSemaphore || !f2.bufferDeviceAddress, "Vulkan 1.3's features"); if (!f.features.textureCompressionBC) snprintf(note, sizeof note, f.features.textureCompressionASTC_LDR ? "converts textures" : "converts textures to plain ones"); LACK(p.limits.minStorageBufferOffsetAlignment > 64, "small buffer alignment");
        uint32_t m = 0; int mem = 0; vkEnumerateDeviceExtensionProperties(pd, NULL, &m, NULL); VkExtensionProperties *x = calloc(m + 1, sizeof *x); if (x) { vkEnumerateDeviceExtensionProperties(pd, NULL, &m, x); for (uint32_t i = 0; i < m; i++) mem |= !strcmp(x[i].extensionName, "VK_KHR_external_memory_fd") || !strcmp(x[i].extensionName, "VK_EXT_external_memory_host"); free(x); }
        LACK(!mem, "memory shared with the game"); if (sg.maxSubgroupSize < 32) { char o[80]; snprintf(o, sizeof o, "%s", note); snprintf(note, sizeof note, "subgroups of %u%s%s", sg.maxSubgroupSize, *o ? ", " : "", o); }
    }
#undef LACK
    for (char *q = p.deviceName; *q; q++) if (*q == '|' || (unsigned char)*q > 126) *q = ' ';
    snprintf(t, cap, "%s|%u.%u.%u|%s|%sdriver %#x", p.deviceName, VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion), lack, *note ? strcat(note, ", ") : "", p.driverVersion);
out: if (vkDestroyInstance) vkDestroyInstance(in, NULL);
}
