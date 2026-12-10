/* Android: the engine includes <mach/mach.h> in a few files. Only the clock is
   used outside code that is #ifdef __APPLE__ (thread sampling, Mach VM calls). */
#ifndef HENGE_ANDROID_MACH_H
#define HENGE_ANDROID_MACH_H
#include "mach_time.h"
#endif
