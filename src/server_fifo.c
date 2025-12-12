#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ctype.h>
#include <locale.h>
#include <pthread.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>
#include "protocol.h"

#define MAIN_PIPE "/tmp/game_server_main"
#define PIPE_DIR "/tmp/"

// Структура игрока
typedef struct
{
    int id;
    char name[MAX_PLAYER_NAME];
    int pipe_read_fd;  // pipe для чтения от клиента (клиент пишет, сервер читает)
    int pipe_write_fd; // pipe для записи клиенту (сервер пишет, клиент читает)
    char pipe_read_path[256];
    char pipe_write_path[256];
    int isActive;
    int attempts;
} Player;

// Структура игры
typedef struct
{
    int id;
    char name[MAX_GAME_NAME];
    char secretWord[MAX_WORD_LENGTH + 1];
    int wordLength;
    int maxPlayers;
    Player players[MAX_PLAYERS_PER_GAME];
    int playerCount;
    int isActive;
    int winnerId;
    pthread_mutex_t mutex;
} Game;

// Глобальные переменные
Game games[MAX_GAMES];
int gameCount = 0;
char dictionary[MAX_WORDS][MAX_WORD_LENGTH + 1];
int dictionarySize = 0;
int nextPlayerId = 1;
int nextGameId = 1;
int nextClientId = 1;
pthread_mutex_t serverMutex;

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

// Загрузка словаря
void loadDictionary()
{
    FILE *file = fopen("words.txt", "r");
    if (!file)
    {
        printf("Не удалось открыть словарь! Используем тестовый набор слов.\n");
        strcpy(dictionary[dictionarySize++], "слово");
        strcpy(dictionary[dictionarySize++], "книга");
        strcpy(dictionary[dictionarySize++], "столб");
        strcpy(dictionary[dictionarySize++], "карта");
        strcpy(dictionary[dictionarySize++], "лампа");
        strcpy(dictionary[dictionarySize++], "рамка");
        strcpy(dictionary[dictionarySize++], "марка");
        return;
    }

    char line[256];
    while (fgets(line, sizeof(line), file) && dictionarySize < MAX_WORDS)
    {
        int len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' || line[len - 1] == ' '))
        {
            line[--len] = '\0';
        }

        int charCount = utf8_strlen(line);

        if (charCount >= 4 && charCount <= MAX_WORD_LENGTH)
        {
            // Для проверки уникальности символов используем UTF-8
            int unique = 1;
            const char *c1 = line;
            while (*c1 && unique)
            {
                int c1Len = 1;
                if ((*c1 & 0x80) == 0)
                    c1Len = 1;
                else if ((*c1 & 0xE0) == 0xC0)
                    c1Len = 2;
                else if ((*c1 & 0xF0) == 0xE0)
                    c1Len = 3;
                else if ((*c1 & 0xF8) == 0xF0)
                    c1Len = 4;

                const char *c2 = c1 + c1Len;
                while (*c2)
                {
                    int c2Len = 1;
                    if ((*c2 & 0x80) == 0)
                        c2Len = 1;
                    else if ((*c2 & 0xE0) == 0xC0)
                        c2Len = 2;
                    else if ((*c2 & 0xF0) == 0xE0)
                        c2Len = 3;
                    else if ((*c2 & 0xF8) == 0xF0)
                        c2Len = 4;

                    if (c1Len == c2Len && strncmp(c1, c2, c1Len) == 0)
                    {
                        unique = 0;
                        break;
                    }

                    c2 += c2Len;
                }

                c1 += c1Len;
            }

            if (unique)
            {
                strcpy(dictionary[dictionarySize++], line);
            }
        }
    }

    fclose(file);

    if (dictionarySize == 0)
    {
        strcpy(dictionary[dictionarySize++], "слово");
    }

    printf("Загружено слов в словарь: %d\n", dictionarySize);
}

