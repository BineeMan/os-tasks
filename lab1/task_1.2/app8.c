#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

void* doWork(void* arg) {
    // printf("mythread tid = %d\n", gettid());
    pthread_detach(pthread_self());
    printf("mythread tid = %ld\n", pthread_self());
    sleep(5);
    return NULL;
}

int main() {
    pthread_t tid;
    int err;

    err = pthread_create(&tid, NULL, doWork, NULL);
    if (err) {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }
    sleep(2);
    err = pthread_join(tid, NULL);
    if (err != 0) {
        printf("main: pthread_join() failed: %s\n", strerror(err));
        return -1;
    }

    return 0;

}

// main: pthread_create() failed: Resource temporarily unavailable