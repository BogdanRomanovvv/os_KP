#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <locale.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>
#include "protocol.h"

#define MAIN_PIPE "/tmp/game_server_main"
#define PIPE_DIR "/tmp/"

int pipe_read_fd = -1;  // pipe для чтения от сервера
int pipe_write_fd = -1; // pipe для записи серверу
int client_id;
char playerName[MAX_PLAYER_NAME];
int wordLength = 0;
int inGame = 0;

// Подсчёт количества UTF-8 символов (не байтов!)
int utf8_strlen(const char *str)
{
    int count = 0;
    while (*str)
    {
        if ((*str & 0xC0) != 0x80)
        {
            count++;
        }
        str++;
    }
    return count;
}

// Отправка сообщения через pipe
int sendMessage(const Message *msg)
{
    size_t total = 0;
    size_t remaining = sizeof(Message);
    const char *buf = (const char *)msg;

    while (total < sizeof(Message))
    {
        ssize_t sent = write(pipe_write_fd, buf + total, remaining);
        if (sent <= 0)
        {
            if (sent < 0 && errno == EINTR)
                continue;
            printf("[Ошибка отправки]\n");
            return 0;
        }
        total += sent;
        remaining -= sent;
    }
    return 1;
}

// Получение сообщения через pipe
int receiveMessage(Message *msg)
{
    size_t total = 0;
    size_t remaining = sizeof(Message);
    char *buf = (char *)msg;

    while (total < sizeof(Message))
    {
        ssize_t received = read(pipe_read_fd, buf + total, remaining);
        if (received <= 0)
        {
            if (received < 0 && errno == EINTR)
                continue;
            return 0;
        }
        total += received;
        remaining -= received;
    }
    return 1;
}

// Проверка асинхронных сообщений (неблокирующая)
void checkAsyncMessages()
{
    if (pipe_read_fd < 0)
        return;

    // Устанавливаем неблокирующий режим временно
    int flags = fcntl(pipe_read_fd, F_GETFL);
    if (flags < 0)
        return;

    fcntl(pipe_read_fd, F_SETFL, flags | O_NONBLOCK);

    Message msg;
    int result = receiveMessage(&msg);

    // Возвращаем блокирующий режим
    fcntl(pipe_read_fd, F_SETFL, flags);

    if (result)
    {
        if (msg.type == MSG_GAME_WON)
        {
            printf("\n╔═══════════════════════════════════╗\n");
            printf("║     ИГРА ЗАВЕРШЕНА!              ║\n");
            printf("╚═══════════════════════════════════╝\n");
            printf("Победитель: %s\n", msg.playerName);
            printf("Загаданное слово: %s\n", msg.data);
            printf("Количество попыток: %d\n", msg.bulls);
            inGame = 0;
            wordLength = 0;
            printf("\nМожете создать новую игру командой: create\n");
        }
        else if (msg.type == MSG_PLAYER_JOINED)
        {
            printf("\n[Уведомление] %s\n", msg.data);
        }
    }
}

// Преобразование строки в нижний регистр (UTF-8)
void toLowerUTF8(char *str)
{
    char *p = str;
    char result[MAX_WORD_LENGTH * 4 + 1];
    int resIdx = 0;
    int maxSize = MAX_WORD_LENGTH * 4;

    while (*p && resIdx < maxSize)
    {
        if ((*p & 0x80) == 0)
        {
            result[resIdx++] = tolower((unsigned char)*p);
            p++;
        }
        else if ((*p & 0xE0) == 0xC0 && (*(p + 1) & 0xC0) == 0x80)
        {
            unsigned char b1 = *p;
            unsigned char b2 = *(p + 1);

            if (b1 == 0xD0 && b2 >= 0x90 && b2 <= 0xAF)
            {
                if (resIdx + 2 <= maxSize)
                {
                    result[resIdx++] = 0xD0;
                    result[resIdx++] = b2 + 0x20;
                }
            }
            else if (b1 == 0xD0 && b2 == 0x81)
            {
                if (resIdx + 2 <= maxSize)
                {
                    result[resIdx++] = 0xD1;
                    result[resIdx++] = 0x91;
                }
            }
            else
            {
                if (resIdx + 2 <= maxSize)
                {
                    result[resIdx++] = b1;
                    result[resIdx++] = b2;
                }
            }
            p += 2;
        }
        else
        {
            int charLen = 1;
            if ((*p & 0xE0) == 0xC0)
                charLen = 2;
            else if ((*p & 0xF0) == 0xE0)
                charLen = 3;
            else if ((*p & 0xF8) == 0xF0)
                charLen = 4;

            for (int i = 0; i < charLen && *p && resIdx < maxSize; i++)
            {
                result[resIdx++] = *p++;
            }
        }
    }
    result[resIdx] = '\0';
    strcpy(str, result);
}

