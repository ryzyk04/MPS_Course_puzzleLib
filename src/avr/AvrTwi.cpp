#include "PuzzleBus/AvrTwi.h"

#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/atomic.h>
#include <util/twi.h>
#include <string.h>

namespace PuzzleBus {
namespace {

// Разрешает аппаратуре продолжить обмен; acknowledge управляет ответом ACK/NACK.
// TWINT сбрасывается записью единицы, TWEN/TWIE включают TWI и его прерывание.
void resume(bool acknowledge = true)
{
    TWCR = _BV(TWINT) | _BV(TWEN) | _BV(TWIE) |
           (acknowledge ? _BV(TWEA) : 0);
}

// Диагностический счётчик останавливается на максимуме, а не оборачивается в ноль.
void increment(volatile uint16_t &counter)
{
    if (counter != UINT16_MAX) {
        ++counter;
    }
}

} // namespace

AvrTwiNode *AvrTwiNode::instance_ = nullptr;

// Настраивает аппаратный TWI как ведомый. Только один объект может владеть им.
bool AvrTwiNode::begin(uint8_t address)
{
    if (active_ || instance_ || address < 0x08 || address > 0x77 ||
        node_.status().type == PuzzleType::Unknown) {
        return false;
    }

    // До первого запроса мастера уже должен быть готов корректный статус Waiting.
    publish();

    // Внутри блока ISR не вмешивается; после блока прежний режим прерываний вернётся.
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        pending_ = false;
        dropped_ = 0;
        busErrors_ = 0;
        rejected_ = 0;
        receivingActive_ = false;
        receiveSize_ = 0;
        transmitIndex_ = 0;
        instance_ = this;
        active_ = true;

        // General call выключен, маска адреса нулевая.
        TWAR = uint8_t(address << 1); // Адрес занимает старшие 7 бит регистра TWAR.
        TWAMR = 0;
        resume();
    }

    return true;
}

// Отключает блок и отвязывает ISR от объекта; глобальные прерывания не выключает.
void AvrTwiNode::end()
{
    if (!active_) {
        return;
    }

    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        TWCR = 0;
        TWAR = 0;
        TWAMR = 0;
        instance_ = nullptr;
        active_ = false;
        pending_ = false;
        receivingActive_ = false;
    }
}

// Готовит ответ заранее: обработчику прерывания останется только выдать байты.
void AvrTwiNode::publish()
{
    Frame frame;
    frame.status = node_.status();
    uint8_t packet[FRAME_SIZE];

    if (!encode(frame, packet, sizeof(packet))) {
        return;
    }

    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        memcpy(reply_, packet, sizeof(packet));
    }
}

// Тяжёлая работа вне ISR: декодирование, приём команды и подготовка статуса.
void AvrTwiNode::update()
{
    if (!active_) {
        return;
    }

    uint8_t packet[FRAME_SIZE];
    bool available;

    // Копируем пакет до освобождения ящика, чтобы ISR не затёр его посередине чтения.
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        available = pending_;
        if (available) {
            memcpy(packet, received_, sizeof(packet));
            pending_ = false;
        }
    }

    if (available) {
        Frame frame;
        if (decode(packet, sizeof(packet), frame) != DecodeResult::Ok ||
            !node_.receive(frame)) {
            if (rejected_ != UINT16_MAX) {
                ++rejected_;
            }
        }
    }

    publish();
}

// На 8-битном AVR чтение 16 бит защищаем от изменения счётчика между двумя байтами.
uint16_t AvrTwiNode::droppedPackets() const
{
    uint16_t value;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        value = dropped_;
    }
    return value;
}

// Также атомарно читаем аппаратный счётчик ошибок.
uint16_t AvrTwiNode::busErrors() const
{
    uint16_t value;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        value = busErrors_;
    }
    return value;
}

