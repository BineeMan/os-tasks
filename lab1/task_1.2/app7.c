#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

void* doWork(void* arg) {
    // printf("mythread tid = %d\n", gettid());
    printf("mythread tid = %ld\n", pthread_self());
    return NULL;
}

int main() {
    pthread_t tid;
    int err;
    pthread_attr_t attributes;

    err = pthread_attr_init(&attributes);
    if (err) {
        printf("main: pthread_attr_init() failed: %s\n", strerror(err));
        return -1;
    }

    err = pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    if (err) {
        printf("main: pthread_attr_setdetachstate() failed: %s\n",
               strerror(err));
        return -1;
    }

    err = pthread_create(&tid, &attributes, doWork, NULL);
    if (err) {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }
    
    err = pthread_join(tid, NULL);
    if (err != 0) {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }

    pthread_attr_destroy(&attributes);
    return 0;
}

// main: pthread_create() failed: Resource temporarily unavailable