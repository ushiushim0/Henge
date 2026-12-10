/* Custom Vulkan loader shim for Hayate on Android.
 *
 * ash::Entry::load_from() opens this shared library from nativeLibraryDir and
 * looks up vkGetInstanceProcAddr. On first call we inspect:
 *   HAYATE_VK_HOOK_DIR   - applicationInfo.nativeLibraryDir (where libhook_impl.so / libmain_hook.so live)
 *   HAYATE_VK_DRIVER_DIR - internal directory containing the custom .so (trailing slash added if missing)
 *   HAYATE_VK_DRIVER_LIB - filename of the custom .so (e.g. "vulkan.adreno.so")
 *   HAYATE_VK_TMP_DIR    - optional temp dir for pre-API-29 devices
 *
 * 1) First tries libadrenotools (adrenotools_open_libvulkan with ADRENOTOOLS_DRIVER_CUSTOM),
 *    which handles AdrenoTools .zip packages (Mesa Turnip, Qualcomm adpkg) rootlessly.
 * 2) If that fails (e.g. standalone ICD/loader .so on non-Adreno), tries direct dlopen()
 *    of <HAYATE_VK_DRIVER_DIR>/<HAYATE_VK_DRIVER_LIB> looking up vkGetInstanceProcAddr
 *    or vk_icdGetInstanceProcAddr.
 * 3) If both fail, returns NULL so hayate-pvg safely falls back to the system Vulkan driver.
 */
#include <adrenotools/driver.h>
#include <android/log.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "hayate-vk", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "hayate-vk", __VA_ARGS__)

typedef void (*PFN_vkVoidFunction)(void);
typedef PFN_vkVoidFunction (*PFN_vkGetInstanceProcAddr)(void *instance, const char *pName);

static pthread_once_t init_once = PTHREAD_ONCE_INIT;
static void *vk_handle = NULL;
static PFN_vkGetInstanceProcAddr real_gipa = NULL;

static void init_custom_vulkan(void) {
    const char *hook_dir = getenv("HAYATE_VK_HOOK_DIR");
    const char *drv_dir = getenv("HAYATE_VK_DRIVER_DIR");
    const char *drv_lib = getenv("HAYATE_VK_DRIVER_LIB");
    const char *tmp_dir = getenv("HAYATE_VK_TMP_DIR");

    if (!drv_dir || !*drv_dir || !drv_lib || !*drv_lib) {
        LOGE("HAYATE_VK_DRIVER_DIR or HAYATE_VK_DRIVER_LIB not set");
        return;
    }

    char dir_slash[1024];
    size_t dlen = strlen(drv_dir);
    if (dlen + 2 >= sizeof(dir_slash)) return;
    memcpy(dir_slash, drv_dir, dlen);
    if (dir_slash[dlen - 1] != '/') dir_slash[dlen++] = '/';
    dir_slash[dlen] = '\0';

    if (hook_dir && *hook_dir) {
        LOGI("loading custom driver via libadrenotools: %s%s (hooks=%s)", dir_slash, drv_lib, hook_dir);
        fprintf(stderr, "hengevm: vk-shim: adrenotools load %s%s\n", dir_slash, drv_lib);
        vk_handle = adrenotools_open_libvulkan(
            RTLD_NOW,
            ADRENOTOOLS_DRIVER_CUSTOM,
            (tmp_dir && *tmp_dir) ? tmp_dir : NULL,
            hook_dir,
            dir_slash,
            drv_lib,
            NULL,
            NULL);
        if (vk_handle) {
            real_gipa = (PFN_vkGetInstanceProcAddr)dlsym(vk_handle, "vkGetInstanceProcAddr");
            if (real_gipa) {
                LOGI("libadrenotools loaded %s successfully", drv_lib);
                fprintf(stderr, "hengevm: vk-shim: libadrenotools loaded %s\n", drv_lib);
                return;
            }
            LOGE("libadrenotools opened handle but vkGetInstanceProcAddr missing");
        } else {
            LOGE("adrenotools_open_libvulkan returned NULL for %s%s", dir_slash, drv_lib);
            fprintf(stderr, "hengevm: vk-shim: adrenotools_open_libvulkan failed for %s%s\n", dir_slash, drv_lib);
        }
    }

    /* Fallback: try direct dlopen for standalone Vulkan loader/ICD .so files. */
    char full_path[1280];
    snprintf(full_path, sizeof(full_path), "%s%s", dir_slash, drv_lib);
    vk_handle = dlopen(full_path, RTLD_NOW | RTLD_LOCAL);
    if (vk_handle) {
        real_gipa = (PFN_vkGetInstanceProcAddr)dlsym(vk_handle, "vkGetInstanceProcAddr");
        if (!real_gipa) {
            real_gipa = (PFN_vkGetInstanceProcAddr)dlsym(vk_handle, "vk_icdGetInstanceProcAddr");
        }
        if (real_gipa) {
            LOGI("direct dlopen loaded %s successfully", full_path);
            fprintf(stderr, "hengevm: vk-shim: direct dlopen loaded %s\n", full_path);
            return;
        }
        LOGE("direct dlopen opened %s but no GetInstanceProcAddr symbol found", full_path);
    } else {
        const char *err = dlerror();
        LOGE("direct dlopen failed for %s: %s", full_path, err ? err : "unknown");
        fprintf(stderr, "hengevm: vk-shim: direct dlopen failed for %s: %s\n", full_path, err ? err : "unknown");
    }
}

__attribute__((visibility("default")))
PFN_vkVoidFunction vkGetInstanceProcAddr(void *instance, const char *pName) {
    pthread_once(&init_once, init_custom_vulkan);
    if (!real_gipa) return NULL;
    return real_gipa(instance, pName);
}
