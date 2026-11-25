#include "PuzzleBus/Protocol.h"

namespace PuzzleBus {
namespace { // Вспомогательные имена доступны только внутри этого файла.

// OFFSET — индекс первого байта поля в пакете. Нумерация начинается с 0.
// Это расположение данных при передаче, а не полей структуры Frame в памяти.
constexpr uint8_t FRAME_MAGIC = 0xB7; // Фиксированная сигнатура нашего формата.
constexpr size_t MAGIC_OFFSET = 0;         // Байт 0: сигнатура.
constexpr size_t VERSION_OFFSET = 1;       // Байт 1: версия протокола.
constexpr size_t OPERATION_OFFSET = 2;     // Байт 2: команда или ответ Status.
constexpr size_t TYPE_OFFSET = 3;          // Байт 3: тип головоломки.
constexpr size_t ROUND_OFFSET = 4;         // Байты 4–11: ID раунда.
constexpr size_t SEED_OFFSET = 12;         // Байты 12–13: сид.
constexpr size_t DIFFICULTY_OFFSET = 14;   // Байт 14: сложность.
constexpr size_t STATE_OFFSET = 15;        // Байт 15: состояние модуля.
constexpr size_t SMALL_ERRORS_OFFSET = 16; // Байты 16–17: маленькие ошибки.
constexpr size_t BIG_ERRORS_OFFSET = 18;   // Байты 18–19: большие ошибки.
constexpr size_t CRC_OFFSET = 20;          // Байты 20–21: контрольная сумма.

// Проверяет смысл полей сообщения; целостность байтов проверяется отдельно.
bool validFields(const Frame &frame)
{
    // Ссылка даёт короткое имя для frame.status без копирования данных.
    const Status &status = frame.status;
    // Преобразуем enum в число и проверяем, что состояние входит в диапазон 0–5.
    const bool knownState =
        static_cast<uint8_t>(status.state) <= static_cast<uint8_t>(State::Stopped);

    // Общие ограничения для всех команд и ответов.
    if (status.type == PuzzleType::Unknown ||
        status.round.seed > 9999 ||
        status.round.difficulty > 2 ||
        !knownState) {
        return false;
    }

    // Дополнительные требования зависят от назначения сообщения.
    switch (frame.operation) {
        case Operation::Generate:
            // Для запуска нужны допустимые параметры и ненулевой ID раунда.
            return validRound(status.round);

        case Operation::Stop:
            // Останавливать нужно конкретный раунд.
            return status.round.id != 0;

        case Operation::Reset:
            // Сброс не требует ID; общие ограничения уже проверены выше.
            return true;

        case Operation::Status:
            // До первого раунда ведомая отвечает Waiting с номером 0.
            return status.state == State::Waiting || status.round.id != 0;

        default:
            // Неизвестную операцию не принимаем.
            return false;
    }
}

// Собирает число из двух байтов: сначала младший, затем старший (little endian).
// Например, байты 0x34 и 0x12 дают число 0x1234.
uint16_t read16(const uint8_t *data)
{
    // << 8 перемещает старший байт на своё место; | объединяет биты.
    return uint16_t(data[0]) | (uint16_t(data[1]) << 8);
}

// Разделяет число на два байта в том же порядке, что ожидает read16().
void write16(uint8_t *data, uint16_t value)
{
    data[0] = uint8_t(value);      // Преобразование в uint8_t оставляет младшие 8 бит.
    data[1] = uint8_t(value >> 8); // Сдвиг вправо выделяет старшие 8 бит.
}

} // namespace

// Допустимые параметры запуска раунда.
bool validRound(const RoundConfig &round)
{
    return round.id != 0 && round.seed <= 9999 && round.difficulty <= 2;
}

// Одного ID недостаточно: параметры раунда тоже должны совпадать.
bool sameRound(const RoundConfig &first, const RoundConfig &second)
{
    return first.id == second.id &&
           first.seed == second.seed &&
           first.difficulty == second.difficulty;
}

// Вычисляет контрольную сумму массива. Получатель повторяет расчёт и сравнивает
// результат с переданной суммой, чтобы обнаружить повреждение сообщения.
uint16_t crc16(const uint8_t *data, size_t size)
{
    uint16_t crc = 0xFFFF; // Начальное значение алгоритма CRC-16.

    while (size--) {
        // XOR добавляет очередной байт; указатель сдвигается на следующий.
        crc ^= *data++;

        // Обрабатываем 8 бит байта. Если младший бит равен 1, после сдвига
        // применяем XOR с полиномом 0xA001, иначе только сдвигаем.
        for (uint8_t bit = 0; bit < 8; ++bit) {
            crc = uint16_t((crc >> 1) ^ ((crc & 1) ? 0xA001 : 0));
        }
    }

    return crc;
}

// Превращает Frame в пакет для отправки. Сам обмен по I²C здесь не выполняется.
bool encode(const Frame &frame, uint8_t *out, size_t size)
{
    // До записи проверяем указатель, размер массива и допустимость полей.
    if (!out || size != FRAME_SIZE || !validFields(frame)) {
        return false;
    }

    const Status &status = frame.status;

    // Заголовок: сигнатура, версия, назначение и тип головоломки.
    // static_cast<uint8_t> превращает именованное значение enum в его числовой код.
    out[MAGIC_OFFSET] = FRAME_MAGIC;
    out[VERSION_OFFSET] = PROTOCOL_VERSION;
    out[OPERATION_OFFSET] = static_cast<uint8_t>(frame.operation);
    out[TYPE_OFFSET] = static_cast<uint8_t>(status.type);

    // Параметры раунда. Все многобайтовые числа передаются little endian.
    for (uint8_t byte = 0; byte < 8; ++byte) {
        // По очереди выделяем каждый из 8 байтов 64-битного ID.
        out[ROUND_OFFSET + byte] = uint8_t(status.round.id >> (8 * byte));
    }

    // out + SEED_OFFSET — указатель на начало поля сида в общем массиве.
    write16(out + SEED_OFFSET, status.round.seed);
    out[DIFFICULTY_OFFSET] = status.round.difficulty;

    // Состояние и накопительные счётчики ошибок.
    out[STATE_OFFSET] = static_cast<uint8_t>(status.state);
    write16(out + SMALL_ERRORS_OFFSET, status.smallErrors);
    write16(out + BIG_ERRORS_OFFSET, status.bigErrors);

    // Считаем CRC по первым 20 байтам и записываем в последние два.
    // Сама контрольная сумма в свой расчёт не входит.
    write16(out + CRC_OFFSET, crc16(out, CRC_OFFSET));
    return true;
}

// Разбирает уже полученный пакет. out — объект вызывающего кода для результата.
DecodeResult decode(const uint8_t *data, size_t size, Frame &out)
{
    // Сначала проверяем размер, чтобы дальше безопасно обращаться к полям пакета.
    if (!data || size != FRAME_SIZE) {
        return DecodeResult::InvalidSize;
    }

    // Сигнатура должна соответствовать нашему формату.
    if (data[MAGIC_OFFSET] != FRAME_MAGIC) {
        return DecodeResult::InvalidHeader;
    }

    // Сначала проверяем целостность: повреждённый байт версии не должен
    // выглядеть как корректное сообщение от несовместимой прошивки.
    if (read16(data + CRC_OFFSET) != crc16(data, CRC_OFFSET)) {
        return DecodeResult::InvalidCrc;
    }

    // При другой версии расположение или смысл полей могут отличаться.
    if (data[VERSION_OFFSET] != PROTOCOL_VERSION) {
        return DecodeResult::IncompatibleVersion;
    }

    // Собираем временный объект: при ошибке выходной out останется прежним.
    Frame frame;
    // Преобразование числа в enum ещё не проверяет его допустимость.
    // Все значения проверит validFields() после чтения полей.
    frame.operation = static_cast<Operation>(data[OPERATION_OFFSET]);
    frame.status.type = static_cast<PuzzleType>(data[TYPE_OFFSET]);

    for (uint8_t byte = 0; byte < 8; ++byte) {
        // Возвращаем каждый байт ID на своё место и объединяем через |=.
        // Сначала расширяем число до 64 бит, чтобы не потерять старшие байты.
        frame.status.round.id |= uint64_t(data[ROUND_OFFSET + byte]) << (8 * byte);
    }

    // Читаем остальные поля с тех же позиций, куда их записал encode().
    frame.status.round.seed = read16(data + SEED_OFFSET);
    frame.status.round.difficulty = data[DIFFICULTY_OFFSET];
    frame.status.state = static_cast<State>(data[STATE_OFFSET]);
    frame.status.smallErrors = read16(data + SMALL_ERRORS_OFFSET);
    frame.status.bigErrors = read16(data + BIG_ERRORS_OFFSET);

    // Корректная CRC не гарантирует допустимые значения полей.
    if (!validFields(frame)) {
        return DecodeResult::InvalidFields;
    }

    // Выходной объект меняется только после всех проверок.
    out = frame;
    return DecodeResult::Ok;
}

} // namespace PuzzleBus
