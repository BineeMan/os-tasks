lab2/task_1.1/MakefileTARGET = thread-example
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

app2: app2.c
	$(CC) $(CFLAGS) -o $(BUILD_DIR)/$@ $^

app3: app3.c
	$(CC) $(CFLAGS) -o $(BUILD_DIR)/$@ $^

app4: app4.c
	$(CC) $(CFLAGS) -o $(BUILD_DIR)/$@ $^

app5: app5.c
	$(CC) $(CFLAGS) -o $(BUILD_DIR)/$@ $^

app6: app6.c
	$(CC) $(CFLAGS) -o $(BUILD_DIR)/$@ $^


${TARGET}: ${SRCS}
	${CC} ${CFLAGS} -I${INCLUDE_DIR} ${SRCS} ${LIBS} -o ${TARGET}

run1: app1
	./$(BUILD_DIR)/app1

run2: app2
	./$(BUILD_DIR)/app2

run3: app3
	./$(BUILD_DIR)/app3

run4: app4
	./$(BUILD_DIR)/app4

run5: app5
	./$(BUILD_DIR)/app5

run6: app6
	./$(BUILD_DIR)/app6


clean:
	${RM} -f $(BUILD_DIR)/* ${TARGET}
