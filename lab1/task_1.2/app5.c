#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

void* doWork(void* arg) {
    printf("mythread tid = %d\n", gettid());
    pthread_detach(pthread_self());
    //sleep(999);
    return NULL;
}

int main() {
    pthread_t tid;
    int err;

    while (1) {
        err = pthread_create(&tid, NULL, doWork, NULL);
        if (err) {
            printf("main: pthread_create() failed: %s\n", strerror(err));
            return -1;
        }
    }
    return 0;
}