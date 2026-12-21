/* Host fibers for tests: one thread per fiber and a single turn token,
 * so exactly one thread runs at a time. The stack buffer keeps its
 * canary and pattern, but the thread runs on its own stack. */
#include <pthread.h>
#include <stdlib.h>
#include "../fiber.h"

typedef struct {
    pthread_t thread;
    bool started;
    s3_fiber_t *fiber;
} host_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t turn_changed = PTHREAD_COND_INITIALIZER;
static const s3_fiber_context_t *turn;

static void *body(void *arg)
{
    host_t *h = arg;
    pthread_mutex_lock(&lock);
    while (turn != &h->fiber->context)
        pthread_cond_wait(&turn_changed, &lock);
    pthread_mutex_unlock(&lock);
    s3_fiber_main(h->fiber);
}

void s3_fiber_prepare(s3_fiber_t *f)
{
    host_t *h = calloc(1, sizeof *h);
    if (!h)
        abort();
    h->fiber = f;
    f->context.host = h;
}

void s3_fiber_swap(s3_fiber_context_t *save, s3_fiber_context_t *load)
{
    pthread_mutex_lock(&lock);
    host_t *h = load->host;
    if (h && !h->started) {
        h->started = true;
        if (pthread_create(&h->thread, NULL, body, h))
            abort();
    }
    turn = load;
    pthread_cond_broadcast(&turn_changed);
    while (turn != save)
        pthread_cond_wait(&turn_changed, &lock);
    pthread_mutex_unlock(&lock);
}

void s3_fiber_leave(s3_fiber_context_t *save, s3_fiber_context_t *load)
{
    (void)save;
    pthread_mutex_lock(&lock);
    turn = load;
    pthread_cond_broadcast(&turn_changed);
    pthread_mutex_unlock(&lock);
    pthread_exit(NULL);
}

void s3_fiber_collect(s3_fiber_t *f)
{
    host_t *h = f->context.host;
    if (h && h->started)
        pthread_join(h->thread, NULL);
    free(h);
    f->context.host = NULL;
}

bool s3_fiber_inside(const s3_fiber_t *f)
{
    (void)f;
    return true;
}
