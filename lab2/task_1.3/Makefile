# Имя итогового исполняемого файла
TARGET = app

# Исходные файлы
SRCS = main.c queue.c

# Объектные файлы (заменяем .c на .o и кладем в папку build)
OBJS = $(addprefix build/, $(SRCS:.c=.o))

# Заголовочные файлы (для отслеживания изменений)
HEADERS = queue.h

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

# Компиляция queue.c
build/queue.o: queue.c $(HEADERS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c queue.c -o $@

# Создание папки build, если её нет
$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# Очистка сгенерированных файлов
clean:
	rm -rf $(BUILD_DIR)

# Запуск программы
run: $(TARGET)
	./$(BUILD_DIR)/$(TARGET)

.PHONY: all clean run