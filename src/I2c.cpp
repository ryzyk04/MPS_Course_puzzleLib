#include "PuzzleBus/I2c.h"

#include <string.h>

#if !defined(ARDUINO_ARCH_AVR) && !defined(ARDUINO_ARCH_ESP32)
#error "PuzzleBus I2C adapters currently support Arduino AVR and ESP32 only"
#endif

#if defined(ARDUINO_ARCH_AVR)
#include <util/atomic.h>
#endif

namespace PuzzleBus {

bool I2cTransport::write(uint8_t address, const uint8_t *data, size_t size)
{
    if (!data || size != FRAME_SIZE) {
        return false;
    }

    wire_.beginTransmission(address);

    const bool written = wire_.write(data, size) == size;
    const uint8_t result = wire_.endTransmission();

    return written && result == 0;
}

size_t I2cTransport::read(uint8_t address, uint8_t *data, size_t capacity)
{
    if (!data || capacity < FRAME_SIZE) {
        return 0;
    }

    const size_t reported = wire_.requestFrom(address, uint8_t(FRAME_SIZE));
    size_t received = 0;

    // Вычитываем буфер полностью даже при некорректном размере ответа.
    while (wire_.available()) {
        const int value = wire_.read();

        if (value >= 0 && received < capacity) {
            data[received] = uint8_t(value);
            ++received;
        }
    }

    if (reported != FRAME_SIZE || received != FRAME_SIZE) {
        return 0;
    }

    return received;
}

#if defined(ARDUINO_ARCH_AVR)

I2cNode *I2cNode::activeInstance_ = nullptr;

bool I2cNode::begin(uint8_t address)
{
    if (active_ || activeInstance_ ||
        address < 0x08 || address > 0x77 ||
        node_.status().type == PuzzleType::Unknown) {
        return false;
    }

    // Подготавливаем ответ до включения шины: мастер может обратиться сразу.
    publish();

    activeInstance_ = this;
    wire_.onReceive(onReceive);
    wire_.onRequest(onRequest);
    wire_.begin(address);

    active_ = true;
    return true;
}

void I2cNode::end()
{
    if (!active_) {
        return;
    }

    wire_.onReceive(nullptr);
    wire_.onRequest(nullptr);
    wire_.end();

    activeInstance_ = nullptr;
    active_ = false;

    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        pending_ = false;
    }
}

void I2cNode::publish()
{
    Frame frame;
    frame.status = node_.status();

    uint8_t packet[FRAME_SIZE];

    if (!encode(frame, packet, sizeof(packet))) {
        return;
    }

    // CRC считается с разрешёнными прерываниями. Блокируется только копирование,
    // чтобы обработчик запроса не увидел половину старого и половину нового ответа.
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        memcpy(reply_, packet, sizeof(packet));
    }
}

void I2cNode::update()
{
    if (!active_) {
        return;
    }

    uint8_t packet[FRAME_SIZE];
    bool available;

    // Забираем пакет из почтового ящика, освобождая место для следующего.
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        available = pending_;

        if (available) {
            memcpy(packet, received_, sizeof(packet));
            pending_ = false;
        }
    }

    // Разбор и обработка команды выполняются в основном цикле, не в прерывании.
    if (available) {
        Frame frame;
        const DecodeResult result = decode(packet, sizeof(packet), frame);

        if (result != DecodeResult::Ok || !node_.receive(frame)) {
            if (rejected_ != UINT16_MAX) {
                ++rejected_;
            }
        }
    }

    publish();
}

uint16_t I2cNode::droppedPackets() const
{
    uint16_t count;

    // На 8-битном AVR чтение 16-битного счётчика не является атомарным.
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        count = dropped_;
    }

    return count;
}

void I2cNode::onReceive(int size)
{
    I2cNode *instance = activeInstance_;

    if (!instance) {
        return;
    }

    uint8_t packet[FRAME_SIZE];
    size_t received = 0;

    while (instance->wire_.available()) {
        const int value = instance->wire_.read();

        if (value >= 0 && received < sizeof(packet)) {
            packet[received] = uint8_t(value);
            ++received;
        }
    }

    // Переполненный ящик не перезаписываем: основной цикл должен получить
    // предыдущую команду. Мастер позже повторит неподтверждённую передачу.
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        if (size != int(FRAME_SIZE) ||
            received != FRAME_SIZE ||
            instance->pending_) {
            if (instance->dropped_ != UINT16_MAX) {
                ++instance->dropped_;
            }
        } else {
            memcpy(instance->received_, packet, sizeof(packet));
            instance->pending_ = true;
        }
    }
}

void I2cNode::onRequest()
{
    I2cNode *instance = activeInstance_;

    if (!instance) {
        return;
    }

    uint8_t packet[FRAME_SIZE];

    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        memcpy(packet, instance->reply_, sizeof(packet));
    }

    // Здесь нет кодирования, генерации игры или работы с периферией.
    instance->wire_.write(packet, sizeof(packet));
}

#endif // ARDUINO_ARCH_AVR

} // namespace PuzzleBus
