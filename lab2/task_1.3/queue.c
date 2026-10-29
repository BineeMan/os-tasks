#include "queue.h"
#include "stdlib.h"
#include "assert.h"
#include "string.h"

List* list_init() { 
    List* list = malloc(sizeof(List));
    assert(list);
    list->first = NULL;
    int err = pthread_mutex_init(&list->mutex_head, NULL);
    assert(err == 0);
    return list;
}

void list_push_front(List* list, char value[]) {
    Node* node = malloc(sizeof(Node));
    assert(node);

    int err = pthread_mutex_init(&node->mutex, NULL);
    assert(err == 0);

    strncpy(node->value, value, STR_SIZE - 1);
    node->value[STR_SIZE - 1] = '\0';

    node->next = list->first;
    list->first = node;
    list->size++;
}

void list_destroy(List* list) {
    Node* node = list->first;
    while (node) {
        Node* node_to_destroy = node;
        node = node->next;
        
        int err = pthread_mutex_destroy(&node_to_destroy->mutex);
        assert(err == 0);

        free(node_to_destroy);
    }
    free(list);
}
