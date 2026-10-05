#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <errno.h>

void sigintHandler(int signo) {
    printf("Thread 2 received SIGINT (%d)\n", signo);
}

void* doWorkThread1(void* args) {
    sigset_t mask;
    int err;
    sigfillset(&mask);
    err = pthread_sigmask(SIG_BLOCK, &mask, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_sigmask in thread 1: %s\n", strerror(err));
        return NULL;
    }

    pthread_kill(pthread_self(), SIGSEGV);
    printf("Thread 1 blocked all signals\n");

    return NULL;
}

void* doWorkThread2(void* args) {
    signal(SIGINT, sigintHandler);
    printf("Thread 2: Waiting for SIGINT (Ctrl+C)\n");
    return NULL;
}

void* doWorkThread3(void* args) {
    sigset_t mask;
    int err;
    
    sigemptyset(&mask);
    sigaddset(&mask, SIGQUIT);
    
    err = pthread_sigmask(SIG_BLOCK, &mask, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_sigmask in thread 3: %s\n", strerror(err));
        return NULL;
    }
    printf("Thread 3: Waiting for SIGQUIT (Ctrl+\\)\n");
    
    while (1) {
        int signo;
        err = sigwait(&mask, &signo);
        if (err != 0) {
            fprintf(stderr, "sigwait: %s\n", strerror(err));
            return NULL;
        }
        if (signo == SIGQUIT) {
            printf("Thread 3 received SIGQUIT\n");
            return NULL;
        }
    }
    return NULL;
}

int main() {
    pthread_t tid_1, tid_2, tid_3;
    int err;

    err = pthread_create(&tid_1, NULL, doWorkThread1, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_create: %s\n", strerror(err));
        return -1;
    }

    err = pthread_create(&tid_2, NULL, doWorkThread2, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_create: %s\n", strerror(err));
        return -1;
    }

    err = pthread_create(&tid_3, NULL, doWorkThread3, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_create: %s\n", strerror(err));
        return -1;
    }

    pthread_join(tid_1, NULL);
    pthread_join(tid_2, NULL);

    printf("Main: Sending SIGQUIT to thread3...\n");
    pthread_kill(tid_3, SIGQUIT);
    pthread_kill(tid_3, SIGQUIT);

    pthread_join(tid_3, NULL);
    return 0;
}