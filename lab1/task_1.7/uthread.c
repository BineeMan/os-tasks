#define _GNU_SOURCE
#include "uthread.h"
#include "assert.h"

typedef struct node {
    uthread_t* uthread;
    struct node* next;
} node_t;

typedef struct {
    node_t* head;
    node_t* tail;
} queue_t;

static void queue_push(queue_t* q, uthread_t* uthread) {
    node_t* new_node = (node_t*)malloc(sizeof(node_t));
    new_node->uthread = uthread;
    new_node->next = NULL;
    if (q->tail) {
        q->tail->next = new_node;
    } else {
        q->head = new_node;
    }
    q->tail = new_node;
}

static uthread_t* queue_pop(queue_t* q) {
    if (!q->head) {
        return NULL;
    }
    node_t* temp = q->head;
    uthread_t* uthread = temp->uthread;
    q->head = q->head->next;
    if (!q->head)
        q->tail = NULL;
    free(temp);
    return uthread;
}

static int queue_is_empty(queue_t* q) { 
    return q->head == NULL; 
}

static ucontext_t scheduler_context;
static uthread_t* current_uthread = NULL;
static queue_t uthread_queue = {NULL, NULL};

static void uthread_job(void* (*start_routine)(void*), void* arg) {
    start_routine(arg);
    current_uthread->state = UTHREAD_FINISHED;
    setcontext(&scheduler_context);
}

int uthread_create(uthread_t* uthread, start_routine_t start_routine,
                   void* arg) {
    if (!uthread || !start_routine) {
        return -1;
    }

    if (getcontext(&uthread->context) == -1) {
        return -1;
    }

    uthread->stack = malloc(STACK_SIZE);
    if (!uthread->stack) {
        return -1;
    }

    uthread->context.uc_stack.ss_sp = uthread->stack;
    uthread->context.uc_stack.ss_size = STACK_SIZE;
    uthread->context.uc_stack.ss_flags = 0;
    uthread->context.uc_link = NULL;

    makecontext(&uthread->context, (void (*)(void))uthread_job, 2,
                start_routine, arg);
    uthread->state = UTHREAD_READY;

    queue_push(&uthread_queue, uthread);

    return 0;
}

void uthread_yield() {
    assert(current_uthread);
    current_uthread->state = UTHREAD_READY;
    swapcontext(&current_uthread->context, &scheduler_context);
}

void uthread_run() {
    while (!queue_is_empty(&uthread_queue)) {
        current_uthread = queue_pop(&uthread_queue);
        if (current_uthread->state == UTHREAD_CANCELLED) {
            free(current_uthread->stack);
            continue;
        }
        assert(current_uthread);
        current_uthread->state = UTHREAD_RUNNING;
        swapcontext(&scheduler_context, &current_uthread->context);

        if (current_uthread->state == UTHREAD_FINISHED) {
            free(current_uthread->stack);
        } else {
            queue_push(&uthread_queue, current_uthread);
            current_uthread = NULL;
        }
    }
}

void uthread_cancel(uthread_t* uthread) {
    assert(uthread);
    assert(uthread->state != UTHREAD_FINISHED);
    if (uthread == current_uthread) {
        uthread->state = UTHREAD_FINISHED;
        setcontext(&scheduler_context);
    }
    else {
        uthread->state = UTHREAD_CANCELLED;
    }
}