TARGET = thread-example
SRCS = thread.c
BUILD_DIR = build

CC=gcc
RM=rm
CFLAGS= -g -Wall
LIBS=-lpthread
INCLUDE_DIR="."

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

all: ${TARGET}

app1: app1.c
	$(CC) $(CFLAGS) -o $(BUILD_DIR)/$@ $^

${TARGET}: ${SRCS}
	${CC} ${CFLAGS} -I${INCLUDE_DIR} ${SRCS} ${LIBS} -o ${TARGET}

run1: app1
	./$(BUILD_DIR)/app1

clean:
	${RM} -f $(BUILD_DIR)/* ${TARGET}
