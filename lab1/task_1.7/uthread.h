#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>

#define STACK_SIZE (64 * 1024) // Размер стека потока (64 КБ)

typedef void* (*start_routine_t)(void*);

// Блок управления потоком (TCB)
typedef struct uthread {
    int id;
    ucontext_t context;
    void* stack;
    uthread_state_t state;
} uthread_t;

int uthread_create(uthread_t *thread, start_routine_t start_routine, void *arg);