// Обработка команды LIST
void handleListGames()
{
    printf("\n═════ Запрос списка игр... ═════\n");

    Message msg;
    initMessage(&msg);
    msg.type = MSG_LIST_GAMES;

    if (!sendMessage(&msg))
    {
        printf("[Ошибка] Не удалось отправить запрос\n");
        return;
    }

    Message response;
    if (receiveMessage(&response))
    {
        printf("\n%s\n", response.data);
    }
    else
    {
        printf("[Ошибка] Не получен ответ от сервера\n");
    }
}

// Обработка команды CREATE
void handleCreateGame()
{
    char gameName[MAX_GAME_NAME];
    int length, maxPlayers;

    printf("\n═════ Создание новой игры ═════\n");
    printf("Введите название игры: ");
    if (fgets(gameName, MAX_GAME_NAME, stdin) != NULL)
    {
        size_t len = strlen(gameName);
        if (len > 0 && gameName[len - 1] == '\n')
            gameName[len - 1] = '\0';
    }

    printf("Введите длину слова (4-%d): ", MAX_WORD_LENGTH);
    if (scanf("%d", &length) != 1 || length < 4 || length > MAX_WORD_LENGTH)
    {
        printf("[Ошибка] Неверная длина слова\n");
        while (getchar() != '\n')
            ;
        return;
    }

    printf("Введите максимальное количество игроков (1-%d): ", MAX_PLAYERS_PER_GAME);
    if (scanf("%d", &maxPlayers) != 1 || maxPlayers < 1 || maxPlayers > MAX_PLAYERS_PER_GAME)
    {
        printf("[Ошибка] Неверное количество игроков\n");
        while (getchar() != '\n')
            ;
        return;
    }
    while (getchar() != '\n')
        ;

    Message msg;
    initMessage(&msg);
    msg.type = MSG_CREATE_GAME;
    snprintf(msg.gameName, MAX_GAME_NAME, "%s", gameName);
    msg.wordLength = length;
    msg.maxPlayers = maxPlayers;

    if (!sendMessage(&msg))
    {
        printf("[Ошибка] Не удалось отправить запрос\n");
        return;
    }

    Message response;
    if (receiveMessage(&response))
    {
        if (response.type == MSG_GAME_CREATED)
        {
            printf("\n✓ %s\n", response.data);
        }
        else if (response.type == MSG_ERROR)
        {
            printf("\n✗ Ошибка: %s\n", response.data);
        }
    }
    else
    {
        printf("[Ошибка] Не получен ответ от сервера\n");
    }
}

// Обработка команды JOIN
void handleJoinGame()
{
    if (inGame)
    {
        printf("\n[Ошибка] Вы уже в игре. Используйте 'leave' для выхода.\n");
        return;
    }

    char gameName[MAX_GAME_NAME];

    printf("\n═════ Присоединение к игре ═════\n");
    printf("Введите название игры: ");
    if (fgets(gameName, MAX_GAME_NAME, stdin) != NULL)
    {
        size_t len = strlen(gameName);
        if (len > 0 && gameName[len - 1] == '\n')
            gameName[len - 1] = '\0';
    }

    Message msg;
    initMessage(&msg);
    msg.type = MSG_JOIN_GAME;
    snprintf(msg.gameName, MAX_GAME_NAME, "%s", gameName);
    snprintf(msg.playerName, MAX_PLAYER_NAME, "%s", playerName);

    printf("Отправка запроса на присоединение...\n");
    if (!sendMessage(&msg))
    {
        printf("[Ошибка] Не удалось отправить запрос\n");
        return;
    }

    printf("Ожидание ответа от сервера...\n");
    Message response;
    if (receiveMessage(&response))
    {
        if (response.type == MSG_GAME_JOINED)
        {
            inGame = 1;
            wordLength = response.wordLength;
            printf("\n✓ %s\n", response.data);
            printf("\nТеперь можете угадывать слово командой: guess <слово>\n");
        }
        else if (response.type == MSG_ERROR)
        {
            printf("\n✗ Ошибка: %s\n", response.data);
        }
    }
    else
    {
        printf("[Ошибка] Не получен ответ от сервера\n");
    }
}

