#pragma once

#include "Protocol.h"

namespace PuzzleBus {

// Хранит состояние головоломки и принимает команды, не зная ничего об I²C.
// Все методы вызываются из основного цикла, а не из прерываний.
class PuzzleNode {
public:
    explicit PuzzleNode(PuzzleType type);

    const Status &status() const
    {
        return status_;
    }

    // Принимает уже декодированный пакет. Повтор команды не сбрасывает прогресс.
    bool receive(const Frame &frame);

    // Забирает одну команду для обработки игровым кодом.
    bool takeCommand(Command &command);

    // Переводит Preparing в Playing после фактической генерации задания.
    bool ready();

    // Ошибки принимаются только в Playing. Счётчики насыщаются на 65535.
    bool smallError();
    bool bigError();

    // true — решена, false — завершена без возможности продолжить.
    bool finish(bool solved);

private:
    Status status_;

    // Почтовый ящик для игрового кода: команда ждёт вызова takeCommand().
    Command command_;
    bool pending_ = false;
};

} // namespace PuzzleBus
