#pragma once
#define _GNU_SOURCE
#include <stddef.h>
#include "stdbool.h"

typedef void* (*start_routine_t)(void*);

typedef struct {
    int thread_id;
    start_routine_t start_routine;
    void* arg;
    void* return_value;
    volatile bool is_exited;
    void* stack_ptr;
    size_t stack_size;
} mythread_struct_t;

typedef mythread_struct_t* mythread_t;

int mythread_create(mythread_t* thread, start_routine_t start_routine,
                    void* arg);

int mythread_join(mythread_t thread, void** return_value);
