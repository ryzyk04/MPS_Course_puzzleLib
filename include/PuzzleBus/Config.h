#pragma once

#include <stdint.h>

namespace PuzzleBus {

// Значения по умолчанию для настройки связи.
// Конфигурация мастера и параметры транспорта позволяют менять их при запуске.
namespace Defaults {

// Минимальный интервал между началами полных обходов всех модулей.
constexpr uint32_t POLL_INTERVAL_MS = 50;

// Число неудачных чтений подряд до события Offline.
constexpr uint8_t FAILURES_BEFORE_OFFLINE = 3;

// Частота и конечный таймаут синхронной операции ESP-IDF.
constexpr uint32_t I2C_SPEED_HZ = 100000;
constexpr int I2C_TIMEOUT_MS = 10;

} // namespace Defaults

// Настройки конкретного мастера; можно передать при создании или через configure().
struct MasterConfig {
    uint32_t pollIntervalMs = Defaults::POLL_INTERVAL_MS; // Период начала обходов, мс.
    uint8_t failuresBeforeOffline = Defaults::FAILURES_BEFORE_OFFLINE; // Порог потери связи.
};

} // namespace PuzzleBus
