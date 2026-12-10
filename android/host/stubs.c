/* Android: the host pieces that are not ported yet, as stand-ins that do nothing.

   - Graphics: see pvg_stub.c (no replayer) and ../../../pvg-vk (the Vulkan one).
   - Sound: no output device (host/audio_mac.c is AudioToolbox).
   - Network: host/net_slirp.c with libslirp (android/Makefile, NET=1), or net_stub.c. */
#include <stddef.h>
#include <stdint.h>

#include "audio_mac.h"

void hv_audio_attach(HvVirtioSnd *d) { (void)d; }
