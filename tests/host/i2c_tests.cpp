#include "Fixtures.h"
#include <PuzzleBus/I2c.h>
#include <util/atomic.h>

namespace {

std::vector<uint8_t> bytes(const Packet &packet)
{
    return {packet.begin(), packet.end()};
}

Status readStatus(TwoWire &wire)
{
    const auto response = wire.request();
    Frame frame;
    CHECK(decode(response.data(), response.size(), frame) == DecodeResult::Ok);
    CHECK(frame.operation == Operation::Status);
    return frame.status;
}

} // namespace

void registerI2cTests()
{
    addTest("I2cTransport/write argument boundaries do not start a transaction", [] {
        TwoWire wire;
        I2cTransport transport(wire);
        const Packet packet = statusPacket(playingStatus());

        CHECK(!transport.write(0x11, nullptr, FRAME_SIZE));
        for (size_t size : {size_t(0), FRAME_SIZE - 1, FRAME_SIZE + 1, SIZE_MAX}) {
            CHECK(!transport.write(0x11, packet.data(), size));
        }

        CHECK(wire.transmissionCalls == 0);
        CHECK(wire.outgoing.empty());
    });

    addTest("I2cTransport/write reports partial buffer and every bus result", [] {
        const Packet packet = statusPacket(playingStatus());
        for (size_t accepted : {size_t(0), FRAME_SIZE - 1, FRAME_SIZE}) {
            for (uint8_t result : {uint8_t(0), uint8_t(1), uint8_t(2),
                                    uint8_t(3), uint8_t(4), uint8_t(5)}) {
                TwoWire wire;
                wire.writeLimit = accepted;
                wire.transmissionResult = result;
                I2cTransport transport(wire);
                CHECK(transport.write(0x77, packet.data(), packet.size()) ==
                      (accepted == FRAME_SIZE && result == 0));
                CHECK(wire.targetAddress == 0x77);
                CHECK(wire.transmissionCalls == 1);
                CHECK(wire.outgoing.size() == accepted);
            }
        }
    });

    addTest("I2cTransport/read rejects null and undersized buffers", [] {
        TwoWire wire;
        I2cTransport transport(wire);
        Packet buffer;
        buffer.fill(0xA5);
        CHECK(transport.read(0x11, nullptr, FRAME_SIZE) == 0);
        for (size_t size : {size_t(0), FRAME_SIZE - 1}) {
            CHECK(transport.read(0x11, buffer.data(), size) == 0);
        }
        CHECK(wire.requestCalls == 0);
        CHECK(std::all_of(buffer.begin(), buffer.end(), [](uint8_t n) { return n == 0xA5; }));
    });

    addTest("I2cTransport/read exact short absent and overlong responses", [] {
        for (size_t length : {size_t(0), FRAME_SIZE - 1, FRAME_SIZE, FRAME_SIZE + 1}) {
            TwoWire wire;
            I2cTransport transport(wire);
            wire.response.assign(length, 0x42);
            std::array<uint8_t, FRAME_SIZE + 2> buffer;
            buffer.fill(0xA5);

            CHECK(transport.read(0x08, buffer.data() + 1, FRAME_SIZE) ==
                  (length == FRAME_SIZE ? FRAME_SIZE : 0));
            CHECK(wire.requestedAddress == 0x08);
            CHECK(wire.requestedSize == FRAME_SIZE);
            CHECK(wire.incoming.empty());
            CHECK(buffer.front() == 0xA5);
            CHECK(buffer.back() == 0xA5);
        }
    });

    addTest("I2cTransport/read rejects inconsistent advertised short length", [] {
        TwoWire wire;
        I2cTransport transport(wire);
        wire.response.assign(FRAME_SIZE - 1, 0x42);
        wire.reportedReadSize = FRAME_SIZE;
        Packet buffer{};
        CHECK(transport.read(0x11, buffer.data(), buffer.size()) == 0);

        wire.response.assign(FRAME_SIZE, 0x42);
        wire.reportedReadSize = FRAME_SIZE - 1;
        CHECK(transport.read(0x11, buffer.data(), buffer.size()) == 0);
    });

    addTest("I2cTransport/read returning minus one is rejected", [] {
        TwoWire wire;
        I2cTransport transport(wire);
        wire.response.assign(FRAME_SIZE, 0x42);
        wire.failNextRead = true;
        Packet buffer{};
        CHECK(transport.read(0x11, buffer.data(), buffer.size()) == 0);
        CHECK(wire.incoming.empty());
    });

    addTest("I2cNode/negative read is dropped and does not occupy the mailbox", [] {
        TwoWire wire;
        PuzzleNode puzzle(PuzzleType::Simon);
        I2cNode bus(puzzle, wire);
        CHECK(bus.begin(0x11));
        const Packet valid = packetFor(commandFrame(Operation::Generate));
        wire.failNextRead = true;
        wire.inject(bytes(valid), int(FRAME_SIZE));
        CHECK(bus.droppedPackets() == 1);

        wire.inject(bytes(valid), int(FRAME_SIZE));
        bus.update();
        CHECK(puzzle.status().state == State::Preparing);
        CHECK(bus.rejectedPackets() == 0);
    });

    addTest("I2cTransport/REGRESSION extra actual byte must not become a valid packet", [] {
        TwoWire wire;
        I2cTransport transport(wire);
        wire.response.assign(FRAME_SIZE + 1, 0x42);
        wire.reportedReadSize = FRAME_SIZE;
        Packet buffer{};
        CHECK(transport.read(0x11, buffer.data(), buffer.size()) == 0);
    });

    addTest("I2cNode/all address boundaries and immediate initial reply", [] {
        for (unsigned address : {0u, 7u, 8u, 0x77u, 0x78u, 255u}) {
            TwoWire wire;
            PuzzleNode puzzle(PuzzleType::Simon);
            I2cNode bus(puzzle, wire);
            const bool valid = address >= 8 && address <= 0x77;
            CHECK(bus.begin(uint8_t(address)) == valid);
            CHECK(wire.beginCalls == size_t(valid));
            if (valid) {
                CHECK(wire.ownAddress == address);
                const Status reply = readStatus(wire);
                CHECK(reply.type == PuzzleType::Simon);
                CHECK(reply.state == State::Waiting);
                CHECK(reply.round.id == 0);
                CHECK(!bus.begin(uint8_t(address)));
            }
        }
    });

    addTest("I2cNode/unknown type and singleton ownership lifecycle", [] {
        TwoWire firstWire;
        TwoWire secondWire;
        PuzzleNode unknown(PuzzleType::Unknown);
        I2cNode invalid(unknown, firstWire);
        CHECK(!invalid.begin(0x11));

        PuzzleNode firstPuzzle(PuzzleType::Simon);
        PuzzleNode secondPuzzle(PuzzleType::Labyrinth);
        I2cNode first(firstPuzzle, firstWire);
        I2cNode second(secondPuzzle, secondWire);
        first.update();
        CHECK(firstWire.beginCalls == 0);
        CHECK(first.begin(0x11));
        CHECK(!second.begin(0x12));

        first.end();
        first.end();
        CHECK(firstWire.endCalls == 1);
        CHECK(firstWire.receiveCallback == nullptr);
        CHECK(firstWire.requestCallback == nullptr);
        CHECK(second.begin(0x12));
    });

    addTest("I2cNode/destructor releases callbacks and singleton", [] {
        TwoWire wire;
        PuzzleNode puzzle(PuzzleType::Simon);
        {
            I2cNode bus(puzzle, wire);
            CHECK(bus.begin(0x11));
        }
        CHECK(wire.endCalls == 1);
        CHECK(wire.receiveCallback == nullptr);
        CHECK(wire.requestCallback == nullptr);
        I2cNode replacement(puzzle, wire);
        CHECK(replacement.begin(0x11));
    });

    addTest("I2cNode/ISR only copies command main loop performs decoding", [] {
        TwoWire wire;
        PuzzleNode puzzle(PuzzleType::Simon);
        I2cNode bus(puzzle, wire);
        CHECK(bus.begin(0x11));
        const Packet packet = packetFor(commandFrame(Operation::Generate));
        wire.inject(bytes(packet), int(packet.size()));
        CHECK(puzzle.status().state == State::Waiting);
        CHECK(readStatus(wire).state == State::Waiting);

        bus.update();
        CHECK(puzzle.status().state == State::Preparing);
        CHECK(readStatus(wire).state == State::Preparing);

        Command command;
        CHECK(puzzle.takeCommand(command));
        CHECK(puzzle.ready());
        CHECK(readStatus(wire).state == State::Preparing);
        bus.update();
        CHECK(readStatus(wire).state == State::Playing);

        CHECK(puzzle.smallError());
        CHECK(puzzle.bigError());
        CHECK(puzzle.finish(false));
        bus.update();
        const Status published = readStatus(wire);
        CHECK(published.smallErrors == 1);
        CHECK(published.bigErrors == 1);
        CHECK(published.state == State::Failed);
        CHECK(bus.rejectedPackets() == 0);
        CHECK(bus.droppedPackets() == 0);
    });

    addTest("I2cNode/mailbox overflow preserves the first packet", [] {
        TwoWire wire;
        PuzzleNode puzzle(PuzzleType::Simon);
        I2cNode bus(puzzle, wire);
        CHECK(bus.begin(0x11));
        const Packet first = packetFor(commandFrame(Operation::Generate, roundConfig(1)));
        const Packet second = packetFor(commandFrame(Operation::Generate, roundConfig(2)));

        wire.inject(bytes(first), int(FRAME_SIZE));
        wire.inject(bytes(second), int(FRAME_SIZE));
        CHECK(bus.droppedPackets() == 1);
        bus.update();
        Command command;
        CHECK(puzzle.takeCommand(command));
        CHECK(command.round.id == 1);
        CHECK(puzzle.ready());

        wire.inject(bytes(second), int(FRAME_SIZE));
        bus.update();
        CHECK(puzzle.takeCommand(command));
        CHECK(command.round.id == 2);
    });

    addTest("I2cNode/truncated oversized and inconsistent lengths are dropped", [] {
        for (size_t actual : {size_t(0), FRAME_SIZE - 1, FRAME_SIZE, FRAME_SIZE + 1}) {
            for (int reported : {-1, 0, int(FRAME_SIZE - 1),
                                  int(FRAME_SIZE), int(FRAME_SIZE + 1)}) {
                if (actual == FRAME_SIZE && reported == int(FRAME_SIZE)) {
                    continue;
                }
                TwoWire wire;
                PuzzleNode puzzle(PuzzleType::Simon);
                I2cNode bus(puzzle, wire);
                CHECK(bus.begin(0x11));
                wire.inject(std::vector<uint8_t>(actual, 0), reported);
                CHECK(bus.droppedPackets() == 1);
                CHECK(wire.incoming.empty());
                bus.update();
                CHECK(bus.rejectedPackets() == 0);
                CHECK(puzzle.status().state == State::Waiting);
            }
        }
    });

    addTest("I2cNode/malformed and wrong puzzle commands are rejected after update", [] {
        TwoWire wire;
        PuzzleNode puzzle(PuzzleType::Simon);
        I2cNode bus(puzzle, wire);
        CHECK(bus.begin(0x11));

        Packet invalid = packetFor(commandFrame(Operation::Generate));
        invalid[20] ^= 1;
        wire.inject(bytes(invalid), int(FRAME_SIZE));
        bus.update();
        CHECK(bus.rejectedPackets() == 1);

        Frame wrongType = commandFrame(Operation::Generate);
        wrongType.status.type = PuzzleType::Wires;
        wire.inject(bytes(packetFor(wrongType)), int(FRAME_SIZE));
        bus.update();
        CHECK(bus.rejectedPackets() == 2);
        CHECK(puzzle.status().state == State::Waiting);

        const Packet good = packetFor(commandFrame(Operation::Generate));
        wire.inject(bytes(good), int(FRAME_SIZE));
        bus.update();
        const Packet conflicting = packetFor(commandFrame(Operation::Generate, roundConfig(2)));
        wire.inject(bytes(conflicting), int(FRAME_SIZE));
        bus.update();
        CHECK(bus.rejectedPackets() == 3);
        CHECK(bus.droppedPackets() == 0);
    });

    addTest("I2cNode/atomic blocks restore both initial interrupt states", [] {
        TwoWire wire;
        PuzzleNode puzzle(PuzzleType::Simon);
        I2cNode bus(puzzle, wire);
        const size_t before = hostAtomicEntries;
        CHECK(bus.begin(0x11));

        for (bool enabled : {false, true}) {
            hostInterruptsEnabled = enabled;
            bus.update();
            CHECK(hostInterruptsEnabled == enabled);
            CHECK(bus.droppedPackets() == 0);
            CHECK(hostInterruptsEnabled == enabled);
            readStatus(wire);
            CHECK(hostInterruptsEnabled == enabled);
        }

        hostInterruptsEnabled = true;
        CHECK(hostAtomicEntries > before);
    });

    addTest("I2cNode/saved callbacks after end safely ignore absent instance", [] {
        TwoWire wire;
        PuzzleNode puzzle(PuzzleType::Simon);
        I2cNode bus(puzzle, wire);
        CHECK(bus.begin(0x11));
        const auto receive = wire.receiveCallback;
        const auto request = wire.requestCallback;
        bus.end();
        receive(22);
        request();
        CHECK(wire.outgoing.empty());
        bus.update();
        CHECK(bus.droppedPackets() == 0);
    });

    addTest("I2cNode/diagnostic counters saturate at 65535", [] {
        TwoWire wire;
        PuzzleNode puzzle(PuzzleType::Simon);
        I2cNode bus(puzzle, wire);
        CHECK(bus.begin(0x11));

        Packet malformed{};
        for (uint32_t count = 0; count < 65537; ++count) {
            wire.inject({}, 0);
        }
        CHECK(bus.droppedPackets() == UINT16_MAX);

        for (uint32_t count = 0; count < 65537; ++count) {
            wire.inject(bytes(malformed), int(FRAME_SIZE));
            bus.update();
        }
        CHECK(bus.rejectedPackets() == UINT16_MAX);
        CHECK(bus.droppedPackets() == UINT16_MAX);
    });
}
