/* Android: android/compat/dispatch/dispatch.h, a serial queue on one thread. */
#include "dispatch/dispatch.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct Work {
    struct Work *next;
    void *context;
    dispatch_function_t fn;
} Work;

struct hv_dispatch_queue {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    Work *head, *tail;
    char label[32];
};

static void *worker(void *arg) {
    struct hv_dispatch_queue *q = arg;
    pthread_setname_np(pthread_self(), q->label);
    for (;;) {
        pthread_mutex_lock(&q->mu);
        while (!q->head) pthread_cond_wait(&q->cv, &q->mu);
        Work *w = q->head;
        q->head = w->next;
        if (!q->head) q->tail = NULL;
        pthread_mutex_unlock(&q->mu);
        w->fn(w->context);
        free(w);
    }
    return NULL;
}

dispatch_queue_t dispatch_queue_create(const char *label, void *attr) {
    (void)attr;
    struct hv_dispatch_queue *q = calloc(1, sizeof *q);
    if (!q) return NULL;
    pthread_mutex_init(&q->mu, NULL);
    pthread_cond_init(&q->cv, NULL);
    /* Thread names are at most 15 characters on Linux. */
    strncpy(q->label, label ? label : "dispatch", 15);
    pthread_t t;
    if (pthread_create(&t, NULL, worker, q) != 0) {
        free(q);
        return NULL;
    }
    pthread_detach(t);
    return q;
}

void dispatch_async_f(dispatch_queue_t q, void *context, dispatch_function_t fn) {
    Work *w = malloc(sizeof *w);
    if (!q || !w) {
        free(w);
        return;
    }
    w->next = NULL, w->context = context, w->fn = fn;
    pthread_mutex_lock(&q->mu);
    if (q->tail) q->tail->next = w;
    else q->head = w;
    q->tail = w;
    pthread_cond_signal(&q->cv);
    pthread_mutex_unlock(&q->mu);
}
