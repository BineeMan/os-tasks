#pragma once
#include "pthread.h"

#define STR_SIZE 100

typedef struct _Node {
    char value[STR_SIZE];
    struct _Node* next;
    pthread_mutex_t mutex;
} Node;


typedef struct _List {
    Node* first;
    pthread_mutex_t mutex_head;
    int size;
} List;

List* list_init();

void list_push_front(List* list, char value[]);

void list_destroy(List* list);
