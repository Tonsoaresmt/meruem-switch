#pragma once
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>

typedef struct { atomic_int value; } SDL_atomic_t;
typedef struct { pthread_t id; int (*run)(void *); void *arg; } SDL_Thread;
typedef pthread_mutex_t SDL_mutex;
static inline int SDL_AtomicGet(SDL_atomic_t *a) { return atomic_load(&a->value); }
static inline int SDL_AtomicSet(SDL_atomic_t *a, int n) { return atomic_exchange(&a->value, n); }
static inline int SDL_AtomicAdd(SDL_atomic_t *a, int n) { return atomic_fetch_add(&a->value, n); }
static inline void *test_thread_run(void *arg) {
    SDL_Thread *t = arg;
    t->run(t->arg);
    return NULL;
}
static inline SDL_Thread *SDL_CreateThread(int (*run)(void *), const char *name, void *arg) {
    (void)name;
    SDL_Thread *t = malloc(sizeof(*t));
    if (!t) return NULL;
    t->run = run; t->arg = arg;
    if (pthread_create(&t->id, NULL, test_thread_run, t)) { free(t); return NULL; }
    return t;
}
static inline void SDL_WaitThread(SDL_Thread *t, int *result) {
    pthread_join(t->id, NULL);
    if (result) *result = 0;
    free(t);
}
static inline SDL_mutex *SDL_CreateMutex(void) {
    SDL_mutex *m = malloc(sizeof(*m));
    if (m && pthread_mutex_init(m, NULL)) { free(m); return NULL; }
    return m;
}
static inline int SDL_LockMutex(SDL_mutex *m) { return pthread_mutex_lock(m); }
static inline int SDL_UnlockMutex(SDL_mutex *m) { return pthread_mutex_unlock(m); }
static inline void SDL_DestroyMutex(SDL_mutex *m) { pthread_mutex_destroy(m); free(m); }
