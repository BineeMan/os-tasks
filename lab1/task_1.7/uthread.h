#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>

#define STACK_SIZE (64 * 1024)

typedef void* (*start_routine_t)(void*);

typedef enum {
    UTHREAD_READY,
    UTHREAD_RUNNING,
    UTHREAD_FINISHED,
    UTHREAD_CANCELLED
} uthread_state_t;

typedef struct uthread {
    int id;
    ucontext_t context;
    void* stack;
    uthread_state_t state;
} uthread_t;

int uthread_create(uthread_t* thread, start_routine_t start_routine, void* arg);

void uthread_yield();

void uthread_run();

void uthread_cancel(uthread_t* uthread);
