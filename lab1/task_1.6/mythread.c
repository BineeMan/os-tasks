#include "mythread.h"
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define PAGE_SIZE_BYTES 4096
#define STACK_SIZE_BYTES (PAGE_SIZE_BYTES * 8)
#define GUARD_PAGE PAGE_SIZE_BYTES

static int thread_count = 0;

int mythread_startup(void* arg) {
    mythread_struct_t* mythread = (mythread_struct_t*)arg;
    mythread->return_value = mythread->start_routine(mythread->arg);
    mythread->is_exited = true;
    return 0;
}

int create_stack(void** stack_ptr, size_t size) {
    size_t total_size = size + GUARD_PAGE;
    *stack_ptr = mmap(NULL, total_size, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    if (*stack_ptr == MAP_FAILED) {
        printf("create_stack: failed mmap: %s\n", strerror(errno));
        return -1;
    }
    if (mprotect(*stack_ptr, GUARD_PAGE, PROT_NONE) == -1) {
        printf("create_stack: failed mprotect: %s\n", strerror(errno));
        munmap(*stack_ptr, total_size);
        return -1;
    }
    //memset((char*)*stack_ptr + GUARD_PAGE, 0x7f, size);
    return 0;
}

int mythread_create(mythread_t* thread, start_routine_t start_routine,
                    void* arg) {
    if (start_routine == NULL) {
        printf("mythread_create: start_routine is NULL\n");
        return -1;
    }
    void* thread_stack = NULL;
    int err = create_stack(&thread_stack, STACK_SIZE_BYTES);
    if (err == -1) {
        return -1;
    }
    mythread_struct_t* mythread =
        (mythread_struct_t*)malloc(sizeof(mythread_struct_t));
    if (!mythread) {
        printf("mythread_create: malloc failed\n");
        munmap(thread_stack, STACK_SIZE_BYTES + GUARD_PAGE);
    }

    mythread->thread_id = thread_count++;
    mythread->start_routine = start_routine;
    mythread->arg = arg;
    mythread->is_exited = false;
    mythread->return_value = NULL;
    mythread->stack_ptr = thread_stack;
    mythread->stack_size = STACK_SIZE_BYTES + GUARD_PAGE;

    void* stack_top_address = (char*)thread_stack + STACK_SIZE_BYTES + GUARD_PAGE;
    stack_top_address = (void*)((unsigned long)stack_top_address & ~0xF);

    int child_pid =
        clone(mythread_startup, stack_top_address,
              CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD,
              (void*)mythread);

    if (child_pid == -1) {
        printf("mythread_create: clone failed: %s\n", strerror(errno));
        free(mythread);
        munmap(thread_stack, STACK_SIZE_BYTES + GUARD_PAGE);
        return -1;
    }
    *thread = mythread;
    return 0;
}

int mythread_join(mythread_t thread, void** return_value) {
    mythread_struct_t* mythread = thread;
    while (!mythread->is_exited) {
        usleep(1000);
    }
    if (return_value) {
        *return_value = mythread->return_value;
    }
    //usleep(500);
    if (mythread->stack_ptr) {
        munmap(mythread->stack_ptr, mythread->stack_size);
    }
    free(mythread);
    return 0;
}