# Makefile для проекта "Быки и Коровы" (Linux версия с FIFO pipes)

# Компилятор и флаги
CC = gcc
CFLAGS = -Wall -O2 -pthread
LDFLAGS = -pthread

# Исполняемые файлы (FIFO версия)
SERVER = ../server
CLIENT = ../client

# Исходные файлы
SERVER_SRC = server_fifo.c
CLIENT_SRC = client_fifo.c

# Заголовочные файлы
HEADERS = protocol.h

# Основная цель - собрать всё
.PHONY: all
all: $(SERVER) $(CLIENT)

# Сборка сервера
$(SERVER): $(SERVER_SRC) $(HEADERS)
	@echo "Компиляция сервера (FIFO)..."
	$(CC) $(CFLAGS) -o $(SERVER) $(SERVER_SRC) $(LDFLAGS)
	@echo "Сервер собран: $(SERVER)"

# Сборка клиента
$(CLIENT): $(CLIENT_SRC) $(HEADERS)
	@echo "Компиляция клиента (FIFO)..."
	$(CC) $(CFLAGS) -o $(CLIENT) $(CLIENT_SRC) $(LDFLAGS)
	@echo "Клиент собран: $(CLIENT)"

# Очистка скомпилированных файлов
.PHONY: clean
clean:
	@echo "Очистка..."
	@rm -f $(SERVER) $(CLIENT) *.o
	@rm -f /tmp/game_server_main /tmp/client_*
	@echo "Очистка завершена"

# Пересборка (очистка + сборка)
.PHONY: rebuild
rebuild: clean all

# Запуск сервера (блокирующий режим)
.PHONY: run-server
run-server: $(SERVER)
	@echo "Запуск сервера..."
	@./$(SERVER)

# Запуск клиента (блокирующий режим)
.PHONY: run-client
run-client: $(CLIENT)
	@echo "Запуск клиента..."
	@./$(CLIENT)

# Запуск сервера в фоновом режиме
.PHONY: start-server
start-server: $(SERVER)
	@echo "Запуск сервера в фоновом режиме..."
	@./$(SERVER) &
	@echo "Сервер запущен"

# Запуск клиента в новом терминале (для Linux)
.PHONY: start-client
start-client: $(CLIENT)
	@echo "Запуск клиента в новом терминале..."
	@if command -v gnome-terminal >/dev/null 2>&1; then \
		gnome-terminal -- ./$(CLIENT); \
	elif command -v xterm >/dev/null 2>&1; then \
		xterm -e ./$(CLIENT) &; \
	elif command -v konsole >/dev/null 2>&1; then \
		konsole -e ./$(CLIENT) &; \
	else \
		echo "Терминал не найден. Запустите клиент вручную: ./$(CLIENT)"; \
	fi

# Проверка статуса процессов
.PHONY: status
status:
	@echo "Проверка запущенных процессов..."
	@ps aux | grep -E '(server|client)$$' | grep -v grep || echo "Процессы не запущены"

# Остановка всех процессов
.PHONY: stop
stop:
	@echo "Остановка процессов..."
	@pkill -f './server' 2>/dev/null || echo "Сервер не запущен"
	@pkill -f './client' 2>/dev/null || echo "Клиент не запущен"

# Помощь
.PHONY: help
help:
	@echo "Доступные команды:"
	@echo ""
	@echo "=== Сборка ==="
	@echo "  make          - Собрать сервер и клиент"
	@echo "  make all      - То же самое"
	@echo "  make clean    - Удалить все исполняемые файлы"
	@echo "  make rebuild  - Пересобрать всё (clean + all)"
	@echo ""
	@echo "=== Запуск ==="
	@echo "  make run-server    - Запустить сервер (блокирует терминал)"
	@echo "  make run-client    - Запустить клиент (блокирует терминал)"
	@echo "  make start-server  - Запустить сервер в фоновом режиме"
	@echo "  make start-client  - Запустить клиент в новом терминале"
	@echo ""
	@echo "=== Управление ==="
	@echo "  make status   - Проверить статус процессов"
	@echo "  make stop     - Остановить все процессы"
	@echo "  make help     - Показать эту справку"
	@echo ""
	@echo "Примеры использования:"
	@echo "  make               # Собрать проект"
	@echo "  make start-server  # Запустить сервер"
	@echo "  ./client           # Запустить клиент"
	@echo "  make stop          # Остановить все процессы"
	@echo "  make rebuild       # Пересобрать с нуля"
