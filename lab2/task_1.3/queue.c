#include "queue.h"
#include "stdlib.h"

List* list_init() { 
    List* list = malloc(sizeof(List));
    list->first = NULL;
    return list;
}

void append_list(List* list, char value[]) {
    Node* node = malloc(sizeof(Node));
    pthread_mutex_init(&node->sync, NULL);
    Node* cur = list->first;
    while (cur->next != NULL) {
        cur = cur->next;
    }
    
}
