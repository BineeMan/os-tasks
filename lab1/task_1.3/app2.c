#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

typedef struct {
    int param1;
    char* param2;
} MyStruct;

void* doWork(void* arg) {
    MyStruct* input_args = (MyStruct*)arg;

    printf("mythread thread = %d, params: %d, %s\n", gettid(), input_args->param1,
           input_args->param2);

    free(input_args);

    return NULL;
}

int main() {
    pthread_t thread;
    int err;
    printf("main [%d %d %d]: Hello from main!\n", getpid(), getppid(),
           gettid());
    MyStruct* args = malloc(sizeof(MyStruct));
    args->param1 = 42;
    args->param2 = "hello world";

    err = pthread_create(&thread, NULL, doWork, args);
    if (err) {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        free(args);
        return -1;
    }

    printf("main: created thread with thread %ld\n", thread);
    pthread_detach(thread);
    pthread_exit(NULL);
    return 0;
}