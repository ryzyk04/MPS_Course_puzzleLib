#pragma once // Не подключать этот заголовок повторно.

#include <stddef.h>
#include <stdint.h> 

namespace PuzzleBus {

constexpr uint8_t PROTOCOL_VERSION = 1; // Версия формата; другая версия отклоняется.
constexpr size_t FRAME_SIZE = 22;       // Размер команды или ответа в байтах.
constexpr size_t MAX_MODULES = 8;       // Максимум модулей, учитываемых мастером.

// Тип головоломки. Несколько плат могут иметь один тип, но разные адреса I²C.
enum class PuzzleType : uint8_t {
    Unknown = 0,   // Тип не задан; в передаваемом пакете недопустим.
    Wires = 1,     // Провода.
    Simon = 2,     // Саймон.
    Labyrinth = 3, // Лабиринт.
    Virtual = 127  // Условный код виртуального модуля, не его адрес или номер.
};

// Назначение сообщения. Числовые коды передаются между платами.
enum class Operation : uint8_t {
    Generate = 1, // Создать и запустить раунд с переданными параметрами.
    Stop = 2,     // Остановить указанный раунд.
    Reset = 3,    // Очистить раунд и вернуться к ожиданию.
    Status = 128  // Ответ модуля с его текущим состоянием.
};

// Текущее состояние модуля, которое мастер получает в ответе.
enum class State : uint8_t {
    Waiting = 0,   // Ожидает команду запуска.
    Preparing = 1, // Команда принята, модуль готовится к игре.
    Playing = 2,   // Игра идёт.
    Solved = 3,    // Головоломка решена.
    Failed = 4,    // Головоломка проиграна.
    Stopped = 5    // Раунд остановлен командой мастера.
};

// Результат decode(); по шине не передаётся. Числа назначаются с 0 по порядку.
enum class DecodeResult : uint8_t {
    Ok,                  // Сообщение успешно разобрано.
    InvalidSize,         // Получено не FRAME_SIZE байт.
    InvalidHeader,       // Неправильная сигнатура пакета.
    InvalidCrc,          // Проверка целостности не прошла.
    IncompatibleVersion, // Версия протокола не поддерживается.
    InvalidFields        // Значения полей недопустимы.
};

// Параметры раунда, передаваемые мастером модулю.
struct RoundConfig {
    uint64_t id = 0;        // Номер раунда: ненулевой, возрастает между сбросами.
    uint16_t seed = 0;      // Сид для создания задания: 0–9999.
    uint8_t difficulty = 0; // Сложность: 0 — легко, 1 — средне, 2 — сложно.
};

// Снимок состояния модуля для ответа мастеру.
struct Status {
    PuzzleType type = PuzzleType::Unknown; // Какая головоломка установлена.
    RoundConfig round;                    // Какой раунд выполняется.
    State state = State::Waiting;         // На каком этапе находится модуль.
    uint16_t smallErrors = 0;             // Маленькие ошибки за этот раунд.
    uint16_t bigErrors = 0;               // Большие ошибки за этот раунд.
};

// Сообщение для передачи. В байты превращается через encode(), не прямым копированием.
struct Frame {
    Operation operation = Operation::Status; // Назначение сообщения.
    Status status;                          // Данные; команда использует нужные ей поля.
};

// Принятая команда, которую игровой код забирает у PuzzleNode для выполнения.
struct Command {
    Operation operation = Operation::Reset; // Что выполнить.
    RoundConfig round;                      // Параметры раунда для команды.
};

// Проверяет параметры: ID не равен 0, сид 0–9999, сложность 0–2.
bool validRound(const RoundConfig &round);

// Возвращает true, если совпадают ID, сид и сложность двух раундов.
bool sameRound(const RoundConfig &first, const RoundConfig &second);

// Считает контрольную сумму size байт из data для обнаружения повреждений пакета.
// CRC-16: начальное значение 0xFFFF, отражённый полином 0xA001.
uint16_t crc16(const uint8_t *data, size_t size);

// Записывает сообщение frame в массив out размером ровно FRAME_SIZE байт.
// Возвращает false при ошибке; в этом случае out не изменяется.
bool encode(const Frame &frame, uint8_t *out, size_t size);

// Проверяет size байт из data и записывает разобранное сообщение в frame.
// Возвращает Ok или причину ошибки; при ошибке frame не изменяется.
DecodeResult decode(const uint8_t *data, size_t size, Frame &frame);

} // namespace PuzzleBus
