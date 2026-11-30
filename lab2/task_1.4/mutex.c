#define _GNU_SOURCE
#include "mutex.h"
#include <linux/futex.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <unistd.h>


long futex(int* uaddr, int op, int val) {
    return syscall(SYS_futex, uaddr, op, val, NULL, NULL, 0);
}

void mutex_lock(mutex_t* m) {
    int c = cas_m(&m->state, 0, 1); /* быстрый путь: без ядра */
    if (c != 0) {
        do {
            /* помечаем "есть ждущие" (1->2) и спим, пока state == 2 */
            if (c == 2 || cas_m(&m->state, 1, 2) != 0)
                futex(&m->state, FUTEX_WAIT_PRIVATE, 2);
            /* проснулись: пробуем взять, сразу в состояние 2,
               т.к. другие ждущие могли остаться */
        } while ((c = cas_m(&m->state, 0, 2)) != 0);
    }
}

void mutex_unlock(mutex_t* m) {
    if (__sync_fetch_and_sub(&m->state, 1) != 1) { /* было 2 */
        __atomic_store_n(&m->state, 0, __ATOMIC_RELEASE);
        futex(&m->state, FUTEX_WAKE_PRIVATE, 1); /* будим одного */
    }
}
