TARGET = uthread-example
SRCS = main.c uthread.c
BUILD_DIR = build

CC=gcc
RM=rm
CFLAGS= -g -Wall -Werror -Wextra
LIBS=-lpthread
INCLUDE_DIR="."

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

all: ${TARGET}

${TARGET}: ${SRCS} uthread.h
	${CC} ${CFLAGS} -I${INCLUDE_DIR} ${SRCS} ${LIBS} -o ${TARGET}

run: ${TARGET}
	./${TARGET}

clean:
	${RM} -f $(BUILD_DIR)/* ${TARGET}
