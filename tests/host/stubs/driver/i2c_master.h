#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0;
constexpr esp_err_t ESP_FAIL = -1;
constexpr int I2C_ADDR_BIT_LEN_7 = 0;

struct HostBus {};
struct HostDevice {
    uint8_t address = 0;
};
using i2c_master_bus_handle_t = HostBus *;
using i2c_master_dev_handle_t = HostDevice *;

struct i2c_device_config_t {
    int dev_addr_length = 0;
    uint16_t device_address = 0;
    uint32_t scl_speed_hz = 0;
};

namespace HostIdf {
inline HostBus bus;
inline HostDevice devices[256];
inline esp_err_t addResult = ESP_OK;
inline esp_err_t writeResult = ESP_OK;
inline esp_err_t readResult = ESP_OK;
inline esp_err_t removeResult = ESP_OK;
inline size_t adds = 0;
inline size_t removes = 0;
inline size_t writes = 0;
inline size_t reads = 0;
inline uint32_t speed = 0;
inline int timeout = 0;
inline uint8_t address = 0;
inline size_t requestSize = 0;
inline std::vector<uint8_t> sent;
inline std::vector<uint8_t> response;

inline void reset()
{
    addResult = writeResult = readResult = removeResult = ESP_OK;
    adds = removes = writes = reads = 0;
    timeout = 0;
    requestSize = 0;
    speed = 0;
    address = 0;
    sent.clear();
    response.clear();
}
}

inline esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t,
                                          const i2c_device_config_t *config,
                                          i2c_master_dev_handle_t *handle)
{
    ++HostIdf::adds;
    HostIdf::speed = config->scl_speed_hz;
    HostIdf::address = uint8_t(config->device_address);
    if (HostIdf::addResult != ESP_OK) {
        return HostIdf::addResult;
    }
    HostDevice &device = HostIdf::devices[config->device_address];
    device.address = uint8_t(config->device_address);
    *handle = &device;
    return ESP_OK;
}

inline esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t)
{
    ++HostIdf::removes;
    return HostIdf::removeResult;
}

inline esp_err_t i2c_master_transmit(i2c_master_dev_handle_t device,
                                    const uint8_t *data, size_t size, int timeout)
{
    ++HostIdf::writes;
    HostIdf::address = device->address;
    HostIdf::timeout = timeout;
    HostIdf::sent.assign(data, data + size);
    return HostIdf::writeResult;
}

inline esp_err_t i2c_master_receive(i2c_master_dev_handle_t device, uint8_t *data,
                                   size_t size, int timeout)
{
    ++HostIdf::reads;
    HostIdf::address = device->address;
    HostIdf::timeout = timeout;
    HostIdf::requestSize = size;
    std::fill_n(data, size, 0xEE); // В том числе имитируем частичную запись при сбое.
    std::copy_n(HostIdf::response.begin(), std::min(size, HostIdf::response.size()), data);
    return HostIdf::readResult;
}
