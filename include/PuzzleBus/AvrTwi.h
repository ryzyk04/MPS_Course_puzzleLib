#pragma once

#include "Node.h"

namespace PuzzleBus {

// Ведомый TWI ATmega328P. Один объект владеет аппаратным блоком и TWI_vect.
// Глобальные прерывания приложение разрешает самостоятельно через sei().
class AvrTwiNode {
public:
    // Связывает аппаратный приёмник с состоянием модуля; шина ещё выключена.
    explicit AvrTwiNode(PuzzleNode &node)
        : node_(node)
    {
    }

    // При уничтожении освобождает аппаратный блок и обработчик прерывания.
    ~AvrTwiNode()
    {
        end();
    }

    // Аппаратный блок один: копировать его владельца запрещено.
    AvrTwiNode(const AvrTwiNode &) = delete;
    AvrTwiNode &operator=(const AvrTwiNode &) = delete;

    bool begin(uint8_t address); // Включить ведомый I²C на указанном 7-битном адресе.
    void end();                 // Отключить I²C и его прерывания; повторный вызов безопасен.

    // Забирает принятый пакет, передаёт в PuzzleNode и обновляет ответ мастеру.
    // Вызывать в основном цикле, в том числе после изменения состояния игры.
    void update();

    uint16_t droppedPackets() const; // Неполные, слишком длинные или не поместившиеся пакеты.
    // Пакеты правильной длины, отклонённые decode() или PuzzleNode::receive().
    uint16_t rejectedPackets() const
    {
        return rejected_;
    }
    uint16_t busErrors() const; // Аппаратные ошибки состояния шины.

    // Точка входа единственного ISR. Игровой код её не вызывает.
    static void handleInterrupt();

private:
    PuzzleNode &node_;
    bool active_ = false;

    // volatile: эти значения меняются и в прерывании, и в основном цикле.
    volatile bool pending_ = false; // received_ содержит пакет для update().
    volatile uint16_t dropped_ = 0;
    volatile uint16_t busErrors_ = 0;
    uint16_t rejected_ = 0;

    // Приём текущей транзакции и готовая команда имеют разные буферы.
    uint8_t receiving_[FRAME_SIZE] = {};   // Байты ещё идущей записи мастера.
    uint8_t received_[FRAME_SIZE] = {};    // Завершённый пакет для основного цикла.
    uint8_t reply_[FRAME_SIZE] = {};       // Последний подготовленный статус.
    uint8_t transmitting_[FRAME_SIZE] = {}; // Снимок статуса для текущего чтения.

    uint8_t receiveSize_ = 0;      // Сколько байтов принято в текущей транзакции.
    uint8_t transmitIndex_ = 0;    // Какой байт ответа выдавать следующим.
    bool receivingActive_ = false; // Идёт допустимая транзакция записи.

    // Кодирует статус и атомарно заменяет подготовленный ответ.
    void publish();
    // В конце записи переносит полный пакет в ящик для update().
    void finishReceive();
    // ISR находит через этот указатель единственный активный объект.
    static AvrTwiNode *instance_;
};

} // namespace PuzzleBus
