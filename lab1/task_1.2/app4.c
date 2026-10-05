#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

void* doWork(void* arg) {
    printf("mythread tid = %d\n", gettid());
    //pthread_detach(pthread_self());
    //sleep(100);
    return NULL;
}

int main() {
    pthread_t tid;

    printf("main [%d %d %d]: Hello from main!\n", getpid(), getppid(),
           gettid());

    int i = 0;
    while (1) {
        int err = pthread_create(&tid, NULL, doWork, NULL);
        if (err) {
            printf("%s", strerror(err));
            printf("%d\n", i);
            return -1;
        }
        i++;
    }
    return 0;
}