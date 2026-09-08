#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <stdlib.h>

void clean(void* args) {
    free(args);
    printf("cleaned\n");
}

void* doWork(void* arg) {
    char str_stack[] = "Hello world!";
    
    char* str = malloc(sizeof(char) * strlen(str_stack));
    strcpy(str, str_stack);
    pthread_cleanup_push(clean, str);
    while (1) {
        printf("%s\n", str);
    }
    pthread_cleanup_pop(1);
    
    return NULL;
}

int main() {
    pthread_t thread;

    if (pthread_create(&thread, NULL, doWork, NULL) != 0){
        perror("pthread_create");
    }
    
    sleep(1);

    if (pthread_cancel(thread) != 0) {
        perror("pthread_cancel");
    }
    
    if (pthread_join(thread, NULL) != 0) {
        perror("pthread_join");
    }

    printf("End\n");
    return 0;

}