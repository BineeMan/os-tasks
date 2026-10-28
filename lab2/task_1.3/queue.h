#pragma once
#include "pthread.h"

typedef struct _Node {
    char value[100];
    struct _Node* next;
    pthread_mutex_t sync;
} Node;


typedef struct _List {
    Node* first;
} List;

List* list_init();

void append_list(List* list, char value[]);

void destroy_list(List* list);


