/* Android: Apple's thread QoS classes. There is no equivalent class here; the
   lower classes become a higher nice value for the calling thread (Linux nice is
   per thread), the higher ones leave it as it is. */
#ifndef HENGE_ANDROID_PTHREAD_QOS_H
#define HENGE_ANDROID_PTHREAD_QOS_H
#include <sys/resource.h>
#include <unistd.h>
typedef enum {
    QOS_CLASS_USER_INTERACTIVE = 0x21,
    QOS_CLASS_USER_INITIATED = 0x19,
    QOS_CLASS_DEFAULT = 0x15,
    QOS_CLASS_UTILITY = 0x11,
    QOS_CLASS_BACKGROUND = 0x09,
    QOS_CLASS_UNSPECIFIED = 0x00,
} qos_class_t;
static inline int pthread_set_qos_class_self_np(qos_class_t c, int relative) {
    (void)relative;
    if (c == QOS_CLASS_UTILITY) return setpriority(PRIO_PROCESS, (id_t)gettid(), 10);
    if (c == QOS_CLASS_BACKGROUND) return setpriority(PRIO_PROCESS, (id_t)gettid(), 19);
    return 0;
}
#endif
