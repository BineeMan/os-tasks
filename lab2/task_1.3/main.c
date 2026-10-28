#define _GNU_SOURCE
#include "queue.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

void fill_list(List* list, int count) {
    char buff[STR_SIZE];
    for (int i = 0; i < count; i++) {
        memset(buff, 'a', rand() % STR_SIZE);
        buff[STR_SIZE - 1] = '\0';
        list_push_front(list, buff);
    }
}

volatile int thread1_iterations_count = 0;
void job1(void* arg) {
    List* list = (List*)arg;

    while (true) {
        Node* prev = list->first;
        assert(prev);
        pthread_mutex_lock(&prev->mutex);

        Node* cur = prev->next;

        int count = 0;

        while (cur) {
            pthread_mutex_lock(&cur->mutex);

            if (strlen(prev->value) < strlen(cur->value)) {
                count++;
            }
            pthread_mutex_unlock(&prev->mutex);
            prev = cur;
            cur = cur->next;
        }
        pthread_mutex_unlock(&cur->mutex);
        thread1_iterations_count++;
    }
}

volatile int thread1_iterations_count = 0;
void job1(void* arg) {
    List* list = (List*)arg;

    while (true) {
        Node* prev = list->first;
        assert(prev);
        pthread_mutex_lock(&prev->mutex);

        Node* cur = prev->next;

        int count = 0;
        while (cur) {
            pthread_mutex_lock(&cur->mutex);

            if (strlen(prev->value) > strlen(cur->value)) {
                count++;
            }
            pthread_mutex_unlock(&prev->mutex);
            prev = cur;
            cur = cur->next;
        }
        pthread_mutex_unlock(&cur->mutex);
        thread1_iterations_count++;
    }
}

volatile int thread4_iterations_count = 0;
void job4(void* arg) {
    List* list = (List*)arg;

    while (true) {
        Node* prev = list->first;
        assert(prev);
        pthread_mutex_lock(&prev->mutex);

        Node* cur = prev->next;

        int count = 0;
        while (cur) {
            pthread_mutex_lock(&cur->mutex);

            if (strlen(prev->value) == strlen(cur->value)) {
                count++;
            }
            pthread_mutex_unlock(&prev->mutex);
            prev = cur;
            cur = cur->next;
        }
        pthread_mutex_unlock(&cur->mutex);
        thread1_iterations_count++;
    }
}

volatile int thread4_iterations_count = 0;
void job4(void* arg) {
    List* list = (List*)arg;
    assert(list->size >= 3);

    unsigned int seed = 1;
    while (true) {
        Node* prev = NULL;
        Node* a = NULL;
        Node* b = NULL;
        int count = 0;
        do {
            if (!prev){
                pthread_mutex_lock(&list->first->mutex);
                prev = list->first;
            }
            else {
                pthread_mutex_lock(&prev->mutex);
            }
            pthread_mutex_lock(&prev->next->mutex);
            pthread_mutex_lock(&prev->next->next->mutex);

            Node* a = prev->next;
            Node* b = prev->next->next;
            

            pthread_mutex_t* prev_prev = &prev->mutex;
            pthread_mutex_t* a_prev = &a->mutex;
            pthread_mutex_t* b_prev = &b->mutex;

            int val = rand_r(&seed) % 2;
            if (val == 1) {
                a->next = b->next;
                b->next = a;
                prev->next = b;
                prev = b;
            } else {
                prev = a;
            }

            pthread_mutex_unlock(prev_prev);
            pthread_mutex_unlock(a_prev);
            pthread_mutex_unlock(b_prev);
        } while (b);

        thread1_iterations_count++;
    }
}

int main() {
    List* list = list_init();
    fill_list(list, 1000);

    pthread_t t1, t2, t3;

    pthread_create(&t1, NULL, job1, (void*)list);

    int err = pthread_join(t1, NULL);
    assert(err == 0);

    list_destroy(list);
}