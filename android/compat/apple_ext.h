/* Android: Apple libc extensions the engine calls that bionic lacks. Included
   before every C file (-include), so upstream files need no #include for them. */
#ifndef HENGE_ANDROID_APPLE_EXT_H
#define HENGE_ANDROID_APPLE_EXT_H
#include <pthread.h>
#include <time.h>

/* Waits at most *rel from now. Bionic's monotonic variant takes an absolute time. */
static inline int pthread_cond_timedwait_relative_np(pthread_cond_t *cv, pthread_mutex_t *mu, const struct timespec *rel) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_sec += rel->tv_sec;
    t.tv_nsec += rel->tv_nsec;
    if (t.tv_nsec >= 1000000000L) t.tv_sec++, t.tv_nsec -= 1000000000L;
    return pthread_cond_timedwait_monotonic_np(cv, mu, &t);
}
#endif
