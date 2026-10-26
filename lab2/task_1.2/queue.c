#define _GNU_SOURCE
#include "queue.h"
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

#if defined(USE_SPINLOCK)
    err = pthread_spin_init(&q->lock, PTHREAD_PROCESS_PRIVATE);
    if (err != 0) {
        printf("queue_init: pthread_spin_init failed: %s\n", strerror(err));
        free(q);
        abort();
    }

#elif defined(USE_MUTEX)
    err = pthread_mutex_init(&q->lock, NULL);
    if (err != 0) {
        printf("queue_init: pthread_mutex_init failed: %s\n", strerror(err));
        free(q);
        abort();
    }

#elif defined(USE_COND)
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

#elif defined(USE_SEM)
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
#endif

    err = pthread_create(&q->qmonitor_tid, NULL, qmonitor, q);
    if (err != 0) {
        printf("queue_init: pthread_create failed: %s\n", strerror(err));
#if defined(USE_SPINLOCK)
        pthread_spin_destroy(&q->lock);
#elif defined(USE_MUTEX)
        pthread_mutex_destroy(&q->lock);
#elif defined(USE_COND)
        pthread_cond_destroy(&q->cond_read);
        pthread_cond_destroy(&q->cond_write);
        pthread_mutex_destroy(&q->lock);
#elif defined(USE_SEM)
        sem_destroy(&q->sem_free);
        sem_destroy(&q->sem_busy);
        pthread_mutex_destroy(&q->lock);
#endif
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

#if defined(USE_SPINLOCK)
    err = pthread_spin_destroy(&q->lock);
    if (err != 0) {
        printf("queue_destroy: pthread_spin_destroy failed: %s\n", strerror(err));
    }

#elif defined(USE_MUTEX)
    err = pthread_mutex_destroy(&q->lock);
    if (err != 0) {
        printf("queue_destroy: pthread_mutex_destroy failed: %s\n", strerror(err));
    }

#elif defined(USE_COND)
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

#elif defined(USE_SEM)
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
#endif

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

#if defined(USE_SPINLOCK)
    err = pthread_spin_lock(&q->lock);
    if (err != 0) {
        printf("queue_add: pthread_spin_lock failed: %s\n", strerror(err));
        free(new_node);
        abort();
    }
    q->add_attempts++;
    assert(q->count <= q->max_count);

    if (q->count == q->max_count) {
        err = pthread_spin_unlock(&q->lock);
        if (err != 0) {
            printf("queue_add: pthread_spin_unlock failed: %s\n", strerror(err));
        }
        free(new_node);
        return 0;
    }

#elif defined(USE_MUTEX)
    err = pthread_mutex_lock(&q->lock);
    if (err != 0) {
        printf("queue_add: pthread_mutex_lock failed: %s\n", strerror(err));
        free(new_node);
        abort();
    }
    q->add_attempts++;
    assert(q->count <= q->max_count);

    if (q->count == q->max_count) {
        err = pthread_mutex_unlock(&q->lock);
        if (err != 0) {
            printf("queue_add: pthread_mutex_unlock failed: %s\n", strerror(err));
        }
        free(new_node);
        return 0;
    }

#elif defined(USE_COND)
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

#elif defined(USE_SEM)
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
#endif

    if (!q->first) {
        q->first = q->last = new_node;
    } else {
        q->last->next = new_node;
        q->last = new_node;
    }

    q->count++;
    q->add_count++;

#if defined(USE_SPINLOCK)
    err = pthread_spin_unlock(&q->lock);
    if (err != 0) {
        printf("queue_add: pthread_spin_unlock failed: %s\n", strerror(err));
    }

#elif defined(USE_MUTEX)
    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_add: pthread_mutex_unlock failed: %s\n", strerror(err));
    }

#elif defined(USE_COND)
    err = pthread_cond_signal(&q->cond_read);
    if (err != 0) {
        printf("queue_add: pthread_cond_signal failed: %s\n", strerror(err));
    }
    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_add: pthread_mutex_unlock failed: %s\n", strerror(err));
    }

#elif defined(USE_SEM)
    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_add: pthread_mutex_unlock failed: %s\n", strerror(err));
    }
    if (sem_post(&q->sem_busy) != 0) {
        perror("queue_add: sem_post(busy) failed");
    }
#endif

    return 1;
}

int queue_get(queue_t* q, int* val) {
    int err;

#if defined(USE_SPINLOCK)
    err = pthread_spin_lock(&q->lock);
    if (err != 0) {
        printf("queue_get: pthread_spin_lock failed: %s\n", strerror(err));
        abort();
    }
    q->get_attempts++;
    assert(q->count >= 0);

    if (q->count == 0) {
        err = pthread_spin_unlock(&q->lock);
        if (err != 0) {
            printf("queue_get: pthread_spin_unlock failed: %s\n", strerror(err));
        }
        return 0;
    }

#elif defined(USE_MUTEX)
    err = pthread_mutex_lock(&q->lock);
    if (err != 0) {
        printf("queue_get: pthread_mutex_lock failed: %s\n", strerror(err));
        abort();
    }
    q->get_attempts++;
    assert(q->count >= 0);

    if (q->count == 0) {
        err = pthread_mutex_unlock(&q->lock);
        if (err != 0) {
            printf("queue_get: pthread_mutex_unlock failed: %s\n", strerror(err));
        }
        return 0;
    }

#elif defined(USE_COND)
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

#elif defined(USE_SEM)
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
#endif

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

#if defined(USE_SPINLOCK)
    err = pthread_spin_unlock(&q->lock);
    if (err != 0) {
        printf("queue_get: pthread_spin_unlock failed: %s\n", strerror(err));
    }

#elif defined(USE_MUTEX)
    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_get: pthread_mutex_unlock failed: %s\n", strerror(err));
    }

#elif defined(USE_COND)
    err = pthread_cond_signal(&q->cond_write);
    if (err != 0) {
        printf("queue_get: pthread_cond_signal failed: %s\n", strerror(err));
    }

    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_get: pthread_mutex_unlock failed: %s\n", strerror(err));
    }

#elif defined(USE_SEM)
    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_get: pthread_mutex_unlock failed: %s\n", strerror(err));
    }
    if (sem_post(&q->sem_free) != 0) {
        perror("queue_get: sem_post(free) failed");
    }
#endif

    free(tmp);
    return 1;
}

void queue_print_stats(queue_t* q) {
    int err;

#if defined(USE_SPINLOCK)
    err = pthread_spin_lock(&q->lock);
    if (err != 0) {
        printf("queue_print_stats: pthread_spin_lock failed: %s\n", strerror(err));
        return;
    }
#else
    err = pthread_mutex_lock(&q->lock);
    if (err != 0) {
        printf("queue_print_stats: pthread_mutex_lock failed: %s\n", strerror(err));
        return;
    }
#endif

    printf("queue stats: current size %d; attempts: (%ld %ld %ld); counts (%ld "
           "%ld %ld)\n",
           q->count, q->add_attempts, q->get_attempts,
           q->add_attempts - q->get_attempts, q->add_count, q->get_count,
           q->add_count - q->get_count);

#if defined(USE_SPINLOCK)
    err = pthread_spin_unlock(&q->lock);
    if (err != 0) {
        printf("queue_print_stats: pthread_spin_unlock failed: %s\n", strerror(err));
    }
#else
    err = pthread_mutex_unlock(&q->lock);
    if (err != 0) {
        printf("queue_print_stats: pthread_mutex_unlock failed: %s\n", strerror(err));
    }
#endif
}