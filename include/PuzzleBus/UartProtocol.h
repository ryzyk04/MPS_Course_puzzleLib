#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

// Строки до 47 символов. Повреждённая/слишком длинная строка отбрасывается
// целиком до LF, чтобы её хвост не стал отдельной командой.
struct UartLineReader {
    char buffer[48] = {};
    uint8_t length = 0;
    bool overflow = false;

    template<class Handler>
    void feed(char value, Handler handler)
    {
        if (value == '\r') {
            return;
        }
        if (value == '\n') {
            if (!overflow && length) {
                buffer[length] = 0;
                handler(buffer);
            }
            length = 0;
            overflow = false;
        } else if (!overflow) {
            if (value == 0 || length >= sizeof(buffer) - 1) {
                overflow = true;
            } else {
                buffer[length++] = value;
            }
        }
    }
};

// Числа разбираются без heap, знака и переполнения целевого типа.
// Выходной аргумент меняется после полной проверки.
template<class Id>
inline bool uartParseId(const char *line, const char *prefix, Id &id, bool allowZero = false)
{
    if (!line || !prefix) { return false; }

    const size_t prefixLength = strlen(prefix);
    if (strncmp(line, prefix, prefixLength)) {
        return false;
    }

    const char *position = line + prefixLength;
    if (!*position) {
        return false;
    }

    Id value = 0;
    for (; *position; ++position) {
        if (*position < '0' || *position > '9') {
            return false;
        }
        const uint8_t digit = uint8_t(*position - '0');
        if (value > (Id(-1) - digit) / 10) {
            return false;
        }
        value = value * 10 + digit;
    }

    if (!value && !allowZero) {
        return false;
    }
    id = value;
    return true;
}

inline bool uartParseGeneration(const char *line, uint64_t &id,
                                uint16_t &seed, uint8_t &level)
{
    if (!line || strlen(line) >= 48) {
        return false;
    }

    char copy[48];
    strcpy(copy, line);
    const char *prefix = "E:GENERATE:";
    if (strncmp(copy, prefix, strlen(prefix))) {
        return false;
    }

    char *seedStart = strchr(copy + strlen(prefix), ':');
    if (!seedStart) {
        return false;
    }
    *seedStart++ = 0;

    char *levelStart = strchr(seedStart, ':');
    if (!levelStart) {
        return false;
    }
    *levelStart++ = 0;

    uint64_t parsedId;
    uint16_t parsedSeed;
    uint8_t parsedLevel;
    if (!uartParseId(copy, prefix, parsedId) ||
        !uartParseId(seedStart, "", parsedSeed, true) || parsedSeed > 9999 ||
        !uartParseId(levelStart, "", parsedLevel, true) || parsedLevel > 2) {
        return false;
    }

    id = parsedId;
    seed = parsedSeed;
    level = parsedLevel;
    return true;
}

namespace PuzzleBus {
namespace GatewayUart {

constexpr uint8_t SIMON = 2;
constexpr uint8_t LABYRINTH = 3;

// G:<module>:<READY|ERROR|SOLVED|ONLINE|OFFLINE>:<round>:<counter>
inline bool parseEvent(const char *line, uint8_t &module, char *event,
                       uint64_t &round, uint16_t &counter, const char *prefix = "G:")
{
    if (!line || !event || !prefix) { return false; }

    const size_t prefixSize = strlen(prefix);
    if (strlen(line) >= 48 || strncmp(line, prefix, prefixSize)) {
        return false;
    }

    char copy[48];
    strcpy(copy, line);
    char *kind = strchr(copy + prefixSize, ':');
    if (!kind) {
        return false;
    }
    *kind++ = 0;
    char *roundStart = strchr(kind, ':');
    if (!roundStart) {
        return false;
    }
    *roundStart++ = 0;
    char *value = strchr(roundStart, ':');
    if (!value) {
        return false;
    }
    *value++ = 0;

    uint8_t parsedModule;
    uint64_t parsedRound;
    uint16_t parsedCounter;
    if (!uartParseId(copy + prefixSize, "", parsedModule) ||
        (parsedModule != SIMON && parsedModule != LABYRINTH) ||
        !uartParseId(roundStart, "", parsedRound, true) ||
        !uartParseId(value, "", parsedCounter, true)) {
        return false;
    }
    if (strcmp(kind, "READY") && strcmp(kind, "ERROR") && strcmp(kind, "SOLVED") &&
        strcmp(kind, "ONLINE") && strcmp(kind, "OFFLINE")) {
        return false;
    }

    strcpy(event, kind);
    module = parsedModule;
    round = parsedRound;
    counter = parsedCounter;
    return true;
}

} // namespace GatewayUart
} // namespace PuzzleBus

// Works with any sink providing print(const char *), including Arduino Stream.
template<class Sink>
void uartPrintId(Sink &sink, uint64_t value)
{
    char digits[21];
    char *end = digits + sizeof(digits);
    *--end = 0;
    do {
        *--end = char('0' + value % 10);
        value /= 10;
    } while (value);
    sink.print(end);
}
