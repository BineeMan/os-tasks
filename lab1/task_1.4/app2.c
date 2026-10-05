#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

void* doWork(void* arg) {
    //pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, NULL);
    int i = 0;
    while (1) {
        i++;
        //pthread_testcancel();
    }
    return NULL;
}

int main() {
    pthread_t thread;
    if (pthread_create(&thread, NULL, doWork, NULL) != 0) {
        perror("pthread_create");
        exit(1);
    }

    sleep(1);
    if (pthread_cancel(thread) != 0) { 
        perror("pthread_cancel");
    }
    printf("Thread cancelled\n");

    if (pthread_join(thread, NULL) != 0) {
        perror("pthread_join");
    }
    printf("End\n");
    return 0;
}