#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void* doWork(void* arg) {
    printf("mythread [%d %d %d]: Hello from mythread!\n", getpid(), getppid(),
           gettid());
    int* val = malloc(sizeof(int));
    *val = 42;
    return (void*)val;
}

int main() {
    pthread_t tid;

    printf("main [%d %d %d]: Hello from main!\n", getpid(), getppid(),
           gettid());

    int err = pthread_create(&tid, NULL, doWork, NULL);
    if (err) {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }

    printf("in main create new thread with tid %ld\n", tid);

    void* thread_result;

    err = pthread_join(tid, &thread_result);
    if (err) {
        return -1;
    }
    if (thread_result == NULL) {
        return -1;
    }

    printf("thread_result = %d\n", *(int*)thread_result);

    free(thread_result);

    return 0;
}