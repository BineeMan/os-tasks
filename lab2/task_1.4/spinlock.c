#define _GNU_SOURCE
#include "spinlock.h"

void spin_lock(spinlock_t* l) {
    while (cas_s(&l->locked, 0, 1) != 0) {

    }
}

void spin_unlock(spinlock_t* l) {
    __atomic_store_n(&l->locked, 0, __ATOMIC_RELEASE);
}