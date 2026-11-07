#pragma once

#include <Arduino.h>
#include <Wire.h>

#include "Master.h"
#include "Node.h"

namespace PuzzleBus {

// Адаптер мастера. Приложение само инициализирует Wire, выбирает пины,
// частоту шины и таймаут блокирующих операций.
class I2cTransport : public Transport {
public:
    explicit I2cTransport(TwoWire &wire)
        : wire_(wire)
    {
    }

    bool write(uint8_t address, const uint8_t *data, size_t size) override;
    size_t read(uint8_t address, uint8_t *data, size_t capacity) override;

private:
    TwoWire &wire_;
};

#if defined(ARDUINO_ARCH_AVR)

// Адаптер ведомой Uno. Обработчики Wire только копируют данные,
// а разбор пакетов и изменение PuzzleNode выполняются из update().
// У callbacks Wire нет контекста: активный адаптер в прошивке только один.
class I2cNode {
public:
    explicit I2cNode(PuzzleNode &node, TwoWire &wire)
        : node_(node),
          wire_(wire)
    {
    }

    ~I2cNode()
    {
        end();
    }

    I2cNode(const I2cNode &) = delete;
    I2cNode &operator=(const I2cNode &) = delete;

    // Инициализирует Wire в ведомом режиме и занимает единственный адаптер.
    bool begin(uint8_t address);
    void end();

    // Вызывать из loop(), в том числе после изменения состояния головоломки,
    // чтобы следующий запрос мастера получил свежий снимок.
    void update();

    // Пакеты, не поместившиеся в почтовый ящик или имеющие неверную длину.
    uint16_t droppedPackets() const;

    // Пакеты, отклонённые при разборе или обработке команды в основном цикле.
    uint16_t rejectedPackets() const
    {
        return rejected_;
    }

private:
    PuzzleNode &node_;
    TwoWire &wire_;
    bool active_ = false;

    // Эти поля разделяются между основным циклом и обработчиками Wire.
    // Обмен буферами выполняется с временно отключёнными прерываниями.
    volatile bool pending_ = false;
    volatile uint16_t dropped_ = 0;
    uint8_t received_[FRAME_SIZE] = {};
    uint8_t reply_[FRAME_SIZE] = {};

    uint16_t rejected_ = 0;

    void publish();

    static I2cNode *activeInstance_;
    static void onReceive(int size);
    static void onRequest();
};

#endif // ARDUINO_ARCH_AVR

} // namespace PuzzleBus
