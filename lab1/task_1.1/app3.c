#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

int GlobalVar = 4;

void* mythread(void* arg) {
    int local_var = 1;
    static int static_var = 2;
    const int const_var = 3;

    printf("mythread [%d %d %d]: Hello from mythread!\n", getpid(), getppid(),
           gettid());
    pthread_t thread_id = pthread_self();
    if (pthread_equal(*(pthread_t*)arg, thread_id)) {
        printf("pthread_self() == thread ID\n");
    } else {
        printf("pthread_self() != thread ID\n");
    }

    // pthread_create всегда совпадают, так как pthread_create записывает TID
    // нового потока в tid[i], а pthread_self() возвращает TID текущего потока

    // pthread_t — непрозрачный тип, который может быть не числом, а структурой.
    // прямое сравнение pthread_self() == tid неправильно, так как структура
    // pthread_t зависит от реализации. pthread_equal выполянет правильное
    // сравнение, возвращая 1 при совпадении и 0 при несовпадении

    // у локальной и константной локальной переменных разные адреса - они
    // хранятся на стеке. каждый поток имеет собственный стек. у статической
    // локальной и глобальной переменных одинаковые адреса - они хранятся в
    // сегменте данных, который общий для всех потоков.
    
    printf("\nlocal = %p, "
           "local_static = %p, "
           "local_const = %p, "
           "global = %p\n ",
           &local_var, &static_var, &const_var, &GlobalVar);
    local_var++;
    GlobalVar *= 2;
    printf("local = %d, global = %d\n", local_var, GlobalVar);

    // изменения локальной переменной не видны другим потокам, так как она
    // хранится на стеке. это изолированная переменная глобальная переменная -
    // разделяемая. ее изменения видны другим потокам.

    sleep(999);
    return NULL;
}

int main() {
    pthread_t tid[5];
    int err;

    printf("main [%d %d %d]: Hello from main!\n", getpid(), getppid(),
           gettid());

    for (int i = 0; i < 5; i++) {
        err = pthread_create(&tid[i], NULL, mythread, (void*)&tid[i]);
        if (err) {
            printf("main: pthread_create() failed for thread %d: %s\n", i,
                   strerror(err));
            return -1;
        }
    }

    printf("sleep %d\n", getpid());
    sleep(30);

    for (int i = 0; i < 5; i++) {
        err = pthread_join(tid[i], NULL);
        if (err) {
            printf("main: pthread_join() failed for thread %d: %s\n", i,
                   strerror(err));
            return -1;
        }
    }
    return 0;
}