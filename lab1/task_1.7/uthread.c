#define _GNU_SOURCE
#include "uthread.h"

typedef enum {
    UTHREAD_FREE,
    UTHREAD_READY,
    UTHREAD_RUNNING,
    UTHREAD_FINISHED
} uthread_state_t;

static void uthread_runner(void* (*start_routine)(void*), void* arg) {
    start_routine(arg);
    // По завершении функции помечаем поток готовым к утилизации
    // В полноценном планировщике здесь вызывается uthread_exit() /
    // uthread_yield()
}

/**
 * Создает пользовательский поток.
 *
 * @param thread        Указатель или дескриптор потока
 * @param start_routine Функция, исполняемая в потоке
 * @param arg           Аргумент, передаваемый в start_routine
 * @return              0 при успехе, -1 при ошибке (например, нехватка памяти)
 */
int uthread_create(uthread_t* thread, start_routine_t start_routine, void* arg) {
    if (!thread || !start_routine) {
        return -1;
    }

    // 1. Инициализация контекста
    if (getcontext(&thread->context) == -1) {
        return -1;
    }

    // 2. Выделение памяти под стек пользователя
    thread->stack = malloc(STACK_SIZE);
    if (!thread->stack) {
        return -1; // Нехватка памяти
    }

    // 3. Настройка параметров стека в контексте
    thread->context.uc_stack.ss_sp = thread->stack;
    thread->context.uc_stack.ss_size = STACK_SIZE;
    thread->context.uc_stack.ss_flags = 0;
    thread->context.uc_link = NULL; // Контекст, куда вернуться по завершении
                                    // (или обработать в runner)

    // 4. Формирование контекста выполнения
    // makecontext принимает указатель на функцию и количество аргументов
    makecontext(&thread->context, (void (*)(void))uthread_runner, 2,
                start_routine, arg);

    thread->state = UTHREAD_READY;

    return 0;
}