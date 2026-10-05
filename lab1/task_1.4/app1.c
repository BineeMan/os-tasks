#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

void* doWork(void* arg) {
    while (1) {
        printf("Hello world\n");
    }
    return NULL;
}

int main() {
    pthread_t thread;
    if (pthread_create(&thread, NULL, doWork, NULL) != 0) {
        return -1;
    }

    sleep(1);
    if (pthread_cancel(thread) != 0) {
        printf("pthread_cancel");
    }
    
    if (pthread_join(thread, NULL) != 0) {
        printf("pthread_join");
    }
    printf("Thread cancelled\n");
    
    return 0;
}