// Получить случайное слово заданной длины
void getRandomWord(int length, char *word)
{
    if (dictionarySize == 0)
    {
        word[0] = '\0';
        return;
    }

    int attempts = 0;
    while (attempts++ < 1000)
    {
        int idx = rand() % dictionarySize;
        if (utf8_strlen(dictionary[idx]) == length)
        {
            strcpy(word, dictionary[idx]);
            return;
        }
    }

    // Если не нашли, берем любое подходящее
    for (int i = 0; i < dictionarySize; i++)
    {
        if (utf8_strlen(dictionary[i]) == length)
        {
            strcpy(word, dictionary[i]);
            return;
        }
    }

    // В крайнем случае - первое слово
    strcpy(word, dictionary[0]);
}

// Отправка сообщения через pipe
int sendMessage(int pipe_fd, const Message *msg)
{
    if (pipe_fd < 0)
    {
        printf("ОШИБКА sendMessage: невалидный дескриптор pipe_fd=%d\n", pipe_fd);
        return 0;
    }

    size_t total = 0;
    size_t remaining = sizeof(Message);
    const char *buf = (const char *)msg;

    while (total < sizeof(Message))
    {
        ssize_t sent = write(pipe_fd, buf + total, remaining);
        if (sent <= 0)
        {
            if (sent < 0 && errno == EINTR)
                continue;
            printf("ОШИБКА sendMessage: write() вернул %zd, errno=%d (%s)\n",
                   sent, errno, strerror(errno));
            return 0;
        }
        total += sent;
        remaining -= sent;
    }
    return 1;
}

