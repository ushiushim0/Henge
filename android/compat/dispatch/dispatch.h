/* Android: the one piece of libdispatch host/vm.c uses: a serial queue that runs
   functions in order on a thread of its own (dispatch_async_f). No blocks. */
#ifndef HENGE_ANDROID_DISPATCH_H
#define HENGE_ANDROID_DISPATCH_H
typedef struct hv_dispatch_queue *dispatch_queue_t;
typedef void (*dispatch_function_t)(void *);
#define DISPATCH_QUEUE_SERIAL ((void *)0)
dispatch_queue_t dispatch_queue_create(const char *label, void *attr);
void dispatch_async_f(dispatch_queue_t queue, void *context, dispatch_function_t work);
#endif
