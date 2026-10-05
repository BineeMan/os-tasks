#define _GNU_SOURCE
#include "mythread.h"
#include <stdint.h>
#include <stdio.h>

void* worker(void* arg) {
    int n = *(int*)arg;
    printf("[Thread %d] start, arg = %d\n", n, n);
    int result = n * n;
    printf("[Thread %d] завершился, возвращаю %d\n", n, result);

    return (void*)(intptr_t)result;
}

int main(void) {
    mythread_t threads[3];
    int args[3] = {2, 3, 4};

    for (int i = 0; i < 3; i++) {
        int err = mythread_create(&threads[i], worker, (void*)&args[i]);
        if (err != 0) {
            printf("mythread_create failed\n");
            return -1;
        }
    }

    for (int i = 0; i < 3; i++) {
        void* ret;
        mythread_join(threads[i], &ret);
        printf("main: поток %d вернул %d\n", i, (int)(intptr_t)ret);
    }

    printf("End \n");
    return 0;
}