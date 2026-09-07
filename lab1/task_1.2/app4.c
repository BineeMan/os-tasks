#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

void* doWork(void* arg) {
    printf("mythread tid = %ld\n", pthread_self());
    return NULL;
}

int main() {
    pthread_t tid;

    printf("main [%d %d %d]: Hello from main!\n", getpid(), getppid(),
           gettid());

    while (1) {
        int err = pthread_create(&tid, NULL, doWork, NULL);
        if (err) {
            return -1;
        }
    }
    return 0;
}