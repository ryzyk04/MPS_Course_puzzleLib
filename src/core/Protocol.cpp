#include "PuzzleBus/Protocol.h"

namespace PuzzleBus {
namespace {

// Смещения принадлежат формату протокола, а не расположению полей C++-структуры.
constexpr uint8_t FRAME_MAGIC = 0xB7;
constexpr size_t MAGIC_OFFSET = 0;
constexpr size_t VERSION_OFFSET = 1;
constexpr size_t OPERATION_OFFSET = 2;
constexpr size_t TYPE_OFFSET = 3;
constexpr size_t ROUND_OFFSET = 4;
constexpr size_t SEED_OFFSET = 12;
constexpr size_t DIFFICULTY_OFFSET = 14;
constexpr size_t STATE_OFFSET = 15;
constexpr size_t SMALL_ERRORS_OFFSET = 16;
constexpr size_t BIG_ERRORS_OFFSET = 18;
constexpr size_t CRC_OFFSET = 20;

bool validFields(const Frame &frame)
{
    const Status &status = frame.status;
    const bool knownState =
        static_cast<uint8_t>(status.state) <= static_cast<uint8_t>(State::Stopped);

    if (status.type == PuzzleType::Unknown ||
        status.round.seed > 9999 ||
        status.round.difficulty > 2 ||
        !knownState) {
        return false;
    }

    switch (frame.operation) {
        case Operation::Generate:
            return validRound(status.round);

        case Operation::Stop:
            return status.round.id != 0;

        case Operation::Reset:
            return true;

        case Operation::Status:
            // До первого раунда ведомая отвечает Waiting с номером 0.
            return status.state == State::Waiting || status.round.id != 0;

        default:
            return false;
    }
}

uint16_t read16(const uint8_t *data)
{
    return uint16_t(data[0]) | (uint16_t(data[1]) << 8);
}

void write16(uint8_t *data, uint16_t value)
{
    data[0] = uint8_t(value);
    data[1] = uint8_t(value >> 8);
}

} // namespace

bool validRound(const RoundConfig &round)
{
    return round.id != 0 && round.seed <= 9999 && round.difficulty <= 2;
}

bool sameRound(const RoundConfig &first, const RoundConfig &second)
{
    return first.id == second.id &&
           first.seed == second.seed &&
           first.difficulty == second.difficulty;
}

uint16_t crc16(const uint8_t *data, size_t size)
{
    uint16_t crc = 0xFFFF;

    while (size--) {
        crc ^= *data++;

        for (uint8_t bit = 0; bit < 8; ++bit) {
            crc = uint16_t((crc >> 1) ^ ((crc & 1) ? 0xA001 : 0));
        }
    }

    return crc;
}

bool encode(const Frame &frame, uint8_t *out, size_t size)
{
    if (!out || size != FRAME_SIZE || !validFields(frame)) {
        return false;
    }

    const Status &status = frame.status;

    // Заголовок: сигнатура, версия и назначение пакета.
    out[MAGIC_OFFSET] = FRAME_MAGIC;
    out[VERSION_OFFSET] = PROTOCOL_VERSION;
    out[OPERATION_OFFSET] = static_cast<uint8_t>(frame.operation);
    out[TYPE_OFFSET] = static_cast<uint8_t>(status.type);

    // Параметры раунда. Все многобайтовые числа передаются little endian.
    for (uint8_t byte = 0; byte < 8; ++byte) {
        out[ROUND_OFFSET + byte] = uint8_t(status.round.id >> (8 * byte));
    }

    write16(out + SEED_OFFSET, status.round.seed);
    out[DIFFICULTY_OFFSET] = status.round.difficulty;

    // Состояние и накопительные счётчики ошибок.
    out[STATE_OFFSET] = static_cast<uint8_t>(status.state);
    write16(out + SMALL_ERRORS_OFFSET, status.smallErrors);
    write16(out + BIG_ERRORS_OFFSET, status.bigErrors);

    write16(out + CRC_OFFSET, crc16(out, CRC_OFFSET));
    return true;
}

DecodeResult decode(const uint8_t *data, size_t size, Frame &out)
{
    if (!data || size != FRAME_SIZE) {
        return DecodeResult::InvalidSize;
    }

    if (data[MAGIC_OFFSET] != FRAME_MAGIC) {
        return DecodeResult::InvalidHeader;
    }

    // Сначала проверяем целостность: повреждённый байт версии не должен
    // выглядеть как корректное сообщение от несовместимой прошивки.
    if (read16(data + CRC_OFFSET) != crc16(data, CRC_OFFSET)) {
        return DecodeResult::InvalidCrc;
    }

    if (data[VERSION_OFFSET] != PROTOCOL_VERSION) {
        return DecodeResult::IncompatibleVersion;
    }

    Frame frame;
    frame.operation = static_cast<Operation>(data[OPERATION_OFFSET]);
    frame.status.type = static_cast<PuzzleType>(data[TYPE_OFFSET]);

    for (uint8_t byte = 0; byte < 8; ++byte) {
        frame.status.round.id |= uint64_t(data[ROUND_OFFSET + byte]) << (8 * byte);
    }

    frame.status.round.seed = read16(data + SEED_OFFSET);
    frame.status.round.difficulty = data[DIFFICULTY_OFFSET];
    frame.status.state = static_cast<State>(data[STATE_OFFSET]);
    frame.status.smallErrors = read16(data + SMALL_ERRORS_OFFSET);
    frame.status.bigErrors = read16(data + BIG_ERRORS_OFFSET);

    if (!validFields(frame)) {
        return DecodeResult::InvalidFields;
    }

    // Выходной объект меняется только после всех проверок.
    out = frame;
    return DecodeResult::Ok;
}

} // namespace PuzzleBus
