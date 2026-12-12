#define _GNU_SOURCE
#include <stdio.h>
#include <pthread.h>
#include <unistd.h>
#include <semaphore.h>
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static long counter; static __thread int tl = 5; static int ready;
static void *w(void *a) { long id = (long)a; tl += id; errno = id; for (int i = 0; i < 20000; i++) { pthread_mutex_lock(&mu); counter++; pthread_mutex_unlock(&mu); } return (void *)(tl * 100 + errno); }
static void *waiter(void *a) { pthread_mutex_lock(&mu); while (!ready) pthread_cond_wait(&cv, &mu); pthread_mutex_unlock(&mu); return (void*)42; }
static sem_t sm; static void *poster(void *a) { usleep(20000); sem_post(&sm); return 0; }
static volatile int usr; static void h(int s) { usr++; }
static void *sleeper(void *a) { sleep(5); return 0; }
int main() {
    pthread_t t[4]; for (long i = 0; i < 4; i++) pthread_create(&t[i], 0, w, (void*)(i + 1));
    for (int i = 0; i < 4; i++) { void *r; pthread_join(t[i], &r); printf("thread %d -> %ld\n", i, (long)r); }
    printf("counter=%ld main tl=%d\n", counter, tl);
    pthread_t c; pthread_create(&c, 0, waiter, 0); usleep(20000); pthread_mutex_lock(&mu); ready = 1; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
    void *r; pthread_join(c, &r); printf("waiter %ld\n", (long)r);
    sem_init(&sm, 0, 0); pthread_t p; pthread_create(&p, 0, poster, 0); sem_wait(&sm); pthread_join(p, 0); printf("sem ok\n");
    signal(SIGUSR1, h); pthread_t s; pthread_create(&s, 0, sleeper, 0); usleep(20000); pthread_kill(s, SIGUSR1); usleep(20000); printf("usr=%d\n", usr);
    pthread_cancel(s); pthread_join(s, &r); printf("cancelled=%d\n", r == PTHREAD_CANCELED);
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED); pthread_create(&p, &at, poster, 0); sem_wait(&sm); printf("detached ok\n");
    pthread_t many[30]; for (int i = 0; i < 30; i++) pthread_create(&many[i], 0, w, (void*)1); for (int i = 0; i < 30; i++) pthread_join(many[i], 0); printf("counter=%ld\n", counter);
    return 0;
}
