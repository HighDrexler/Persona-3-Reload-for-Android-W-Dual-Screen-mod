/* libp3r_gpu.so: custom Vulkan driver loading (Turnip and other driver packages in the emulators' .adpkg form).
 * nvn_vk.c dlopens this library only when DM_VK_DRIVER names a driver, and uses the returned handle in place of the system
 * libvulkan.so. The work is libadrenotools' (BSD-2-Clause, (c) 2021 Billy Laws, gpu/libadrenotools): it opens the system
 * libvulkan in its own linker namespace with a hook that loads <driver_dir><driver_name> instead of the vendor driver.
 *   hook_dir     folder holding libhook_impl.so and libmain_hook.so
 *   driver_dir   the driver's folder, ending in '/'
 *   driver_name  its main library, e.g. vulkan.purple.so (meta.json "libraryName")
 * Returns the libvulkan handle, or NULL (the caller then uses the system driver). */
#include <dlfcn.h>
#include <android/log.h>
#include <adrenotools/driver.h>

__attribute__((visibility("default")))
void* p3r_gpu_open_vulkan(const char* hook_dir, const char* driver_dir, const char* driver_name)
{
    void* h = adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM, NULL, hook_dir, driver_dir, driver_name, NULL, NULL);
    __android_log_print(h ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, "p3r_gpu", "custom driver %s%s via hooks in %s: %s", driver_dir, driver_name, hook_dir,
                        h ? "loaded" : "FAILED");
    return h;
}
