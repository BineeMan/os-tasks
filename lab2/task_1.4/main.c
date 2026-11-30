#define _GNU_SOURCE
#include "mutex.h"
#include "spinlock.h"
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

#define NTHREADS 4
#define NITER 1000000

static long counter; /* разделяемый ресурс */
static spinlock_t sl;
static mutex_t mx;

static void* worker_spin(void* arg) {
    for (int i = 0; i < NITER; i++) {
        spin_lock(&sl);
        counter++; /* критическая секция */
        spin_unlock(&sl);
    }
    return NULL;
}

static void* worker_mutex(void* arg) {
    for (int i = 0; i < NITER; i++) {
        mutex_lock(&mx);
        counter++;
        mutex_unlock(&mx);
    }
    return NULL;
}

static void run(const char* name, void* (*fn)(void*)) {
    pthread_t t[NTHREADS];
    counter = 0;
    for (int i = 0; i < NTHREADS; i++)
        pthread_create(&t[i], NULL, fn, NULL);
    for (int i = 0; i < NTHREADS; i++)
        pthread_join(t[i], NULL);
    printf("%-6s counter = %ld (ожидалось %d)\n", name, counter,
           NTHREADS * NITER);
}

int main(void) {
    run("spin", worker_spin);
    run("mutex", worker_mutex);
    return 0;
}