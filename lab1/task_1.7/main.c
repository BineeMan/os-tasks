#include "stdio.h"
#include "stdlib.h"
#include "uthread.h"

static uthread_t t1, t2, t3;

void* worker_1(void* arg) {
    (void)arg;
    for (int i = 1; i <= 6; i++) {
        printf("[Uthread 1] число: %d\n", i);
        if (i % 2 == 0) {
            uthread_yield();
        }
    }
    return NULL;
}

void* worker_2(void* arg) {
    (void)arg;
    for (int i = 10; i <= 60; i += 10) {
        printf("  [Uthread 2] число: %d\n", i);

        if (i == 30) {
            printf("  [Uthread 2] >>> ОТМЕНЯЮ Uthread 3 <<<\n");
            uthread_cancel(&t3);
        }

        if (i % 20 == 0) {
            uthread_yield();
        }
    }
    return NULL;
}

void* worker_3(void* arg) {
    (void)arg;
    for (int i = 100; i <= 600; i += 100) {
        printf("    [Uthread 3] число: %d\n", i);
        if (i % 200 == 0) {
            uthread_yield();
        }
    }
    return NULL;
}

int main(void) {
    t1.id = 1;
    t2.id = 2;
    t3.id = 3;

    printf("--- Старт теста ---\n");

    uthread_create(&t1, worker_1, NULL);
    uthread_create(&t2, worker_2, NULL);
    uthread_create(&t3, worker_3, NULL);

    uthread_run();

    printf("--- Тест успешно завершен ---\n");

    return 0;
}