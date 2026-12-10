/* Android: os_unfair_lock as a pthread mutex. Bionic's PTHREAD_MUTEX_INITIALIZER is all
   zeros, as OS_UNFAIR_LOCK_INIT is, so a lock in zeroed memory works as it does on Apple's. */
#ifndef HENGE_ANDROID_OS_LOCK_H
#define HENGE_ANDROID_OS_LOCK_H
#include <pthread.h>
typedef pthread_mutex_t os_unfair_lock;
typedef os_unfair_lock *os_unfair_lock_t;
#define OS_UNFAIR_LOCK_INIT ((os_unfair_lock)PTHREAD_MUTEX_INITIALIZER) /* a compound literal, as Apple's: assignable too */
static inline void os_unfair_lock_lock(os_unfair_lock_t l) { pthread_mutex_lock(l); }
static inline void os_unfair_lock_unlock(os_unfair_lock_t l) { pthread_mutex_unlock(l); }
static inline int os_unfair_lock_trylock(os_unfair_lock_t l) { return pthread_mutex_trylock(l) == 0; }
#endif
