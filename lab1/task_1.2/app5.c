#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

void* doWork(void* arg) {
    //printf("mythread tid = %d\n", gettid());
    //sleep(1);
    return NULL;
}

int main() {
    pthread_t tid;
    int err;

    int i = 0;
    while (1) {
        err = pthread_create(&tid, NULL, doWork, NULL);
        if (err) {
            printf("%s", strerror(err));
            printf("%d\n", i);
            return -1;
        }
        i++;
    }
    return 0;
}