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
    printf("mythread thread = %d, params: %d, %s\n", 
        gettid(), input_args->param1, input_args->param2);
    return NULL;
}

int main() {
    pthread_t thread;
    printf("main [%d %d %d]: Hello from main!\n", 
        getpid(), 
        getppid(),
        gettid());

    MyStruct args;
    args.param1 = 67;
    args.param2 = "hello world";

    if (pthread_create(&thread, NULL, doWork, &args) != 0) {
        return -1;
    }

    printf("main: created thread with thread %ld\n", thread);

    int err = pthread_join(thread, NULL);
    if (err) {
        printf("main: pthread_join() failed: %s\n", strerror(err));
        return -1;
    }
    return 0;
}