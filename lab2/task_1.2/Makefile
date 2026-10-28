# Многопоточные тесты
TARGET_1 = queue-threads_cond
SRCS_1 = queue-threads_cond.c queue_cond.c

TARGET_2 = queue-threads_mutex
SRCS_2 = queue-threads_mutex.c queue_mutex.c

TARGET_3 = queue-threads_sem
SRCS_3 = queue-threads_sem.c queue_sem.c

TARGET_4 = queue-threads_spin
SRCS_4 = queue-threads_spin.c queue_spin.c

CC=gcc
RM=rm
CFLAGS= -g -Wall
LIBS=-lpthread
INCLUDE_DIR="."
BUILD_DIR=build

# Полные пути к исполняемым файлам внутри build/
BIN_1 = $(BUILD_DIR)/$(TARGET_1)
BIN_2 = $(BUILD_DIR)/$(TARGET_2)
BIN_3 = $(BUILD_DIR)/$(TARGET_3)
BIN_4 = $(BUILD_DIR)/$(TARGET_4)

all: ${BIN_1} ${BIN_2} ${BIN_3} ${BIN_4}

# Создаём папку build, если её нет (order-only prerequisite)
${BUILD_DIR}:
	mkdir -p ${BUILD_DIR}

${BIN_1}: queue_cond.h ${SRCS_1} | ${BUILD_DIR}
	${CC} ${CFLAGS} -I${INCLUDE_DIR} ${SRCS_1} ${LIBS} -o $@

${BIN_2}: queue_mutex.h ${SRCS_2} | ${BUILD_DIR}
	${CC} ${CFLAGS} -I${INCLUDE_DIR} ${SRCS_2} ${LIBS} -o $@

${BIN_3}: queue_sem.h ${SRCS_3} | ${BUILD_DIR}
	${CC} ${CFLAGS} -I${INCLUDE_DIR} ${SRCS_3} ${LIBS} -o $@

${BIN_4}: queue_spin.h ${SRCS_4} | ${BUILD_DIR}
	${CC} ${CFLAGS} -I${INCLUDE_DIR} ${SRCS_4} ${LIBS} -o $@

clean:
	${RM} -rf ${BUILD_DIR} *.o

.PHONY: all clean