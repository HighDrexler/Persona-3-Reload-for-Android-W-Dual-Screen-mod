# libp3r_gpu.so + libadrenotools' hook libraries (libhook_impl.so, libmain_hook.so): custom Vulkan drivers (Turnip etc.) for the P3R app and the shell host.
# Built on its own with the NDK (build_gpu.sh); static libc++ so the hooks need nothing from the APK in their namespace.
cmake_minimum_required(VERSION 3.14)
project(p3r_gpu C CXX)

add_subdirectory(libadrenotools)

add_library(p3r_gpu SHARED p3r_gpu.c)
target_link_libraries(p3r_gpu adrenotools log)
set_target_properties(p3r_gpu PROPERTIES C_VISIBILITY_PRESET hidden)
target_link_options(p3r_gpu PRIVATE "-Wl,--exclude-libs,ALL" "-Wl,-z,max-page-size=16384")
foreach(t hook_impl main_hook)
  target_link_options(${t} PRIVATE "-Wl,-z,max-page-size=16384")
endforeach()