// Обработка команды GUESS
void handleGuess(const char *word)
{
    if (!inGame)
    {
        printf("\n[Ошибка] Вы не в игре. Используйте 'join' для присоединения.\n");
        return;
    }

    char guess[MAX_WORD_LENGTH * 4 + 1];
    snprintf(guess, sizeof(guess), "%s", word);
    toLowerUTF8(guess);

    int len = utf8_strlen(guess);
    if (len != wordLength)
    {
        printf("\n[Ошибка] Слово должно содержать %d букв (введено %d)\n", wordLength, len);
        return;
    }

    Message msg;
    initMessage(&msg);
    msg.type = MSG_MAKE_GUESS;
    snprintf(msg.data, MAX_MESSAGE_SIZE, "%s", guess);

    if (!sendMessage(&msg))
    {
        printf("[Ошибка] Не удалось отправить запрос\n");
        return;
    }

    Message response;
    if (receiveMessage(&response))
    {
        if (response.type == MSG_GUESS_RESULT)
        {
            printf("\n► Слово: %s\n", response.data);
            printf("  Быки: %d | Коровы: %d\n", response.bulls, response.cows);

            if (response.bulls == wordLength)
            {
                printf("\n╔═══════════════════════════════════╗\n");
                printf("║   ПОЗДРАВЛЯЕМ! ВЫ ПОБЕДИЛИ!      ║\n");
                printf("╚═══════════════════════════════════╝\n");
                inGame = 0;
                wordLength = 0;
            }
        }
        else if (response.type == MSG_GAME_WON)
        {
            printf("\n╔═══════════════════════════════════╗\n");
            printf("║     ИГРА ЗАВЕРШЕНА!              ║\n");
            printf("╚═══════════════════════════════════╝\n");
            printf("Победитель: %s\n", response.playerName);
            printf("Загаданное слово: %s\n", response.data);
            printf("Количество попыток: %d\n", response.bulls);
            inGame = 0;
            wordLength = 0;
        }
        else if (response.type == MSG_ERROR)
        {
            printf("\n✗ Ошибка: %s\n", response.data);
        }
    }
    else
    {
        printf("[Ошибка] Не получен ответ от сервера\n");
    }
}

// Обработка команды LEAVE
void handleLeaveGame()
{
    if (!inGame)
    {
        printf("\n[Ошибка] Вы не в игре.\n");
        return;
    }

    Message msg;
    initMessage(&msg);
    msg.type = MSG_LEAVE_GAME;

    if (sendMessage(&msg))
    {
        printf("\nВы покинули игру.\n");
        inGame = 0;
        wordLength = 0;
    }
    else
    {
        printf("[Ошибка] Не удалось покинуть игру\n");
    }
}

// Показать справку
void showHelp()
{
    printf("\n═════ Доступные команды ═════\n");
    printf("  list             - Показать список активных игр\n");
    printf("  create           - Создать новую игру\n");
    printf("  join             - Присоединиться к существующей игре\n");
    printf("  guess <слово>    - Угадать слово (только в игре)\n");
    printf("  leave            - Покинуть текущую игру\n");
    printf("  help             - Показать эту справку\n");
    printf("  quit / exit      - Выйти из программы\n");
    printf("═════════════════════════════\n");
}

