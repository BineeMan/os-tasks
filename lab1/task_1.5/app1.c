#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void sigint_handler(int signum) { printf("[Thread 2] SIGINT %d\n", gettid()); }

// Поток 1: Блокирует получение всех сигналов
void* thread1_func(void* arg) {
    sigset_t mask;
    int err;

    sigfillset(&mask);

    err = pthread_sigmask(SIG_SETMASK, &mask, NULL);
    if (err != 0) {
        printf("[Thread 1] pthread_sigmask: %s\n", strerror(err));
        return NULL;
    }

    printf("[Thread 1] все сигналы заблокированы %d \n", gettid());
    sleep(999);
    return NULL;
}

// Поток 2: Принимает SIGINT с помощью обработчика
void* thread2_func(void* arg) {
    sigset_t mask;
    int err;

    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);

    err = pthread_sigmask(SIG_UNBLOCK, &mask, NULL);
    if (err != 0) {
        printf("[Thread 2] pthread_sigmask: %s\n", strerror(err));
        return NULL;
    }

    signal(SIGINT, sigint_handler);

    printf("[Thread 2] ожидаем SIGINT %d \n", gettid());
    while (1) {
        sleep(999);
    }
    return NULL;
}

// Поток 3: Принимает SIGQUIT с помощью функции sigwait()
void* thread3_func(void* arg) {
    sigset_t mask;
    int err;
    int sig;

    sigemptyset(&mask);
    sigaddset(&mask, SIGQUIT);
    pthread_sigmask(SIG_BLOCK, &mask, NULL);

    printf("[Thread 3] Запущен (ожидает SIGQUIT (Ctrl+z)) %d.\n", gettid());

    while (1) {
        err = sigwait(&mask, &sig);
        if (err != 0) {
            printf("[Thread 3] sigwait: %s\n", strerror(err));
            return NULL;
        }

        printf("[Thread 3] Получен сигнал %d, TID %d\n", sig, gettid());
    }
    return NULL;
}

int main() {
    pthread_t t1, t2, t3;
    sigset_t main_mask;
    int err;

    printf("Main tid %d\n", getpid());
    sigemptyset(&main_mask);
    sigaddset(&main_mask, SIGINT);
    sigaddset(&main_mask, SIGQUIT);
    sigaddset(&main_mask, SIGUSR1);
    err = pthread_sigmask(SIG_BLOCK, &main_mask, NULL);
    if (err != 0) {
        printf("main: pthread_sigmask: %s\n", strerror(err));
        return -1;
    }

    err = pthread_create(&t1, NULL, thread1_func, NULL);
    if (err != 0) {
        printf("main: pthread_create t1: %s\n", strerror(err));
        return -1;
    }

    err = pthread_create(&t2, NULL, thread2_func, NULL);
    if (err != 0) {
        printf("main: pthread_create t2: %s\n", strerror(err));
        return -1;
    }

    err = pthread_create(&t3, NULL, thread3_func, NULL);
    if (err != 0) {
        printf("main: pthread_create t3: %s\n", strerror(err));
        return -1;
    }

    printf("Main thread (PID: %d).\n", getpid());

    err = pthread_join(t1, NULL);
    if (err != 0) {
        printf("main: pthread_join t1: %s\n", strerror(err));
        return -1;
    }

    err = pthread_join(t2, NULL);
    if (err != 0) {
        printf("main: pthread_join t2: %s\n", strerror(err));
        return -1;
    }

    err = pthread_join(t3, NULL);
    if (err != 0) {
        printf("main: pthread_join t3: %s\n", strerror(err));
        return -1;
    }

    return 0;
}