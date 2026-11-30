#pragma once

typedef struct {
    int state;
} mutex_t;

static inline int cas_m(int* addr, int expected, int desired) {
    return __sync_val_compare_and_swap(addr, expected, desired);
}

long futex(int* uaddr, int op, int val);

void mutex_lock(mutex_t* m);

void mutex_unlock(mutex_t* m);