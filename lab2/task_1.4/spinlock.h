#pragma once

typedef struct {
    int locked;
} spinlock_t; /* 0 - свободен, 1 - занят */

static inline int cas_s(int* addr, int expected, int desired) {
    return __sync_val_compare_and_swap(addr, expected, desired);
}

void spin_lock(spinlock_t* l);

void spin_unlock(spinlock_t* l);