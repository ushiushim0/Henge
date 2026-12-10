/* Android: mach_absolute_time, the clock the engine runs on.

   The engine uses mach_absolute_time as the guest's counter (CNTPCT/CNTVCT) and
   assumes it runs at 24 MHz, as it does on Apple silicon. Here it is the ARM
   generic timer's virtual count (CNTVCT_EL0, which Linux lets EL0 read) scaled
   to 24 MHz: on Snapdragon the counter runs at 19.2 MHz, and 24 / 19.2 = 1.25.
   The scale is a 32.32 fixed-point factor set once at startup (compat.c); for
   19.2 MHz it is exactly 5/4, so floor(c * 5 / 4) = c + (c >> 2), which is what
   translated code computes inline (core/translate.c, translate_counter). */
#ifndef HENGE_ANDROID_MACH_TIME_H
#define HENGE_ANDROID_MACH_TIME_H

#include <stdint.h>

typedef int kern_return_t;
#ifndef KERN_SUCCESS
#define KERN_SUCCESS 0
#endif

typedef struct mach_timebase_info {
    uint32_t numer;
    uint32_t denom;
} mach_timebase_info_data_t, *mach_timebase_info_t;

extern uint64_t hv_android_cnt_mult; /* 24 MHz / host counter frequency, 32.32 fixed point */
extern uint64_t hv_android_cnt_freq; /* the host counter's frequency (CNTFRQ_EL0) */

static inline uint64_t hv_android_raw_counter(void) {
    uint64_t c;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(c));
    return c;
}

static inline uint64_t mach_absolute_time(void) {
    return (uint64_t)(((unsigned __int128)hv_android_raw_counter() * hv_android_cnt_mult) >> 32);
}

static inline uint64_t mach_continuous_time(void) { return mach_absolute_time(); }

/* 24 MHz ticks to nanoseconds: 1e9 / 24e6 = 125 / 3. */
static inline kern_return_t mach_timebase_info(mach_timebase_info_t info) {
    info->numer = 125;
    info->denom = 3;
    return KERN_SUCCESS;
}

#endif