// Получение сообщения через pipe
int receiveMessage(int pipe_fd, Message *msg)
{
    size_t total = 0;
    size_t remaining = sizeof(Message);
    char *buf = (char *)msg;

    while (total < sizeof(Message))
    {
        ssize_t received = read(pipe_fd, buf + total, remaining);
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

// Уведомить всех игроков в игре
// ВНИМАНИЕ: вызывающая функция должна держать game->mutex!
void notifyAllPlayers(Game *game, const Message *msg, int excludeId)
{
    for (int i = 0; i < game->playerCount; i++)
    {
        if (game->players[i].isActive &&
            game->players[i].pipe_write_fd >= 0 &&
            game->players[i].id != excludeId)
        {
            sendMessage(game->players[i].pipe_write_fd, msg);
        }
    }
}

// Подсчёт быков и коров
void calculateBullsAndCows(const char *secret, const char *guess, int *bulls, int *cows)
{
    *bulls = 0;
    *cows = 0;

    // Массивы для отслеживания использованных символов
    int secretUsed[MAX_WORD_LENGTH] = {0};
    int guessUsed[MAX_WORD_LENGTH] = {0};

    // Первый проход - считаем быков
    const char *s = secret;
    const char *g = guess;
    int sPos = 0, gPos = 0;

    while (*s && *g)
    {
        int sLen = 1;
        if ((*s & 0x80) == 0)
            sLen = 1;
        else if ((*s & 0xE0) == 0xC0)
            sLen = 2;
        else if ((*s & 0xF0) == 0xE0)
            sLen = 3;
        else if ((*s & 0xF8) == 0xF0)
            sLen = 4;

        int gLen = 1;
        if ((*g & 0x80) == 0)
            gLen = 1;
        else if ((*g & 0xE0) == 0xC0)
            gLen = 2;
        else if ((*g & 0xF0) == 0xE0)
            gLen = 3;
        else if ((*g & 0xF8) == 0xF0)
            gLen = 4;

        if (sLen == gLen && strncmp(s, g, sLen) == 0)
        {
            (*bulls)++;
            secretUsed[sPos] = 1;
            guessUsed[gPos] = 1;
        }

        s += sLen;
        g += gLen;
        sPos++;
        gPos++;
    }

    // Второй проход - считаем коров (только для неиспользованных символов)
    s = secret;
    sPos = 0;
    while (*s)
    {
        int sLen = 1;
        if ((*s & 0x80) == 0)
            sLen = 1;
        else if ((*s & 0xE0) == 0xC0)
            sLen = 2;
        else if ((*s & 0xF0) == 0xE0)
            sLen = 3;
        else if ((*s & 0xF8) == 0xF0)
            sLen = 4;

        if (!secretUsed[sPos])
        {
            g = guess;
            gPos = 0;
            while (*g)
            {
                int gLen = 1;
                if ((*g & 0x80) == 0)
                    gLen = 1;
                else if ((*g & 0xE0) == 0xC0)
                    gLen = 2;
                else if ((*g & 0xF0) == 0xE0)
                    gLen = 3;
                else if ((*g & 0xF8) == 0xF0)
                    gLen = 4;

                if (!guessUsed[gPos] && sLen == gLen && strncmp(s, g, sLen) == 0)
                {
                    (*cows)++;
                    guessUsed[gPos] = 1;
                    break;
                }

                g += gLen;
                gPos++;
            }
        }

        s += sLen;
        sPos++;
    }
}

// Структура для передачи в поток
typedef struct
{
    int client_id;
    int pipe_read_fd;
    int pipe_write_fd;
} ClientThreadData;

// Обработка клиента
void *handleClient(void *arg)
{
    ClientThreadData *data = (ClientThreadData *)arg;
    int pipe_read_fd = data->pipe_read_fd;
    int pipe_write_fd = data->pipe_write_fd;
    int client_id = data->client_id;
    free(data);

    int currentPlayerId = -1;
    int currentGameId = -1;

    printf("Новый клиент подключился (ID: %d)\n", client_id);

    while (1)
    {
        Message request, response;
        initMessage(&request);
        initMessage(&response);

        if (!receiveMessage(pipe_read_fd, &request))
        {
            break;
        }

        switch (request.type)
        {
        case MSG_LIST_GAMES:
        {
            printf("Запрос списка игр\n");

            pthread_mutex_lock(&serverMutex);

            response.type = MSG_GAME_LIST;
            response.gamesCount = 0;

            if (gameCount == 0)
            {
                snprintf(response.data, MAX_MESSAGE_SIZE, "Нет активных игр");
            }
            else
            {
                char buffer[MAX_MESSAGE_SIZE] = "";
                int activeGames = 0;

                for (int i = 0; i < gameCount; i++)
                {
                    if (games[i].isActive)
                    {
                        activeGames++;
                        char gameInfo[128];
                        snprintf(gameInfo, sizeof(gameInfo),
                                 "%d. '%s' - игроков: %d/%d, длина слова: %d\n",
                                 activeGames, games[i].name, games[i].playerCount,
                                 games[i].maxPlayers, games[i].wordLength);
                        size_t bufLen = strlen(buffer);
                        size_t remaining = MAX_MESSAGE_SIZE - bufLen - 1;
                        if (remaining > 0)
                        {
                            strncat(buffer, gameInfo, remaining);
                        }
                    }
                }

                if (activeGames == 0)
                {
                    snprintf(response.data, MAX_MESSAGE_SIZE, "Нет активных игр");
                }
                else
                {
                    response.gamesCount = activeGames;
                    snprintf(response.data, MAX_MESSAGE_SIZE,
                             "Активные игры (%d):\n%s", activeGames, buffer);
                }
            }

            pthread_mutex_unlock(&serverMutex);
            sendMessage(pipe_write_fd, &response);
            break;
        }

        case MSG_CREATE_GAME:
        {
            printf("Запрос на создание игры '%s' (длина: %d, макс игроков: %d)\n",
                   request.gameName, request.wordLength, request.maxPlayers);

            pthread_mutex_lock(&serverMutex);

            // Проверяем, нет ли уже игры с таким именем
            int gameExists = 0;
            for (int i = 0; i < gameCount; i++)
            {
                if (strcmp(games[i].name, request.gameName) == 0 && games[i].isActive)
                {
                    gameExists = 1;
                    break;
                }
            }

            if (gameExists)
            {
                response.type = MSG_ERROR;
                snprintf(response.data, MAX_MESSAGE_SIZE,
                         "Игра с именем '%s' уже существует. Выберите другое имя или присоединитесь к ней.",
                         request.gameName);
            }
            else if (gameCount >= MAX_GAMES)
            {
                response.type = MSG_ERROR;
                snprintf(response.data, MAX_MESSAGE_SIZE,
                         "Достигнут лимит игр (%d). Подождите, пока закончатся существующие игры.",
                         MAX_GAMES);
            }
            else
            {
                // Создаём новую игру
                Game *newGame = &games[gameCount++];
                pthread_mutex_init(&newGame->mutex, NULL);

                newGame->id = nextGameId++;
                snprintf(newGame->name, MAX_GAME_NAME, "%s", request.gameName);
                newGame->wordLength = request.wordLength;
                newGame->maxPlayers = request.maxPlayers;
                getRandomWord(request.wordLength, newGame->secretWord);
                newGame->playerCount = 0;
                newGame->isActive = 1;
                newGame->winnerId = -1;

                response.type = MSG_GAME_CREATED;
                response.gameId = newGame->id;
                response.wordLength = newGame->wordLength;
                response.maxPlayers = newGame->maxPlayers;
                snprintf(response.gameName, MAX_GAME_NAME, "%s", newGame->name);
                snprintf(response.data, MAX_MESSAGE_SIZE,
                         "Игра '%s' создана! Длина слова: %d, Максимум игроков: %d",
                         newGame->name, newGame->wordLength, newGame->maxPlayers);

                printf("Игра '%s' создана (ID: %d, секретное слово: %s)\n",
                       newGame->name, newGame->id, newGame->secretWord);
            }

            pthread_mutex_unlock(&serverMutex);
            sendMessage(pipe_write_fd, &response);
            break;
        }

        case MSG_JOIN_GAME:
        {
            printf("[JOIN] %s -> %s\n", request.playerName, request.gameName);

            pthread_mutex_lock(&serverMutex);

            // Ищем игру по имени
            Game *targetGame = NULL;
            for (int i = 0; i < gameCount; i++)
            {
                if (strcmp(games[i].name, request.gameName) == 0 && games[i].isActive)
                {
                    targetGame = &games[i];
                    break;
                }
            }

            if (targetGame == NULL)
            {
                printf("Игра '%s' не найдена, отправка ошибки\n", request.gameName);
                response.type = MSG_ERROR;
                snprintf(response.data, MAX_MESSAGE_SIZE,
                         "Игра '%s' не найдена. Создайте её или проверьте название.",
                         request.gameName);
                pthread_mutex_unlock(&serverMutex);
                sendMessage(pipe_write_fd, &response);
            }
            else
            {
                pthread_mutex_lock(&targetGame->mutex);
                pthread_mutex_unlock(&serverMutex);

                if (targetGame->playerCount >= targetGame->maxPlayers)
                {
                    response.type = MSG_ERROR;
                    snprintf(response.data, MAX_MESSAGE_SIZE,
                             "Игра '%s' заполнена (макс. игроков: %d)",
                             targetGame->name, targetGame->maxPlayers);
                }
                else if (targetGame->winnerId != -1)
                {
                    response.type = MSG_ERROR;
                    snprintf(response.data, MAX_MESSAGE_SIZE,
                             "Игра '%s' уже завершена", targetGame->name);
                }
                else
                {
                    // Добавляем игрока
                    Player *player = &targetGame->players[targetGame->playerCount++];

                    // Генерируем ID игрока под защитой мьютекса
                    pthread_mutex_lock(&serverMutex);
                    player->id = nextPlayerId++;
                    pthread_mutex_unlock(&serverMutex);

                    snprintf(player->name, MAX_PLAYER_NAME, "%s", request.playerName);
                    player->pipe_read_fd = pipe_read_fd;
                    player->pipe_write_fd = pipe_write_fd;
                    player->isActive = 1;
                    player->attempts = 0;

                    currentPlayerId = player->id;
                    currentGameId = targetGame->id;

                    response.type = MSG_GAME_JOINED;
                    response.playerId = player->id;
                    response.gameId = targetGame->id;
                    response.wordLength = targetGame->wordLength;
                    response.maxPlayers = targetGame->maxPlayers;
                    response.currentPlayers = targetGame->playerCount;
                    snprintf(response.gameName, MAX_GAME_NAME, "%s", targetGame->name);
                    snprintf(response.data, MAX_MESSAGE_SIZE,
                             "Добро пожаловать в игру '%s'! Игроков: %d/%d. Длина слова: %d букв.",
                             targetGame->name, targetGame->playerCount,
                             targetGame->maxPlayers, targetGame->wordLength);

                    printf("Игрок '%s' присоединился к игре '%s' (ID: %d, всего игроков: %d)\n",
                           player->name, targetGame->name, player->id, targetGame->playerCount);

                    // Уведомляем всех остальных игроков
                    Message notifyMsg;
                    initMessage(&notifyMsg);
                    notifyMsg.type = MSG_PLAYER_JOINED;
                    snprintf(notifyMsg.data, MAX_MESSAGE_SIZE,
                             "Игрок '%s' присоединился к игре. Игроков: %d/%d",
                             player->name, targetGame->playerCount, targetGame->maxPlayers);
                    notifyAllPlayers(targetGame, &notifyMsg, player->id);
                }

                pthread_mutex_unlock(&targetGame->mutex);
                if (!sendMessage(pipe_write_fd, &response))
                {
                    printf("ОШИБКА: не удалось отправить ответ клиенту\n");
                }
            }
            break;
        }

        case MSG_MAKE_GUESS:
        {
            // Находим игру по currentGameId
            Game *targetGame = NULL;
            pthread_mutex_lock(&serverMutex);
            for (int i = 0; i < gameCount; i++)
            {
                if (games[i].id == currentGameId && games[i].isActive)
                {
                    targetGame = &games[i];
                    break;
                }
            }
            pthread_mutex_unlock(&serverMutex);

            if (targetGame == NULL)
            {
                response.type = MSG_ERROR;
                snprintf(response.data, MAX_MESSAGE_SIZE, "Игра не найдена");
                sendMessage(pipe_write_fd, &response);
                break;
            }

            pthread_mutex_lock(&targetGame->mutex);

            Player *player = NULL;
            for (int i = 0; i < targetGame->playerCount; i++)
            {
                if (targetGame->players[i].id == currentPlayerId)
                {
                    player = &targetGame->players[i];
                    break;
                }
            }

            if (!player)
            {
                response.type = MSG_ERROR;
                snprintf(response.data, MAX_MESSAGE_SIZE, "Вы не в игре");
                pthread_mutex_unlock(&targetGame->mutex);
                sendMessage(pipe_write_fd, &response);
                break;
            }

            if (targetGame->winnerId != -1)
            {
                response.type = MSG_ERROR;
                snprintf(response.data, MAX_MESSAGE_SIZE, "Игра уже завершена");
                pthread_mutex_unlock(&targetGame->mutex);
                sendMessage(pipe_write_fd, &response);
                break;
            }

            // Проверяем длину слова
            int guessLen = utf8_strlen(request.data);
            if (guessLen != targetGame->wordLength)
            {
                response.type = MSG_ERROR;
                snprintf(response.data, MAX_MESSAGE_SIZE,
                         "Слово должно содержать %d букв", targetGame->wordLength);
                pthread_mutex_unlock(&targetGame->mutex);
                sendMessage(pipe_write_fd, &response);
                break;
            }

            player->attempts++;

            int bulls, cows;
            calculateBullsAndCows(targetGame->secretWord, request.data, &bulls, &cows);

            response.type = MSG_GUESS_RESULT;
            response.bulls = bulls;
            response.cows = cows;
            snprintf(response.data, MAX_MESSAGE_SIZE, "%s", request.data);

            printf("Игрок '%s' попытка: '%s' -> %d быков, %d коров\n",
                   player->name, request.data, bulls, cows);

            // Проверяем победу
            if (bulls == targetGame->wordLength)
            {
                targetGame->winnerId = player->id;

                // Отправляем сообщение о победе победителю
                Message winMsg;
                initMessage(&winMsg);
                winMsg.type = MSG_GAME_WON;
                winMsg.bulls = player->attempts;
                snprintf(winMsg.playerName, MAX_PLAYER_NAME, "%s", player->name);
                snprintf(winMsg.data, MAX_MESSAGE_SIZE, "%s", targetGame->secretWord);
                snprintf(winMsg.gameName, MAX_GAME_NAME, "%s", targetGame->name);

                printf("ПОБЕДА! Игрок '%s' угадал слово '%s' за %d попыток в игре '%s'\n",
                       player->name, targetGame->secretWord, player->attempts, targetGame->name);

                sendMessage(pipe_write_fd, &winMsg);

                // Уведомляем всех остальных игроков о победе (notifyAllPlayers сам блокирует мьютекс)
                notifyAllPlayers(targetGame, &winMsg, player->id);

                // Сбрасываем игру для новой партии
                targetGame->isActive = 0;
                targetGame->playerCount = 0;
                targetGame->winnerId = -1;
                memset(targetGame->secretWord, 0, sizeof(targetGame->secretWord));
                for (int i = 0; i < MAX_PLAYERS_PER_GAME; i++)
                {
                    targetGame->players[i].isActive = 0;
                    targetGame->players[i].pipe_read_fd = -1;
                    targetGame->players[i].pipe_write_fd = -1;
                    memset(targetGame->players[i].name, 0, MAX_PLAYER_NAME);
                }
                pthread_mutex_unlock(&targetGame->mutex);

                printf("Игра '%s' завершена. Можно создать новую игру.\n", targetGame->name);
            }
            else
            {
                pthread_mutex_unlock(&targetGame->mutex);
                sendMessage(pipe_write_fd, &response);
            }

            break;
        }

        case MSG_LEAVE_GAME:
        {
            // Находим игру по currentGameId
            Game *targetGame = NULL;
            pthread_mutex_lock(&serverMutex);
            for (int i = 0; i < gameCount; i++)
            {
                if (games[i].id == currentGameId)
                {
                    targetGame = &games[i];
                    break;
                }
            }
            pthread_mutex_unlock(&serverMutex);

            if (targetGame != NULL)
            {
                pthread_mutex_lock(&targetGame->mutex);

                for (int i = 0; i < targetGame->playerCount; i++)
                {
                    if (targetGame->players[i].id == currentPlayerId)
                    {
                        targetGame->players[i].isActive = 0;

                        printf("Игрок '%s' покинул игру '%s'\n",
                               targetGame->players[i].name, targetGame->name);

                        pthread_mutex_unlock(&targetGame->mutex);
                        goto disconnect;
                    }
                }

                pthread_mutex_unlock(&targetGame->mutex);
            }
            break;
        }

        case MSG_DISCONNECT:
            goto disconnect;

        default:
            response.type = MSG_ERROR;
            snprintf(response.data, MAX_MESSAGE_SIZE, "Неизвестная команда");
            sendMessage(pipe_write_fd, &response);
            break;
        }
    }

disconnect:
    // Убираем игрока при отключении
    Game *targetGame = NULL;
    pthread_mutex_lock(&serverMutex);
    for (int i = 0; i < gameCount; i++)
    {
        if (games[i].id == currentGameId)
        {
            targetGame = &games[i];
            break;
        }
    }
    pthread_mutex_unlock(&serverMutex);

    if (targetGame != NULL)
    {
        pthread_mutex_lock(&targetGame->mutex);
        for (int i = 0; i < targetGame->playerCount; i++)
        {
            if (targetGame->players[i].id == currentPlayerId && targetGame->players[i].isActive)
            {
                targetGame->players[i].isActive = 0;
                printf("Игрок '%s' отключился от игры '%s'\n",
                       targetGame->players[i].name, targetGame->name);
                break;
            }
        }
        pthread_mutex_unlock(&targetGame->mutex);
    }

    close(pipe_read_fd);
    close(pipe_write_fd);

    // Удаляем pipes клиента
    char pipe_to_server[256], pipe_to_client[256];
    snprintf(pipe_to_server, sizeof(pipe_to_server), "%sclient_%d_to_server", PIPE_DIR, client_id);
    snprintf(pipe_to_client, sizeof(pipe_to_client), "%sclient_%d_from_server", PIPE_DIR, client_id);
    unlink(pipe_to_server);
    unlink(pipe_to_client);

    printf("Клиент %d отключился\n", client_id);

    return NULL;
}

int main()
{
    setlocale(LC_ALL, "");
    // Инициализация генератора случайных чисел с дополнительной энтропией
    srand((unsigned int)(time(NULL) ^ getpid()));

    // Инициализация глобального состояния
    gameCount = 0;
    nextGameId = 1;
    nextClientId = 1;
    pthread_mutex_init(&serverMutex, NULL);

    // Инициализация всех игр
    for (int i = 0; i < MAX_GAMES; i++)
    {
        memset(&games[i], 0, sizeof(Game));
        games[i].isActive = 0;
        pthread_mutex_init(&games[i].mutex, NULL);
        for (int j = 0; j < MAX_PLAYERS_PER_GAME; j++)
        {
            games[i].players[j].pipe_read_fd = -1;
            games[i].players[j].pipe_write_fd = -1;
        }
    }

    loadDictionary();

    // Удаляем старый pipe если существует
    unlink(MAIN_PIPE);

    // Создаем главный FIFO pipe для подключений
    if (mkfifo(MAIN_PIPE, 0666) < 0)
    {
        perror("Ошибка создания main pipe");
        return 1;
    }

    printf("╔═══════════════════════════════════════════════╗\n");
    printf("║   Сервер 'Быки и Коровы' запущен (FIFO)      ║\n");
    printf("╚═══════════════════════════════════════════════╝\n");
    printf("Main pipe: %s\n", MAIN_PIPE);
    printf("Ожидание подключений...\n\n");

    while (1)
    {
        // Открываем главный pipe для чтения (блокируется пока клиент не подключится)
        int main_fd = open(MAIN_PIPE, O_RDONLY);
        if (main_fd < 0)
        {
            perror("Ошибка открытия main pipe");
            continue;
        }

        // Читаем ID клиента
        int client_id;
        ssize_t n = read(main_fd, &client_id, sizeof(client_id));
        if (n != sizeof(client_id))
        {
            close(main_fd);
            continue;
        }

        printf("Получен запрос на подключение от клиента ID: %d\n", client_id);

        // Формируем имена pipes для этого клиента
        char pipe_to_server[256], pipe_to_client[256];
        snprintf(pipe_to_server, sizeof(pipe_to_server), "%sclient_%d_to_server", PIPE_DIR, client_id);
        snprintf(pipe_to_client, sizeof(pipe_to_client), "%sclient_%d_from_server", PIPE_DIR, client_id);

        int pipe_read_fd = open(pipe_to_server, O_RDONLY);
        if (pipe_read_fd < 0)
        {
            perror("Ошибка открытия pipe_to_server");
            close(main_fd);
            continue;
        }

        int pipe_write_fd = open(pipe_to_client, O_WRONLY);
        if (pipe_write_fd < 0)
        {
            perror("Ошибка открытия pipe_to_client");
            close(pipe_read_fd);
            close(main_fd);
            continue;
        }

        close(main_fd);
        printf("Клиент %d подключен (read_fd=%d, write_fd=%d)\n",
               client_id, pipe_read_fd, pipe_write_fd);

        // Создаем поток для клиента
        ClientThreadData *data = malloc(sizeof(ClientThreadData));
        data->client_id = client_id;
        data->pipe_read_fd = pipe_read_fd;
        data->pipe_write_fd = pipe_write_fd;

        pthread_t thread_id;
        if (pthread_create(&thread_id, NULL, handleClient, data) != 0)
        {
            perror("Ошибка создания потока");
            close(pipe_read_fd);
            close(pipe_write_fd);
            free(data);
            continue;
        }

        pthread_detach(thread_id);
    }

    // Очистка
    unlink(MAIN_PIPE);
    pthread_mutex_destroy(&serverMutex);
    for (int i = 0; i < MAX_GAMES; i++)
    {
        pthread_mutex_destroy(&games[i].mutex);
    }

    return 0;
}
