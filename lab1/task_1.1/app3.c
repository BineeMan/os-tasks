#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

int GlobalVar = 4;

void* doWork(void* arg) {
    int local_var = 1;
    static int static_var = 2;
    const int const_var = 3;

    printf("mythread [%d %d %d %ld]: Hello from mythread!\n", getpid(), getppid(),
           gettid(), pthread_self());

    pthread_t thread_id = pthread_self();

    if (pthread_equal(*(pthread_t*)arg, thread_id)) {
        printf("pthread_self() == thread ID\n");
    } else {
        printf("pthread_self() != thread ID\n");
    }

    printf("\nlocal = %p, "
           "local_static = %p, "
           "local_const = %p, "
           "global = %p\n ",
           &local_var, &static_var, &const_var, &GlobalVar);
    local_var++;
    GlobalVar *= 2;
    printf("local = %d, global = %d\n", local_var, GlobalVar);

    sleep(999);
    return NULL;
}

int main() {
    pthread_t tid[5];
    pthread_t* arg_for_thread[5];
    printf("main [%d %d %d]: Hello from main!\n", getpid(), getppid(), gettid());
    
    for (int i = 0; i < 5; i++) {
        arg_for_thread[i] = &tid[i];
        //int err = pthread_create(&tid[i], NULL, doWork, (void*)&tid[i]);
        int err = pthread_create(&tid[i], NULL, doWork, (void*)arg_for_thread[i]);
        
        printf("tid[%d] = %p\n", i, (void*)tid[i]);
        printf("%ld %ld\n", sizeof(unsigned long int), sizeof(void*));
        if (err) {
            printf(strerror(err));
            return -1;
        }
    }

    printf("sleep %d\n", getpid());
    sleep(30);

    for (int i = 0; i < 5; i++) {
        int err = pthread_join(tid[i], NULL);
        if (err) {
            printf("main: pthread_join() failed for thread %d: %s\n", i,
                   strerror(err));
            return -1;
        }
    }
    return 0;
}