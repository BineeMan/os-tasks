#define _GNU_SOURCE

#include "queue.h"

#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static const int LIST_SIZE = 1000;
static const unsigned int RUN_SECONDS = 5;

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

void* job1(void* arg) {
    (void)arg;

    while (atomic_load(&running)) {
        pthread_mutex_lock(&list->mutex_head);

        Node* prev = list->first;
        assert(prev != NULL);

        pthread_mutex_lock(&prev->mutex);
        pthread_mutex_unlock(&list->mutex_head);

        Node* cur = prev->next;
        int count = 0;

        while (cur != NULL) {
            pthread_mutex_lock(&cur->mutex);

            if (strlen(prev->value) < strlen(cur->value)) {
                count++;
            }

            pthread_mutex_unlock(&prev->mutex);

            prev = cur;
            cur = cur->next;
        }

        pthread_mutex_unlock(&prev->mutex);

        atomic_store(&thread1_pairs_count, count);
        atomic_fetch_add(&thread1_iterations_count, 1);
    }

    return NULL;
}

void* job2(void* arg) {
    (void)arg;

    while (atomic_load(&running)) {
        pthread_mutex_lock(&list->mutex_head);

        Node* prev = list->first;
        assert(prev != NULL);

        pthread_mutex_lock(&prev->mutex);
        pthread_mutex_unlock(&list->mutex_head);

        Node* cur = prev->next;
        int count = 0;

        while (cur != NULL) {
            pthread_mutex_lock(&cur->mutex);

            if (strlen(prev->value) > strlen(cur->value)) {
                count++;
            }

            pthread_mutex_unlock(&prev->mutex);

            prev = cur;
            cur = cur->next;
        }

        pthread_mutex_unlock(&prev->mutex);

        atomic_store(&thread2_pairs_count, count);
        atomic_fetch_add(&thread2_iterations_count, 1);
    }

    return NULL;
}

void* job3(void* arg) {
    (void)arg;

    while (atomic_load(&running)) {
        pthread_mutex_lock(&list->mutex_head);

        Node* prev = list->first;
        assert(prev != NULL);

        pthread_mutex_lock(&prev->mutex);
        pthread_mutex_unlock(&list->mutex_head);

        Node* cur = prev->next;
        int count = 0;

        while (cur != NULL) {
            pthread_mutex_lock(&cur->mutex);

            if (strlen(prev->value) == strlen(cur->value)) {
                count++;
            }

            pthread_mutex_unlock(&prev->mutex);

            prev = cur;
            cur = cur->next;
        }

        pthread_mutex_unlock(&prev->mutex);

        atomic_store(&thread3_pairs_count, count);
        atomic_fetch_add(&thread3_iterations_count, 1);
    }

    return NULL;
}

void* job4(void* arg) {
    (void)arg;

    unsigned int seed = (unsigned int)time(NULL) ^ 0x12345678u;

    assert(list->size >= 3);

    while (atomic_load(&running)) {
        Node* prev = NULL;

        while (1) {
            pthread_mutex_t* left_mutex =
                prev ? &prev->mutex : &list->mutex_head;

            pthread_mutex_lock(left_mutex);

            Node* a = prev ? prev->next : list->first;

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

            if (rand_r(&seed) % 2 == 1) {
                if (prev != NULL) {
                    prev->next = b;
                } else {
                    list->first = b;
                }

                a->next = b->next;
                b->next = a;

                atomic_fetch_add(&thread4_swaps_count, 1);

                prev = b;
            } else {
                prev = a;
            }

            pthread_mutex_unlock(&b->mutex);
            pthread_mutex_unlock(&a->mutex);
            pthread_mutex_unlock(left_mutex);
        }

        atomic_fetch_add(&thread4_iterations_count, 1);
    }

    return NULL;
}


void* job5(void* arg) {
    (void)arg;

    unsigned int seed = time(NULL);

    assert(list->size >= 3);

    while (atomic_load(&running)) {
        Node* prev = NULL;

        while (1) {
            pthread_mutex_t* left_mutex =
                prev ? &prev->mutex : &list->mutex_head;

            pthread_mutex_lock(left_mutex);

            Node* a = prev ? prev->next : list->first;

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

            if (rand_r(&seed) % 2 == 1) {
                if (prev != NULL) {
                    prev->next = b;
                } else {
                    list->first = b;
                }

                a->next = b->next;
                b->next = a;

                atomic_fetch_add(&thread5_swaps_count, 1);

                prev = b;
            } else {
                prev = a;
            }

            pthread_mutex_unlock(&b->mutex);
            pthread_mutex_unlock(&a->mutex);
            pthread_mutex_unlock(left_mutex);
        }

        atomic_fetch_add(&thread5_iterations_count, 1);
    }

    return NULL;
}


/* Поток 6: случайная перестановка соседних узлов */
void* job6(void* arg) {
    (void)arg;

    unsigned int seed = (unsigned int)time(NULL) ^ 0x3456789Au;

    assert(list->size >= 3);

    while (atomic_load(&running)) {
        Node* prev = NULL;

        while (1) {
            pthread_mutex_t* left_mutex =
                prev ? &prev->mutex : &list->mutex_head;

            pthread_mutex_lock(left_mutex);

            Node* a = prev ? prev->next : list->first;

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

            if (rand_r(&seed) % 2 == 1) {
                if (prev != NULL) {
                    prev->next = b;
                } else {
                    list->first = b;
                }

                a->next = b->next;
                b->next = a;

                atomic_fetch_add(&thread6_swaps_count, 1);

                prev = b;
            } else {
                prev = a;
            }

            pthread_mutex_unlock(&b->mutex);
            pthread_mutex_unlock(&a->mutex);
            pthread_mutex_unlock(left_mutex);
        }

        atomic_fetch_add(&thread6_iterations_count, 1);
    }

    return NULL;
}


int main(void) {
    srand((unsigned int)time(NULL));

    list = list_init();
    assert(list != NULL);

    fill_list(list, LIST_SIZE);

    pthread_t t1, t2, t3, t4, t5, t6;

    int err;

    err = pthread_create(&t1, NULL, job1, NULL);
    assert(err == 0);

    err = pthread_create(&t2, NULL, job2, NULL);
    assert(err == 0);

    err = pthread_create(&t3, NULL, job3, NULL);
    assert(err == 0);

    err = pthread_create(&t4, NULL, job4, NULL);
    assert(err == 0);

    err = pthread_create(&t5, NULL, job5, NULL);
    assert(err == 0);

    err = pthread_create(&t6, NULL, job6, NULL);
    assert(err == 0);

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

    err = pthread_join(t4, NULL);
    assert(err == 0);

    err = pthread_join(t5, NULL);
    assert(err == 0);

    err = pthread_join(t6, NULL);
    assert(err == 0);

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