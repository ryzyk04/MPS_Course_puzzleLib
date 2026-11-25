#include "PuzzleBus/EspIdf.h"

#include <string.h>

namespace PuzzleBus {

// Сохраняем настройки; отдельные устройства зарегистрируем при первом обмене.
EspIdfTransport::EspIdfTransport(i2c_master_bus_handle_t bus, uint32_t speedHz,
                               int timeoutMs)
    : bus_(bus), speedHz_(speedHz), timeoutMs_(timeoutMs)
{
}

// Шина должна ещё существовать, пока освобождаются связанные с ней устройства.
EspIdfTransport::~EspIdfTransport()
{
    end();
}

// Кэш handle позволяет не создавать объект драйвера при каждом опросе.
i2c_master_dev_handle_t EspIdfTransport::device(uint8_t address)
{
    if (!bus_ || address < 0x08 || address > 0x77 ||
        speedHz_ == 0 || speedHz_ > 400000 || timeoutMs_ <= 0) {
        return nullptr;
    }

    // Одновременно ищем существующее устройство и свободное место для нового.
    Device *freeSlot = nullptr;
    for (Device &entry : devices_) {
        if (entry.handle && entry.address == address) {
            return entry.handle;
        }
        if (!entry.handle && !freeSlot) {
            freeSlot = &entry;
        }
    }

    if (!freeSlot) {
        return nullptr;
    }

    // Эти настройки относятся к одному адресу на уже созданной общей шине.
    i2c_device_config_t config = {};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = address;
    config.scl_speed_hz = speedHz_;

    i2c_master_dev_handle_t handle = nullptr;
    if (i2c_master_bus_add_device(bus_, &config, &handle) != ESP_OK) {
        return nullptr;
    }

    freeSlot->address = address;
    freeSlot->handle = handle;
    return handle;
}

// Синхронная запись: ждём результат не дольше timeoutMs_. Проверка Frame — в ядре.
bool EspIdfTransport::write(uint8_t address, const uint8_t *data, size_t size)
{
    if (!data || size != FRAME_SIZE) {
        return false;
    }

    i2c_master_dev_handle_t handle = device(address);
    return handle &&
           i2c_master_transmit(handle, data, size, timeoutMs_) == ESP_OK;
}

// Читаем ровно один пакет; при любой ошибке буфер вызывающего кода не меняем.
size_t EspIdfTransport::read(uint8_t address, uint8_t *data, size_t capacity)
{
    if (!data || capacity < FRAME_SIZE) {
        return 0;
    }

    i2c_master_dev_handle_t handle = device(address);
    if (!handle) {
        return 0;
    }

    // Не публикуем частично заполненный буфер при ошибке SDK.
    uint8_t packet[FRAME_SIZE];
    if (i2c_master_receive(handle, packet, sizeof(packet), timeoutMs_) != ESP_OK) {
        return 0;
    }

    memcpy(data, packet, sizeof(packet));
    return sizeof(packet);
}

// Пытаемся освободить все устройства, даже если освобождение одного не удалось.
bool EspIdfTransport::end()
{
    bool released = true;

    for (Device &entry : devices_) {
        if (!entry.handle) {
            continue;
        }

        if (i2c_master_bus_rm_device(entry.handle) == ESP_OK) {
            entry = Device();
        } else {
            // Не теряем handle: повторный end() сможет снова попытаться его удалить.
            released = false;
        }
    }

    return released;
}

} // namespace PuzzleBus
