# Имя итогового исполняемого файла
TARGET = app

# Исходные файлы
SRCS = main.c mutex.c spinlock.c

# Объектные файлы (заменяем .c на .o и кладем в папку build)
OBJS = $(addprefix build/, $(SRCS:.c=.o))

# Заголовочные файлы (для отслеживания изменений)
HEADERS = mutex.h spinlock.h

CC = gcc
CFLAGS = -g -Wall -Werror
LIBS = -lpthread
BUILD_DIR = build

# Цель по умолчанию
all: $(TARGET)

# Линковка итогового файла
$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) $(OBJS) $(LIBS) -o $(BUILD_DIR)/$(TARGET)

# Компиляция main.c
build/main.o: main.c $(HEADERS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c main.c -o $@

# Компиляция mutex.c
build/mutex.o: mutex.c mutex.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c mutex.c -o $@

# Компиляция spinlock.c
build/spinlock.o: spinlock.c spinlock.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c spinlock.c -o $@

# Создание папки build, если её нет
$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# Очистка проекта от скомпилированных файлов
clean:
	rm -rf $(BUILD_DIR) $(TARGET)

.PHONY: all clean