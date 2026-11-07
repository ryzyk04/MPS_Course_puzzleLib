#pragma once

#include "Node.h"

namespace PuzzleBus {

// Ведомый TWI ATmega328P. Один объект владеет аппаратным блоком и TWI_vect.
// Глобальные прерывания приложение разрешает самостоятельно через sei().
class AvrTwiNode {
public:
    explicit AvrTwiNode(PuzzleNode &node)
        : node_(node)
    {
    }

    ~AvrTwiNode()
    {
        end();
    }

    AvrTwiNode(const AvrTwiNode &) = delete;
    AvrTwiNode &operator=(const AvrTwiNode &) = delete;

    bool begin(uint8_t address);
    void end();

    // Вызывать в основном цикле, в том числе после изменения состояния игры.
    void update();

    uint16_t droppedPackets() const;
    uint16_t rejectedPackets() const
    {
        return rejected_;
    }
    uint16_t busErrors() const;

    // Точка входа единственного ISR. Игровой код её не вызывает.
    static void handleInterrupt();

private:
    PuzzleNode &node_;
    bool active_ = false;

    volatile bool pending_ = false;
    volatile uint16_t dropped_ = 0;
    volatile uint16_t busErrors_ = 0;
    uint16_t rejected_ = 0;

    // Приём текущей транзакции и готовая команда имеют разные буферы.
    uint8_t receiving_[FRAME_SIZE] = {};
    uint8_t received_[FRAME_SIZE] = {};
    uint8_t reply_[FRAME_SIZE] = {};
    uint8_t transmitting_[FRAME_SIZE] = {};

    uint8_t receiveSize_ = 0;
    uint8_t transmitIndex_ = 0;
    bool receivingActive_ = false;

    void publish();
    void finishReceive();
    static AvrTwiNode *instance_;
};

} // namespace PuzzleBus
