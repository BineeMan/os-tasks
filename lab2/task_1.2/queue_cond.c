#define _GNU_SOURCE
#include "queue_cond.h"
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
    err = pthread_cond_init(&q->cond_read, NULL);
    if (err != 0) {
        printf("queue_init: pthread_cond_init(read) failed: %s\n", strerror(err));
        pthread_mutex_destroy(&q->lock);
        free(q);
        abort();
    }
    err = pthread_cond_init(&q->cond_write, NULL);
    if (err != 0) {
        printf("queue_init: pthread_cond_init(write) failed: %s\n", strerror(err));
        pthread_cond_destroy(&q->cond_read);
        pthread_mutex_destroy(&q->lock);
        free(q);
        abort();
    }

    err = pthread_create(&q->qmonitor_tid, NULL, qmonitor, q);
    if (err != 0) {
        printf("queue_init: pthread_create failed: %s\n", strerror(err));
        pthread_cond_destroy(&q->cond_read);
        pthread_cond_destroy(&q->cond_write);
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

    err = pthread_cond_destroy(&q->cond_read);
    if (err != 0) {
        printf("queue_destroy: pthread_cond_destroy(read) failed: %s\n", strerror(err));
    }
    err = pthread_cond_destroy(&q->cond_write);
    if (err != 0) {
        printf("queue_destroy: pthread_cond_destroy(write) failed: %s\n", strerror(err));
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

    err = pthread_mutex_lock(&q->lock);
    if (err != 0) {
        printf("queue_add: pthread_mutex_lock failed: %s\n", strerror(err));
        free(new_node);
        abort();
    }
    q->add_attempts++;

    while (q->count == q->max_count) {
        err = pthread_cond_wait(&q->cond_write, &q->lock);
        if (err != 0) {
            printf("queue_add: pthread_cond_wait failed: %s\n", strerror(err));
            pthread_mutex_unlock(&q->lock);
            free(new_node);
            abort();
        }
    }

    if (!q->first) {
        q->first = q->last = new_node;
    } else {
        q->last->next = new_node;
        q->last = new_node;
    }

    q->count++;
    q->add_count++;

    err = pthread_cond_signal(&q->cond_read);
    if (err != 0) {
        printf("queue_add: pthread_cond_signal failed: %s\n", strerror(err));
    }
    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_add: pthread_mutex_unlock failed: %s\n", strerror(err));
    }

    return 1;
}

int queue_get(queue_t* q, int* val) {
    int err;
    err = pthread_mutex_lock(&q->lock);
    if (err != 0) {
        printf("queue_get: pthread_mutex_lock failed: %s\n", strerror(err));
        abort();
    }
    q->get_attempts++;

    while (q->count == 0) {
        err = pthread_cond_wait(&q->cond_read, &q->lock);
        if (err != 0) {
            printf("queue_get: pthread_cond_wait failed: %s\n", strerror(err));
            pthread_mutex_unlock(&q->lock);
            abort();
        }
    }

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

    err = pthread_cond_signal(&q->cond_write);
    if (err != 0) {
        printf("queue_get: pthread_cond_signal failed: %s\n", strerror(err));
    }

    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_get: pthread_mutex_unlock failed: %s\n", strerror(err));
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