int main()
{
    setlocale(LC_ALL, "");

    // Генерируем уникальный ID клиента
    client_id = getpid();

    printf("╔═══════════════════════════════════════════════╗\n");
    printf("║   Клиент игры 'Быки и Коровы' (FIFO)         ║\n");
    printf("╚═══════════════════════════════════════════════╝\n");
    printf("Client ID: %d\n", client_id);

    // Вводим имя игрока
    printf("Введите ваше имя: ");
    if (fgets(playerName, MAX_PLAYER_NAME, stdin) != NULL)
    {
        size_t len = strlen(playerName);
        if (len > 0 && playerName[len - 1] == '\n')
            playerName[len - 1] = '\0';
    }

    // Формируем имена pipes
    char pipe_to_server[256], pipe_to_client[256];
    snprintf(pipe_to_server, sizeof(pipe_to_server), "%sclient_%d_to_server", PIPE_DIR, client_id);
    snprintf(pipe_to_client, sizeof(pipe_to_client), "%sclient_%d_from_server", PIPE_DIR, client_id);

    // Удаляем старые pipes если существуют
    unlink(pipe_to_server);
    unlink(pipe_to_client);

    // Создаем наши pipes
    if (mkfifo(pipe_to_server, 0666) < 0)
    {
        perror("Ошибка создания pipe_to_server");
        return 1;
    }
    if (mkfifo(pipe_to_client, 0666) < 0)
    {
        perror("Ошибка создания pipe_to_client");
        unlink(pipe_to_server);
        return 1;
    }

    printf("Подключение к серверу...\n");

    // СНАЧАЛА отправляем запрос на подключение серверу
    int main_fd = open(MAIN_PIPE, O_WRONLY);
    if (main_fd < 0)
    {
        perror("Ошибка подключения к серверу");
        unlink(pipe_to_server);
        unlink(pipe_to_client);
        return 1;
    }

    // Отправляем наш ID серверу
    printf("Отправка ID (%d) серверу...\n", client_id);
    if (write(main_fd, &client_id, sizeof(client_id)) != sizeof(client_id))
    {
        perror("Ошибка отправки ID серверу");
        close(main_fd);
        unlink(pipe_to_server);
        unlink(pipe_to_client);
        return 1;
    }
    close(main_fd);

    // Небольшая задержка, чтобы сервер успел открыть pipes
    usleep(100000); // 100ms

    // ЗАТЕМ открываем наши pipes (сервер уже должен их открыть)
    printf("Открытие pipes для общения с сервером...\n");
    pipe_write_fd = open(pipe_to_server, O_WRONLY);
    if (pipe_write_fd < 0)
    {
        perror("Ошибка открытия pipe_to_server");
        unlink(pipe_to_server);
        unlink(pipe_to_client);
        return 1;
    }
    printf("Pipe для записи серверу открыт: fd=%d\n", pipe_write_fd);

    pipe_read_fd = open(pipe_to_client, O_RDONLY);
    if (pipe_read_fd < 0)
    {
        perror("Ошибка открытия pipe_to_client");
        close(pipe_write_fd);
        unlink(pipe_to_server);
        unlink(pipe_to_client);
        return 1;
    }
    printf("Pipe для чтения от сервера открыт: fd=%d\n", pipe_read_fd);

    printf("✓ Подключено к серверу!\n\n");
    showHelp();
    printf("\n");

    char input[256];
    while (1)
    {
        // Проверяем асинхронные сообщения
        checkAsyncMessages();

        printf("> ");
        fflush(stdout);

        if (fgets(input, sizeof(input), stdin) == NULL)
            break;

        // Убираем \n
        size_t len = strlen(input);
        if (len > 0 && input[len - 1] == '\n')
            input[len - 1] = '\0';

        // Парсим команду
        char *cmd = strtok(input, " ");
        if (cmd == NULL)
            continue;

        if (strcmp(cmd, "list") == 0)
        {
            handleListGames();
        }
        else if (strcmp(cmd, "create") == 0)
        {
            handleCreateGame();
        }
        else if (strcmp(cmd, "join") == 0)
        {
            handleJoinGame();
        }
        else if (strcmp(cmd, "guess") == 0)
        {
            char *word = strtok(NULL, " ");
            if (word != NULL)
            {
                handleGuess(word);
            }
            else
            {
                printf("\n[Ошибка] Использование: guess <слово>\n");
            }
        }
        else if (strcmp(cmd, "leave") == 0)
        {
            handleLeaveGame();
        }
        else if (strcmp(cmd, "help") == 0)
        {
            showHelp();
        }
        else if (strcmp(cmd, "quit") == 0 || strcmp(cmd, "exit") == 0)
        {
            printf("Выход...\n");
            break;
        }
        else
        {
            printf("\n[Ошибка] Неизвестная команда: '%s'. Введите 'help' для справки.\n", cmd);
        }
    }

    // Отключение
    if (inGame)
    {
        Message msg;
        initMessage(&msg);
        msg.type = MSG_DISCONNECT;
        sendMessage(&msg);
    }

    if (pipe_read_fd >= 0)
        close(pipe_read_fd);
    if (pipe_write_fd >= 0)
        close(pipe_write_fd);
    unlink(pipe_to_server);
    unlink(pipe_to_client);

    printf("Отключено от сервера. До свидания!\n");
    return 0;
}
