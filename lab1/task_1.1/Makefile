TARGET = thread-example
SRCS = thread.c
BUILD_DIR = build

CC=gcc
RM=rm
CFLAGS= -g -Wall -Werror
LIBS=-lpthread
INCLUDE_DIR="."

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

all: ${TARGET}

app1: app1.c
	$(CC) $(CFLAGS) -o $(BUILD_DIR)/$@ $^

app2: app2.c
	$(CC) $(CFLAGS) -o $(BUILD_DIR)/$@ $^

app3: app3.c
	$(CC) $(CFLAGS) -o $(BUILD_DIR)/$@ $^


${TARGET}: ${SRCS}
	${CC} ${CFLAGS} -I${INCLUDE_DIR} ${SRCS} ${LIBS} -o ${TARGET}

run1: app1
	./$(BUILD_DIR)/app1

run2: app2
	./$(BUILD_DIR)/app2

run3: app3
	./$(BUILD_DIR)/app3

clean:
	${RM} -f $(BUILD_DIR)/* ${TARGET}
