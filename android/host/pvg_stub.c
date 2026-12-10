/* Android, built without the Vulkan replayer (android/Makefile, PVG_VK=0): devices/pvg_lite.c takes
   the guest's GPU command streams and would hand them to a replayer (devices/pvg_metal.m on Apple's
   platforms, ../pvg-vk here). With none (hv_pvg_metal_create returns NULL, as HV_PVG_NO_METAL does
   upstream), pvg_lite completes every command itself, so the guest's driver keeps going but nothing
   is drawn; HV_PVG_CAPTURE (pvg_capture.c) can record what it would have drawn. The boot
   framebuffer (hv_vm_boot_display) still works. */
#include <stddef.h>
#include <stdint.h>

#include "pvg_lite.h"

HvPvgMetal *hv_pvg_metal_create(HvPvgLite *lite) {
    (void)lite;
    return NULL;
}
void hv_pvg_metal_submit(HvPvgMetal *m, HvPvgLite *lite, uint32_t channel, uint32_t *command, uint32_t length) {
    (void)m, (void)lite, (void)channel, (void)command, (void)length;
}
int hv_pvg_metal_snapshot(HvPvgMetal *m, uint8_t *bgra, uint32_t width, uint32_t height) {
    (void)m, (void)bgra, (void)width, (void)height;
    return -1;
}
int hv_pvg_metal_frame(HvPvgMetal *m, const uint8_t **pixels, uint32_t *width, uint32_t *height) {
    (void)m, (void)pixels, (void)width, (void)height;
    return -1;
}
void hv_pvg_metal_unmap(HvPvgMetal *m, uint32_t mapping) { (void)m, (void)mapping; }
void hv_pvg_metal_cursor_moved(HvPvgMetal *m) { (void)m; }
void hv_pvg_metal_set_layer(HvPvgMetal *m, void *layer) { (void)m, (void)layer; }
uint64_t hv_pvg_metal_gpu_frames(HvPvgMetal *m) {
    (void)m;
    return 0;
}
