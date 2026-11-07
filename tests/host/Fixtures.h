#pragma once

#include "Test.h"
#include <PuzzleBus.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <vector>

using namespace PuzzleBus;
using Packet = std::array<uint8_t, FRAME_SIZE>;

inline RoundConfig roundConfig(uint64_t id = 1, uint16_t seed = 1234, uint8_t difficulty = 1)
{
    RoundConfig round;
    round.id = id;
    round.seed = seed;
    round.difficulty = difficulty;
    return round;
}

inline Frame commandFrame(Operation operation, const RoundConfig &round = roundConfig())
{
    Frame frame;
    frame.operation = operation;
    frame.status.type = PuzzleType::Simon;
    frame.status.round = round;
    return frame;
}

inline Status playingStatus(uint64_t id = 1)
{
    Status status;
    status.type = PuzzleType::Simon;
    status.round = roundConfig(id);
    status.state = State::Playing;
    return status;
}

inline Packet packetFor(const Frame &frame)
{
    Packet packet{};
    CHECK(encode(frame, packet.data(), packet.size()));
    return packet;
}

inline Packet statusPacket(const Status &status)
{
    Frame frame;
    frame.status = status;
    return packetFor(frame);
}

// После намеренного изменения поля пересчитываем CRC, чтобы тест достиг
// проверки содержимого, а не останавливался на повреждении контрольной суммы.
inline void repairCrc(Packet &packet)
{
    const uint16_t crc = crc16(packet.data(), FRAME_SIZE - 2);
    packet[20] = uint8_t(crc);
    packet[21] = uint8_t(crc >> 8);
}

inline bool equalStatus(const Status &first, const Status &second)
{
    return first.type == second.type &&
           sameRound(first.round, second.round) &&
           first.state == second.state &&
           first.smallErrors == second.smallErrors &&
           first.bigErrors == second.bigErrors;
}

inline void beginPlaying(PuzzleNode &node, const RoundConfig &round = roundConfig())
{
    CHECK(node.receive(commandFrame(Operation::Generate, round)));
    Command command;
    CHECK(node.takeCommand(command));
    CHECK(command.operation == Operation::Generate);
    CHECK(sameRound(command.round, round));
    CHECK(node.ready());
}

struct EventLog {
    std::vector<Event> events;

    static void receive(const Event &event, void *context)
    {
        static_cast<EventLog *>(context)->events.push_back(event);
    }

    size_t count(EventKind kind) const
    {
        return size_t(std::count_if(events.begin(), events.end(),
            [kind](const Event &event) { return event.kind == kind; }));
    }

    uint32_t errors(EventKind kind) const
    {
        uint32_t total = 0;
        for (const Event &event : events) {
            if (event.kind == kind) {
                total += event.count;
            }
        }
        return total;
    }

    void clear() { events.clear(); }
};

// Управляемый снимок для точного воспроизведения ошибок и граничных значений.
struct ScriptedTransport : Transport {
    std::map<uint8_t, std::vector<uint8_t>> replies;
    std::vector<uint8_t> reads;
    std::vector<std::pair<uint8_t, Packet>> writes;
    bool writeResult = true;

    void reply(uint8_t address, const Status &status)
    {
        const Packet packet = statusPacket(status);
        replies[address] = {packet.begin(), packet.end()};
    }

    bool write(uint8_t address, const uint8_t *data, size_t size) override
    {
        CHECK(size == FRAME_SIZE);
        Packet packet{};
        std::copy(data, data + size, packet.begin());
        writes.push_back({address, packet});
        return writeResult;
    }

    size_t read(uint8_t address, uint8_t *data, size_t capacity) override
    {
        reads.push_back(address);
        const auto found = replies.find(address);
        if (found == replies.end()) {
            return 0;
        }

        const auto &reply = found->second;
        std::copy_n(reply.begin(), std::min(capacity, reply.size()), data);
        return reply.size();
    }
};

inline MasterConfig fastConfig(uint8_t failures = 3)
{
    MasterConfig config;
    config.pollIntervalMs = 0;
    config.failuresBeforeOffline = failures;
    return config;
}

struct MasterFixture {
    ScriptedTransport transport;
    EventLog log;
    PuzzleMaster master;
    static constexpr uint8_t address = 0x11;

    MasterFixture() : master(transport, fastConfig())
    {
        CHECK(master.addModule(address));
        master.setEventHandler(EventLog::receive, &log);
        Status initial;
        initial.type = PuzzleType::Simon;
        transport.reply(address, initial);
        master.update(0);
        log.clear();
    }

    void observe(const Status &status)
    {
        transport.reply(address, status);
        master.update(0);
    }

    void track(uint64_t id = 1)
    {
        CHECK(master.start(address, roundConfig(id)));
        observe(playingStatus(id));
        CHECK(!master.commandPending(address));
        log.clear();
    }
};

// Настоящие PuzzleMaster и PuzzleNode обмениваются настоящими пакетами.
// Флаги управляют доставкой и задержкой снимка без вмешательства в private-поля.
struct NodeTransport : Transport {
    PuzzleNode node{PuzzleType::Simon};
    Status published = node.status();
    bool connected = true;
    bool loseWrite = false;
    bool loseRead = false;
    bool refreshOnRead = true;
    bool autoProcess = true;
    bool autoReady = true;
    size_t writes = 0;
    size_t generated = 0;

    void process()
    {
        Command command;
        if (node.takeCommand(command)) {
            if (command.operation == Operation::Generate) {
                ++generated;
                if (autoReady) {
                    CHECK(node.ready());
                }
            }
        }
    }

    bool write(uint8_t, const uint8_t *data, size_t size) override
    {
        ++writes;
        if (!connected || loseWrite) {
            return false;
        }

        Frame frame;
        CHECK(decode(data, size, frame) == DecodeResult::Ok);
        node.receive(frame);
        if (autoProcess) {
            process();
        }
        return true;
    }

    size_t read(uint8_t, uint8_t *data, size_t capacity) override
    {
        if (!connected || loseRead) {
            return 0;
        }

        if (refreshOnRead) {
            published = node.status();
        }
        const Packet packet = statusPacket(published);
        CHECK(capacity >= packet.size());
        std::copy(packet.begin(), packet.end(), data);
        return packet.size();
    }
};
