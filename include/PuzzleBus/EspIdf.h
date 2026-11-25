#pragma once

#include "Master.h"

#include <driver/i2c_master.h>

namespace PuzzleBus {

// Синхронный I2C master ESP-IDF 5.3+. Шина создаётся приложением.
// Адаптер владеет только device handles и должен быть уничтожен ДО шины.
class EspIdfTransport : public Transport {
public:
    // bus — уже созданная шина, speedHz — частота, timeoutMs — предел ожидания операции.
    EspIdfTransport(i2c_master_bus_handle_t bus,
                    uint32_t speedHz = Defaults::I2C_SPEED_HZ,
                    int timeoutMs = Defaults::I2C_TIMEOUT_MS);
    ~EspIdfTransport(); // Освобождает регистрации устройств, саму шину не удаляет.

    // Нельзя копировать владельца одних и тех же ресурсов драйвера.
    EspIdfTransport(const EspIdfTransport &) = delete;
    EspIdfTransport &operator=(const EspIdfTransport &) = delete;

    bool write(uint8_t address, const uint8_t *data, size_t size) override; // Отправить 22 байта.
    size_t read(uint8_t address, uint8_t *data, size_t capacity) override; // Прочитать 22 байта или вернуть 0.

    // При ошибке освобождения handle сохраняется, end() можно повторить.
    bool end();

private:
    // Связь адреса с handle — объектом устройства внутри драйвера ESP-IDF.
    struct Device {
        uint8_t address = 0;
        i2c_master_dev_handle_t handle = nullptr;
    };

    i2c_master_bus_handle_t bus_;
    uint32_t speedHz_;
    int timeoutMs_;
    Device devices_[MAX_MODULES];

    // Находит готовый handle или создаёт его при первом обращении к адресу.
    i2c_master_dev_handle_t device(uint8_t address);
};

} // namespace PuzzleBus
