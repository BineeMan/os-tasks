#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

char** str_global;

void* doWork(void* arg) {
    printf("mythread [%d %d %d]: Hello from mythread!\n", getpid(), getppid(),
           gettid());
    char* str = malloc(sizeof(char) * 12);
    strcpy(str, "hello world");
    str_global = &str;
    sleep(5);
    return (void*)str;
}

int main() {
    pthread_t tid;
    int err;
    
    printf("main [%d %d %d]: Hello from main!\n", getpid(), getppid(),
           gettid());
    err = pthread_create(&tid, NULL, doWork, NULL);

    if (err) {
        printf("main: pthread_create() failed: %s\n", strerror(err));
        return -1;
    }

    printf("in main create new thread with tid %ld\n", tid);
    sleep(2);
    printf("------ str_global = %s\n", *str_global);

    void* thread_result;
    err = pthread_join(tid, &thread_result);
    printf("------ str_global2 = %s\n", *str_global);

    if (err) {
        printf("main: pthread_join() failed: %s\n", strerror(err));
        return -1;
    }

    if (thread_result == NULL) {
        printf("main: thread returned NULL\n");
        return -1;
    }

    printf("Thread returned: %s\n", (char*)thread_result);
    free(thread_result);

    return 0;
}