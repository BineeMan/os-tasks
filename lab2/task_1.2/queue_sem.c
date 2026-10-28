#define _GNU_SOURCE
#include "queue_sem.h"
#include "assert.h"

void* qmonitor(void* arg) {
    queue_t* q = (queue_t*)arg;
    printf("qmonitor: [%d %d %d]\n", getpid(), getppid(), gettid());

    while (1) {
        queue_print_stats(q);
        sleep(1);
    }
    return NULL;
}

queue_t* queue_init(int max_count) {
    int err;

    queue_t* q = malloc(sizeof(queue_t));
    if (!q) {
        perror("queue_init: malloc failed");
        abort();
    }

    q->first = NULL;
    q->last = NULL;
    q->max_count = max_count;
    q->count = 0;

    q->add_attempts = q->get_attempts = 0;
    q->add_count = q->get_count = 0;

    err = pthread_mutex_init(&q->lock, NULL);
    if (err != 0) {
        printf("queue_init: pthread_mutex_init failed: %s\n", strerror(err));
        free(q);
        abort();
    }
    if (sem_init(&q->sem_free, 0, max_count) != 0) {
        perror("queue_init: sem_init(free) failed");
        pthread_mutex_destroy(&q->lock);
        free(q);
        abort();
    }
    if (sem_init(&q->sem_busy, 0, 0) != 0) {
        perror("queue_init: sem_init(busy) failed");
        sem_destroy(&q->sem_free);
        pthread_mutex_destroy(&q->lock);
        free(q);
        abort();
    }

    err = pthread_create(&q->qmonitor_tid, NULL, qmonitor, q);
    if (err != 0) {
        printf("queue_init: pthread_create failed: %s\n", strerror(err));
        sem_destroy(&q->sem_free);
        sem_destroy(&q->sem_busy);
        pthread_mutex_destroy(&q->lock);
        free(q);
        abort();
    }

    return q;
}

void queue_destroy(queue_t* q) {
    if (!q) return;

    int err = pthread_cancel(q->qmonitor_tid);
    if (err != 0) {
        printf("queue_destroy: pthread_cancel failed: %s\n", strerror(err));
    }

    err = pthread_join(q->qmonitor_tid, NULL);
    if (err != 0) {
        printf("queue_destroy: pthread_join failed: %s\n", strerror(err));
    }

    qnode_t* node = q->first;
    while (node != NULL) {
        qnode_t* next = node->next;
        free(node);
        node = next;
    }

    if (sem_destroy(&q->sem_free) != 0) {
        perror("queue_destroy: sem_destroy(free) failed");
    }
    if (sem_destroy(&q->sem_busy) != 0) {
        perror("queue_destroy: sem_destroy(busy) failed");
    }
    err = pthread_mutex_destroy(&q->lock);
    if (err != 0) {
        printf("queue_destroy: pthread_mutex_destroy failed: %s\n", strerror(err));
    }

    free(q);
}

int queue_add(queue_t* q, int val) {
    int err;

    qnode_t* new_node = malloc(sizeof(qnode_t));
    if (!new_node) {
        perror("queue_add: malloc failed");
        abort();
    }
    new_node->val = val;
    new_node->next = NULL;

    if (sem_wait(&q->sem_free) != 0) {
        perror("queue_add: sem_wait(free) failed");
        free(new_node);
        abort();
    }
    err = pthread_mutex_lock(&q->lock);
    if (err != 0) {
        printf("queue_add: pthread_mutex_lock failed: %s\n", strerror(err));
        sem_post(&q->sem_free);
        free(new_node);
        abort();
    }
    q->add_attempts++;

    if (!q->first) {
        q->first = q->last = new_node;
    } else {
        q->last->next = new_node;
        q->last = new_node;
    }

    q->count++;
    q->add_count++;

    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_add: pthread_mutex_unlock failed: %s\n", strerror(err));
    }
    if (sem_post(&q->sem_busy) != 0) {
        perror("queue_add: sem_post(busy) failed");
    }

    return 1;
}

int queue_get(queue_t* q, int* val) {
    int err;
    if (sem_wait(&q->sem_busy) != 0) {
        perror("queue_get: sem_wait(busy) failed");
        abort();
    }
    err = pthread_mutex_lock(&q->lock);
    if (err != 0) {
        printf("queue_get: pthread_mutex_lock failed: %s\n", strerror(err));
        sem_post(&q->sem_busy);
        abort();
    }
    q->get_attempts++;

    qnode_t* tmp = q->first;
    if (val != NULL) {
        *val = tmp->val;
    }

    q->first = q->first->next;
    if (!q->first) {
        q->last = NULL;
    }

    q->count--;
    q->get_count++;

    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_get: pthread_mutex_unlock failed: %s\n", strerror(err));
    }
    if (sem_post(&q->sem_free) != 0) {
        perror("queue_get: sem_post(free) failed");
    }

    free(tmp);
    return 1;
}

void queue_print_stats(queue_t* q) {
    int err;


    err = pthread_mutex_lock(&q->lock);
    if (err != 0) {
        printf("queue_print_stats: pthread_mutex_lock failed: %s\n", strerror(err));
        return;
    }

    printf("queue stats: current size %d; attempts: (%ld %ld %ld); counts (%ld "
           "%ld %ld)\n",
           q->count, q->add_attempts, q->get_attempts,
           q->add_attempts - q->get_attempts, q->add_count, q->get_count,
           q->add_count - q->get_count);

    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_print_stats: pthread_mutex_unlock failed: %s\n", strerror(err));
    }
}