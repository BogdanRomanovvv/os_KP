#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <string.h>
#include <stdint.h>

// Константы протокола
#define MAX_WORD_LENGTH 10
#define MAX_MESSAGE_SIZE 512
#define MAX_GAME_NAME 50
#define MAX_PLAYER_NAME 30
#define MAX_GAMES 100
#define MAX_PLAYERS_PER_GAME 10
#define MAX_WORDS 1000

// Типы сообщений
typedef enum
{
    // Клиент -> Сервер
    MSG_CREATE_GAME, // Создать игру (только первый игрок)
    MSG_JOIN_GAME,   // Присоединиться к игре
    MSG_LIST_GAMES,  // Запросить список игр
    MSG_MAKE_GUESS,  // Сделать попытку
    MSG_LEAVE_GAME,  // Покинуть игру
    MSG_DISCONNECT,  // Отключиться

    // Сервер -> Клиент
    MSG_GAME_CREATED,  // Игра создана
    MSG_GAME_JOINED,   // Присоединились к игре
    MSG_GAME_LIST,     // Список игр
    MSG_GUESS_RESULT,  // Результат попытки
    MSG_GAME_WON,      // Игра выиграна
    MSG_GAME_STATE,    // Состояние игры (уведомления)
    MSG_PLAYER_JOINED, // Игрок присоединился к игре
    MSG_PLAYER_LEFT,   // Игрок покинул игру
    MSG_ERROR          // Ошибка
} MessageType;

// Структура сообщения
typedef struct
{
    MessageType type;
    char gameName[MAX_GAME_NAME];
    char playerName[MAX_PLAYER_NAME];
    char data[MAX_MESSAGE_SIZE];
    int playerId;
    int gameId;
    int bulls;
    int cows;
    int wordLength;
    int maxPlayers;
    int currentPlayers;
    int gamesCount;
} Message;

// Инициализация сообщения
static inline void initMessage(Message *msg)
{
    msg->type = MSG_ERROR;
    msg->playerId = -1;
    msg->gameId = -1;
    msg->bulls = 0;
    msg->cows = 0;
    msg->wordLength = 0;
    msg->maxPlayers = 0;
    msg->currentPlayers = 0;
    memset(msg->gameName, 0, MAX_GAME_NAME);
    memset(msg->playerName, 0, MAX_PLAYER_NAME);
    memset(msg->data, 0, MAX_MESSAGE_SIZE);
}

#endif // PROTOCOL_H