// Вызывается в ISR после STOP/repeated START: здесь только проверка длины и копия.
void AvrTwiNode::finishReceive()
{
    if (!receivingActive_) {
        return;
    }

    // В очереди одно место: если основной цикл ещё не забрал пакет, новый теряется.
    if (receiveSize_ != FRAME_SIZE || pending_) {
        increment(dropped_);
    } else {
        memcpy(received_, receiving_, FRAME_SIZE);
        pending_ = true;
    }

    receivingActive_ = false;
}

// Аппаратура сообщает этап обмена через TW_STATUS; TWDR содержит байт данных.
// Игровая логика здесь не вызывается, чтобы обработчик оставался коротким.
void AvrTwiNode::handleInterrupt()
{
    AvrTwiNode *node = instance_;
    if (!node) {
        TWCR = 0;
        return;
    }

    switch (TW_STATUS) {
        case TW_SR_SLA_ACK:
        case TW_SR_ARB_LOST_SLA_ACK:
            // Мастер обратился к нам для записи: начинаем новый входящий пакет.
            node->receiveSize_ = 0;
            node->receivingActive_ = true;
            resume();
            break;

        case TW_SR_DATA_ACK:
            // Аппаратура приняла очередной байт от мастера.
            if (node->receivingActive_ && node->receiveSize_ < FRAME_SIZE) {
                node->receiving_[node->receiveSize_++] = TWDR;
                // После 22 байт следующий байт получает NACK.
                resume(node->receiveSize_ < FRAME_SIZE);
            } else {
                if (node->receivingActive_) {
                    increment(node->dropped_);
                }
                node->receivingActive_ = false;
                resume();
            }
            break;

        case TW_SR_DATA_NACK:
            // Лишний байт отвергнут аппаратно. Всю транзакцию отклоняем.
            if (node->receivingActive_) {
                increment(node->dropped_);
            }
            node->receivingActive_ = false;
            resume();
            break;

        case TW_SR_STOP:
            // Этот статус приходит и при repeated START.
            node->finishReceive();
            resume();
            break;

        case TW_ST_SLA_ACK:
        case TW_ST_ARB_LOST_SLA_ACK:
            // Мастер запросил чтение. Фиксируем снимок и сразу выдаём первый байт.
            // Один запрос читает один цельный снимок даже при update() между ISR.
            memcpy(node->transmitting_, node->reply_, FRAME_SIZE);
            node->transmitIndex_ = 1;
            TWDR = node->transmitting_[0];
            resume();
            break;

        case TW_ST_DATA_ACK:
            // Мастер принял предыдущий байт и просит следующий.
            if (node->transmitIndex_ < FRAME_SIZE) {
                TWDR = node->transmitting_[node->transmitIndex_++];
                resume(node->transmitIndex_ < FRAME_SIZE);
            } else {
                TWDR = 0xFF;
                resume(false);
            }
            break;

        case TW_ST_DATA_NACK:
        case TW_ST_LAST_DATA:
            // Мастер закончил чтение, в том числе досрочно.
            node->transmitIndex_ = 0;
            resume();
            break;

        case TW_BUS_ERROR:
            // Прерываем повреждённую транзакцию и возвращаем блок к ожиданию адреса.
            if (node->receivingActive_) {
                increment(node->dropped_);
            }
            node->receivingActive_ = false;
            increment(node->busErrors_);
            // TWSTO сбрасывает аппаратный блок в неадресованное состояние.
            TWCR = _BV(TWINT) | _BV(TWSTO) | _BV(TWEN) | _BV(TWIE) | _BV(TWEA);
            break;

        case TW_NO_INFO:
            // Нет нового события аппаратного блока.
            break;

        default:
            node->receivingActive_ = false;
            resume();
            break;
    }
}

} // namespace PuzzleBus

// Настоящая точка входа прерывания AVR: передаём управление активному объекту.
ISR(TWI_vect)
{
    PuzzleBus::AvrTwiNode::handleInterrupt();
}
