#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

void* mythread(void* arg) {
    printf("mythread [%d %d %d]: Hello from mythread!\n", getpid(), getppid(),
           gettid());
    return NULL;
}

int main() {
    pthread_t tid[5];

    printf("main [%d %d %d]: Hello from main!\n", getpid(), getppid(),
           gettid());

    for (int i = 0; i < 5; i++) {
        int err = pthread_create(&tid[i], NULL, mythread, NULL);
        if (err) {
            printf("main: pthread_create() failed for thread %d: %s\n", i,
                   strerror(err));
            return -1;
        }
    }

    for (int i = 0; i < 5; i++) {
        int err = pthread_join(tid[i], NULL);
        if (err) {
            printf("main: pthread_join() failed for thread %d: %s\n", i,
                   strerror(err));
            return -1;
        }
    }
    return 0;
}