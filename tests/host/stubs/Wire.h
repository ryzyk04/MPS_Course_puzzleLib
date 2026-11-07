#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <vector>

// Модель разрешает задавать число доступных байтов независимо от заявленной
// длины ответа и вызывать настоящие callbacks библиотеки.
class TwoWire {
public:
    using ReceiveCallback = void (*)(int);
    using RequestCallback = void (*)();

    ReceiveCallback receiveCallback = nullptr;
    RequestCallback requestCallback = nullptr;
    std::deque<int> incoming;
    std::vector<uint8_t> outgoing;
    std::vector<uint8_t> response;

    uint8_t ownAddress = 0;
    uint8_t targetAddress = 0;
    uint8_t requestedAddress = 0;
    uint8_t requestedSize = 0;
    uint8_t transmissionResult = 0;
    size_t writeLimit = std::numeric_limits<size_t>::max();
    size_t reportedReadSize = std::numeric_limits<size_t>::max();
    bool failNextRead = false;
    size_t beginCalls = 0;
    size_t endCalls = 0;
    size_t transmissionCalls = 0;
    size_t requestCalls = 0;

    void begin(uint8_t address)
    {
        ownAddress = address;
        ++beginCalls;
    }

    void end() { ++endCalls; }
    void onReceive(ReceiveCallback callback) { receiveCallback = callback; }
    void onRequest(RequestCallback callback) { requestCallback = callback; }

    void beginTransmission(uint8_t address)
    {
        targetAddress = address;
        outgoing.clear();
    }

    size_t write(const uint8_t *data, size_t size)
    {
        const size_t accepted = std::min(size, writeLimit);
        outgoing.insert(outgoing.end(), data, data + accepted);
        return accepted;
    }

    uint8_t endTransmission()
    {
        ++transmissionCalls;
        return transmissionResult;
    }

    size_t requestFrom(uint8_t address, uint8_t size)
    {
        ++requestCalls;
        requestedAddress = address;
        requestedSize = size;
        incoming.assign(response.begin(), response.end());
        return reportedReadSize == std::numeric_limits<size_t>::max()
            ? response.size()
            : reportedReadSize;
    }

    int available() const { return int(incoming.size()); }

    int read()
    {
        if (incoming.empty()) {
            return -1;
        }
        const int value = incoming.front();
        incoming.pop_front();
        if (failNextRead) {
            failNextRead = false;
            return -1;
        }
        return value;
    }

    void inject(const std::vector<uint8_t> &packet, int reportedSize)
    {
        incoming.assign(packet.begin(), packet.end());
        if (receiveCallback) {
            receiveCallback(reportedSize);
        }
    }

    std::vector<uint8_t> request()
    {
        outgoing.clear();
        if (requestCallback) {
            requestCallback();
        }
        return outgoing;
    }
};
