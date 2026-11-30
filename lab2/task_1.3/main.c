#define _GNU_SOURCE

#include "queue.h"

#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static const int LIST_SIZE = 1000;
static const unsigned int RUN_SECONDS = 10;

static List* list;
static atomic_int running = 1;

atomic_int thread1_iterations_count = 0;
atomic_int thread2_iterations_count = 0;
atomic_int thread3_iterations_count = 0;

atomic_int thread4_iterations_count = 0;
atomic_int thread5_iterations_count = 0;
atomic_int thread6_iterations_count = 0;

atomic_int thread1_pairs_count = 0;
atomic_int thread2_pairs_count = 0;
atomic_int thread3_pairs_count = 0;

atomic_int thread4_swaps_count = 0;
atomic_int thread5_swaps_count = 0;
atomic_int thread6_swaps_count = 0;

typedef enum { COMPARE_ASC, COMPARE_DESC, COMPARE_EQ } CompareMode;

typedef struct {
    CompareMode mode;
    atomic_int* iterations;
    atomic_int* pairs;
} CompareArgs;

typedef struct {
    atomic_int* iterations;
    atomic_int* swaps;
} ShuffleArgs;

void fill_list(List* list, int count) {
    char buff[STR_SIZE];

    assert(STR_SIZE >= 2);

    for (int i = 0; i < count; i++) {
        int len = rand() % (STR_SIZE - 1) + 1;

        memset(buff, 'a' + rand() % 26, len);
        buff[len] = '\0';

        list_push_front(list, buff);
    }
}

static int compare_matches(CompareMode mode, size_t prev_len, size_t cur_len) {
    switch (mode) {
    case COMPARE_ASC:
        return prev_len < cur_len;
    case COMPARE_DESC:
        return prev_len > cur_len;
    case COMPARE_EQ:
        return prev_len == cur_len;
    }
    return 0;
}

void* job_compare(void* arg) {
    CompareArgs* compare_arg = (CompareArgs*)arg;

    while (atomic_load(&running)) {
        pthread_mutex_lock(&list->mutex_head);

        Node* prev = list->first;
        assert(prev != NULL);

        pthread_mutex_lock(&prev->mutex);
        pthread_mutex_unlock(&list->mutex_head);

        Node* current = prev->next;
        int count = 0;

        while (current != NULL) {
            pthread_mutex_lock(&current->mutex);

            if (compare_matches(compare_arg->mode, strlen(prev->value),
                                strlen(current->value))) {
                count++;
            }

            pthread_mutex_unlock(&prev->mutex);

            prev = current;
            current = current->next;
        }

        pthread_mutex_unlock(&prev->mutex);

        atomic_store(compare_arg->pairs, count);
        atomic_fetch_add(compare_arg->iterations, 1);
    }

    return NULL;
}

void* job_shuffle(void* arg) {
    ShuffleArgs* argShuffle = (ShuffleArgs*)arg;
    unsigned int seed = (unsigned int)time(NULL);

    assert(list->size >= 3);

    while (atomic_load(&running)) {
        Node* prev = NULL;
        pthread_mutex_t* left_mutex = &list->mutex_head;

        pthread_mutex_lock(left_mutex);

        Node* a = list->first;
        if (a == NULL) {
            pthread_mutex_unlock(left_mutex);
            break;
        }
        pthread_mutex_lock(&a->mutex);

        Node* b = a->next;
        if (b == NULL) {
            pthread_mutex_unlock(&a->mutex);
            pthread_mutex_unlock(left_mutex);
            break;
        }
        pthread_mutex_lock(&b->mutex);

        while (1) {
            Node* new_prev;
            Node* new_a;

            if (rand_r(&seed) % 2 == 1) {
                if (prev != NULL) {
                    prev->next = b;
                } else {
                    list->first = b;
                }
                a->next = b->next;
                b->next = a;

                atomic_fetch_add(argShuffle->swaps, 1);

                new_prev = b;
                new_a = a;
            } else {
                new_prev = a;
                new_a = b;
            }

            Node* c = new_a->next;

            if (c == NULL) {
                pthread_mutex_unlock(&new_a->mutex);
                pthread_mutex_unlock(&new_prev->mutex);
                pthread_mutex_unlock(left_mutex);
                break;
            }

            pthread_mutex_lock(&c->mutex);
            pthread_mutex_unlock(left_mutex);

            prev = new_prev;
            left_mutex = &prev->mutex;
            a = new_a;
            b = c;
        }
        atomic_fetch_add(argShuffle->iterations, 1);
    }
    return NULL;
}

int main(void) {

    srand((unsigned int)time(NULL));

    list = list_init();

    assert(list != NULL);

    fill_list(list, 10);

    pthread_t t1, t2, t3;

    const int shuffle_thread_count = 3;

    pthread_t shufflers[shuffle_thread_count];

    CompareArgs cmp_args[8] = {
        {COMPARE_ASC, &thread1_iterations_count, &thread1_pairs_count},
        {COMPARE_DESC, &thread2_iterations_count, &thread2_pairs_count},
        {COMPARE_EQ, &thread3_iterations_count, &thread3_pairs_count},
    };

    ShuffleArgs shuf_args[] = {
        {&thread4_iterations_count, &thread4_swaps_count},
        {&thread5_iterations_count, &thread5_swaps_count},
        {&thread6_iterations_count, &thread6_swaps_count},
    };

    int err;

    err = pthread_create(&t1, NULL, job_compare, &cmp_args[0]);
    assert(err == 0);

    err = pthread_create(&t2, NULL, job_compare, &cmp_args[1]);
    assert(err == 0);

    err = pthread_create(&t3, NULL, job_compare, &cmp_args[2]);
    assert(err == 0);

    for (int i = 0; i < shuffle_thread_count; i++) {
        err = pthread_create(&shufflers[i], NULL, job_shuffle, &shuf_args[i]);
        assert(err == 0);
    }

    printf("Размер списка: %d\n", LIST_SIZE);

    printf("Время работы: %u секунд\n", RUN_SECONDS);

    sleep(RUN_SECONDS);

    atomic_store(&running, 0);

    err = pthread_join(t1, NULL);
    assert(err == 0);

    err = pthread_join(t2, NULL);
    assert(err == 0);

    err = pthread_join(t3, NULL);
    assert(err == 0);

    for (int i = 0; i < 3; i++) {
        err = pthread_join(shufflers[i], NULL);
        assert(err == 0);
    }

    printf("\n--- Анализ списка ---\n");

    printf("Поток 1: проходов = %d, пар по возрастанию = %d\n",
           atomic_load(&thread1_iterations_count),
           atomic_load(&thread1_pairs_count));

    printf("Поток 2: проходов = %d, пар по убыванию = %d\n",
           atomic_load(&thread2_iterations_count),
           atomic_load(&thread2_pairs_count));

    printf("Поток 3: проходов = %d, пар одинаковой длины = %d\n",
           atomic_load(&thread3_iterations_count),
           atomic_load(&thread3_pairs_count));

    printf("\n--- Перестановки ---\n");

    printf("Поток 4: проходов = %d, перестановок = %d\n",
           atomic_load(&thread4_iterations_count),
           atomic_load(&thread4_swaps_count));

    printf("Поток 5: проходов = %d, перестановок = %d\n",
           atomic_load(&thread5_iterations_count),
           atomic_load(&thread5_swaps_count));

    printf("Поток 6: проходов = %d, перестановок = %d\n",
           atomic_load(&thread6_iterations_count),
           atomic_load(&thread6_swaps_count));

    list_destroy(list);

    return 0;
}
