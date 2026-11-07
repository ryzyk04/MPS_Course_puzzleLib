#include "Fixtures.h"
#include <PuzzleBus/AvrTwi.h>
#include <PuzzleBus/EspIdf.h>
#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/twi.h>
#include <util/atomic.h>

void TWI_vect();

namespace {

void interrupt(uint8_t state, uint8_t byte = 0)
{
    TWSR = state;
    TWDR = byte;
    TWI_vect();
}

void inject(const Packet &packet, size_t count = FRAME_SIZE, bool stop = true)
{
    interrupt(TW_SR_SLA_ACK);
    for (size_t index = 0; index < count; ++index) {
        interrupt(index < FRAME_SIZE ? TW_SR_DATA_ACK : TW_SR_DATA_NACK,
                  packet[index % FRAME_SIZE]);
    }
    if (stop) {
        interrupt(TW_SR_STOP);
    }
}

Packet request()
{
    Packet packet{};
    interrupt(TW_ST_SLA_ACK);
    packet[0] = TWDR;
    for (size_t index = 1; index < FRAME_SIZE; ++index) {
        interrupt(TW_ST_DATA_ACK);
        packet[index] = TWDR;
    }
    interrupt(TW_ST_DATA_NACK);
    return packet;
}

Status replyStatus()
{
    const Packet packet = request();
    Frame frame;
    CHECK(decode(packet.data(), packet.size(), frame) == DecodeResult::Ok);
    return frame.status;
}

} // namespace

void registerI2cTests()
{
    addTest("AvrTwi/all 256 address values and register initialization", [] {
        for (unsigned address = 0; address <= UINT8_MAX; ++address) {
            PuzzleNode puzzle(PuzzleType::Simon);
            AvrTwiNode bus(puzzle);
            const bool valid = address >= 8 && address <= 0x77;
            CHECK(bus.begin(uint8_t(address)) == valid);
            if (valid) {
                CHECK(TWAR == address << 1);
                CHECK(TWAMR == 0);
                CHECK(TWCR == (_BV(TWINT) | _BV(TWEN) | _BV(TWIE) | _BV(TWEA)));
                CHECK(replyStatus().state == State::Waiting);
                CHECK(!bus.begin(uint8_t(address)));
            }
        }
    });

    addTest("AvrTwi/singleton destructor end and invalid type", [] {
        PuzzleNode unknown(PuzzleType::Unknown);
        AvrTwiNode invalid(unknown);
        CHECK(!invalid.begin(0x11));

        PuzzleNode first(PuzzleType::Simon);
        PuzzleNode second(PuzzleType::Labyrinth);
        AvrTwiNode replacement(second);
        {
            AvrTwiNode bus(first);
            bus.update();
            CHECK(bus.begin(0x11));
            CHECK(!replacement.begin(0x12));
            bus.end();
            bus.end();
            CHECK(TWCR == 0);
            CHECK(bus.begin(0x11));
        }
        CHECK(TWCR == 0);
        CHECK(replacement.begin(0x12));
        replacement.end();
        interrupt(TW_SR_SLA_ACK);
        CHECK(TWCR == 0);
    });

    addTest("AvrTwi/ISR only copies then update decodes and publishes", [] {
        PuzzleNode puzzle(PuzzleType::Simon);
        AvrTwiNode bus(puzzle);
        CHECK(bus.begin(0x11));
        inject(packetFor(commandFrame(Operation::Generate)));
        CHECK(puzzle.status().state == State::Waiting);
        CHECK(replyStatus().state == State::Waiting);
        bus.update();
        CHECK(replyStatus().state == State::Preparing);

        Command command;
        CHECK(puzzle.takeCommand(command));
        CHECK(puzzle.ready());
        CHECK(replyStatus().state == State::Preparing);
        bus.update();
        CHECK(replyStatus().state == State::Playing);
        CHECK(puzzle.smallError());
        CHECK(puzzle.bigError());
        CHECK(puzzle.finish(false));
        bus.update();
        const Status status = replyStatus();
        CHECK(status.state == State::Failed);
        CHECK(status.smallErrors == 1);
        CHECK(status.bigErrors == 1);
        CHECK(bus.droppedPackets() == 0);
        CHECK(bus.rejectedPackets() == 0);
        CHECK(bus.busErrors() == 0);
    });

    addTest("AvrTwi/truncated empty and oversized transactions rejected", [] {
        for (size_t length : {size_t(0), FRAME_SIZE - 1, FRAME_SIZE + 1, FRAME_SIZE + 2}) {
            PuzzleNode puzzle(PuzzleType::Simon);
            AvrTwiNode bus(puzzle);
            CHECK(bus.begin(0x11));
            inject(packetFor(commandFrame(Operation::Generate)), length);
            bus.update();
            CHECK(puzzle.status().state == State::Waiting);
            CHECK(bus.droppedPackets() == 1);
            CHECK(bus.rejectedPackets() == 0);
            CHECK(TWCR & _BV(TWEA));
        }
    });

    addTest("AvrTwi/22nd byte disables ACK and 23rd invalidates entire packet", [] {
        PuzzleNode puzzle(PuzzleType::Simon);
        AvrTwiNode bus(puzzle);
        CHECK(bus.begin(0x11));
        inject(packetFor(commandFrame(Operation::Generate)), FRAME_SIZE, false);
        CHECK(!(TWCR & _BV(TWEA)));
        interrupt(TW_SR_DATA_NACK, 0x42);
        interrupt(TW_SR_STOP);
        bus.update();
        CHECK(bus.droppedPackets() == 1);
        CHECK(puzzle.status().state == State::Waiting);
    });

    addTest("AvrTwi/mailbox overflow does not overwrite first command", [] {
        PuzzleNode puzzle(PuzzleType::Simon);
        AvrTwiNode bus(puzzle);
        CHECK(bus.begin(0x11));
        inject(packetFor(commandFrame(Operation::Generate, roundConfig(1))));
        inject(packetFor(commandFrame(Operation::Generate, roundConfig(2))));
        CHECK(bus.droppedPackets() == 1);
        bus.update();
        Command command;
        CHECK(puzzle.takeCommand(command));
        CHECK(command.round.id == 1);
        CHECK(puzzle.ready());
        inject(packetFor(commandFrame(Operation::Generate, roundConfig(2))));
        bus.update();
        CHECK(puzzle.takeCommand(command));
        CHECK(command.round.id == 2);
    });

    addTest("AvrTwi/CRC and wrong type rejected in main loop", [] {
        PuzzleNode puzzle(PuzzleType::Simon);
        AvrTwiNode bus(puzzle);
        CHECK(bus.begin(0x11));
        Packet packet = packetFor(commandFrame(Operation::Generate));
        packet[20] ^= 1;
        inject(packet);
        bus.update();
        CHECK(bus.rejectedPackets() == 1);
        Frame wrong = commandFrame(Operation::Generate);
        wrong.status.type = PuzzleType::Wires;
        inject(packetFor(wrong));
        bus.update();
        CHECK(bus.rejectedPackets() == 2);
        CHECK(bus.droppedPackets() == 0);
    });

    addTest("AvrTwi/transmit snapshot stays consistent across main loop updates", [] {
        PuzzleNode puzzle(PuzzleType::Simon);
        beginPlaying(puzzle);
        AvrTwiNode bus(puzzle);
        CHECK(bus.begin(0x11));
        const Packet original = statusPacket(puzzle.status());
        Packet received{};
        interrupt(TW_ST_SLA_ACK);
        received[0] = TWDR;
        CHECK(puzzle.smallError());
        bus.update();
        for (size_t index = 1; index < FRAME_SIZE; ++index) {
            interrupt(TW_ST_DATA_ACK);
            received[index] = TWDR;
        }
        CHECK(!(TWCR & _BV(TWEA)));
        interrupt(TW_ST_LAST_DATA);
        CHECK(received == original);
        CHECK(replyStatus().smallErrors == 1);
    });

    addTest("AvrTwi/early NACK repeated start arbitration and bus error recovery", [] {
        PuzzleNode puzzle(PuzzleType::Simon);
        AvrTwiNode bus(puzzle);
        CHECK(bus.begin(0x11));

        interrupt(TW_ST_ARB_LOST_SLA_ACK);
        interrupt(TW_ST_DATA_NACK);
        CHECK(TWCR & _BV(TWEA));

        const Packet packet = packetFor(commandFrame(Operation::Generate));
        interrupt(TW_SR_ARB_LOST_SLA_ACK);
        for (uint8_t byte : packet) {
            interrupt(TW_SR_DATA_ACK, byte);
        }
        interrupt(TW_SR_STOP); // STOP или repeated START завершают приём одинаково.
        bus.update();
        CHECK(puzzle.status().state == State::Preparing);
        Command command;
        CHECK(puzzle.takeCommand(command));
        CHECK(puzzle.ready());

        interrupt(TW_SR_SLA_ACK);
        interrupt(TW_SR_DATA_ACK, 0xB7);
        interrupt(TW_BUS_ERROR);
        CHECK(bus.busErrors() == 1);
        CHECK(bus.droppedPackets() == 1);
        CHECK(TWCR & _BV(TWSTO));
        CHECK(replyStatus().state == State::Preparing);
        bus.update();
        CHECK(replyStatus().state == State::Playing);

        const uint8_t control = TWCR;
        interrupt(TW_NO_INFO);
        CHECK(TWCR == control);
        interrupt(0x38);
        CHECK(TWCR & _BV(TWEA));
        interrupt(TW_ST_DATA_ACK);
        interrupt(TW_ST_DATA_ACK); // Защита от неожиданного продолжения передачи.
    });

    addTest("AvrTwi/unexpected data and transmit overrun safely rearm", [] {
        PuzzleNode puzzle(PuzzleType::Simon);
        AvrTwiNode bus(puzzle);
        CHECK(bus.begin(0x11));
        interrupt(TW_SR_DATA_ACK, 1);
        CHECK(bus.droppedPackets() == 0);
        interrupt(TW_SR_SLA_ACK);
        for (size_t index = 0; index < FRAME_SIZE + 1; ++index) {
            interrupt(TW_SR_DATA_ACK, 0);
        }
        CHECK(bus.droppedPackets() == 1);

        interrupt(TW_ST_SLA_ACK);
        for (size_t index = 0; index < FRAME_SIZE; ++index) {
            interrupt(TW_ST_DATA_ACK);
        }
        CHECK(TWDR == 0xFF);
        CHECK(!(TWCR & _BV(TWEA)));
        interrupt(TW_ST_LAST_DATA);
        CHECK(TWCR & _BV(TWEA));
    });

    addTest("AvrTwi/atomic blocks restore both interrupt states", [] {
        PuzzleNode puzzle(PuzzleType::Simon);
        AvrTwiNode bus(puzzle);
        CHECK(bus.begin(0x11));
        for (bool enabled : {false, true}) {
            hostInterruptsEnabled = enabled;
            bus.update();
            CHECK(bus.droppedPackets() == 0);
            CHECK(bus.busErrors() == 0);
            CHECK(hostInterruptsEnabled == enabled);
        }
        hostInterruptsEnabled = true;
    });

    addTest("AvrTwi/diagnostic counters saturate without wrap and reset on begin", [] {
        PuzzleNode puzzle(PuzzleType::Simon);
        AvrTwiNode bus(puzzle);
        CHECK(bus.begin(0x11));
        const Packet invalid{};
        for (uint32_t index = 0; index < 65537; ++index) {
            inject(invalid, 0);
            inject(invalid);
            bus.update();
            interrupt(TW_BUS_ERROR);
        }
        CHECK(bus.droppedPackets() == UINT16_MAX);
        CHECK(bus.rejectedPackets() == UINT16_MAX);
        CHECK(bus.busErrors() == UINT16_MAX);
        bus.end();
        CHECK(bus.begin(0x11));
        CHECK(bus.droppedPackets() == 0);
        CHECK(bus.rejectedPackets() == 0);
        CHECK(bus.busErrors() == 0);
    });

    addTest("Config/ESP transport uses the shared speed and timeout defaults", [] {
        HostIdf::reset();
        EspIdfTransport transport(&HostIdf::bus);
        const Packet packet = statusPacket(playingStatus());
        CHECK(transport.write(0x11, packet.data(), packet.size()));
        CHECK(HostIdf::speed == Defaults::I2C_SPEED_HZ);
        CHECK(HostIdf::timeout == Defaults::I2C_TIMEOUT_MS);
    });

    addTest("EspIdf/all address values and exact argument sizes", [] {
        const Packet packet = statusPacket(playingStatus());
        for (unsigned address = 0; address <= UINT8_MAX; ++address) {
            HostIdf::reset();
            EspIdfTransport transport(&HostIdf::bus);
            const bool valid = address >= 8 && address <= 0x77;
            CHECK(transport.write(uint8_t(address), packet.data(), packet.size()) == valid);
            CHECK(HostIdf::adds == size_t(valid));
        }

        HostIdf::reset();
        EspIdfTransport transport(&HostIdf::bus);
        Packet buffer{};
        CHECK(!transport.write(0x11, nullptr, FRAME_SIZE));
        CHECK(transport.read(0x11, nullptr, FRAME_SIZE) == 0);
        for (size_t size : {size_t(0), FRAME_SIZE - 1, FRAME_SIZE + 1, SIZE_MAX}) {
            CHECK(!transport.write(0x11, packet.data(), size));
        }
        CHECK(transport.read(0x11, buffer.data(), FRAME_SIZE - 1) == 0);
        CHECK(HostIdf::adds == 0);
    });

    addTest("EspIdf/invalid bus frequency and timeout create no handles", [] {
        Packet packet{};
        for (uint32_t speed : {0u, 400001u, UINT32_MAX}) {
            HostIdf::reset();
            EspIdfTransport transport(&HostIdf::bus, speed);
            CHECK(!transport.write(0x11, packet.data(), packet.size()));
            CHECK(HostIdf::adds == 0);
        }
        for (int timeout : {-1, 0}) {
            HostIdf::reset();
            EspIdfTransport transport(&HostIdf::bus, 100000, timeout);
            CHECK(!transport.write(0x11, packet.data(), packet.size()));
            CHECK(HostIdf::adds == 0);
        }
        EspIdfTransport invalid(nullptr);
        CHECK(invalid.read(0x11, packet.data(), packet.size()) == 0);
    });

    addTest("EspIdf/uses provided bus address speed timeout and exact bytes", [] {
        HostIdf::reset();
        EspIdfTransport transport(&HostIdf::bus, 400000, 7);
        const Packet packet = statusPacket(playingStatus());
        CHECK(transport.write(0x77, packet.data(), packet.size()));
        CHECK(HostIdf::address == 0x77);
        CHECK(HostIdf::speed == 400000);
        CHECK(HostIdf::timeout == 7);
        CHECK(HostIdf::sent == std::vector<uint8_t>(packet.begin(), packet.end()));

        HostIdf::response.assign(packet.begin(), packet.end());
        std::array<uint8_t, FRAME_SIZE + 2> buffer;
        buffer.fill(0xA5);
        CHECK(transport.read(0x77, buffer.data() + 1, FRAME_SIZE) == FRAME_SIZE);
        CHECK(HostIdf::adds == 1);
        CHECK(HostIdf::requestSize == FRAME_SIZE);
        CHECK(buffer.front() == 0xA5 && buffer.back() == 0xA5);
        CHECK(std::equal(packet.begin(), packet.end(), buffer.begin() + 1));
    });

    addTest("EspIdf/add failure can retry and failed reads preserve output", [] {
        HostIdf::reset();
        EspIdfTransport transport(&HostIdf::bus);
        Packet buffer;
        buffer.fill(0xA5);
        const Packet original = buffer;

        HostIdf::addResult = ESP_FAIL;
        CHECK(transport.read(0x11, buffer.data(), buffer.size()) == 0);
        CHECK(buffer == original);
        HostIdf::addResult = ESP_OK;
        HostIdf::readResult = ESP_FAIL;
        CHECK(transport.read(0x11, buffer.data(), buffer.size()) == 0);
        CHECK(buffer == original);
        CHECK(HostIdf::adds == 2);
        HostIdf::writeResult = ESP_FAIL;
        CHECK(!transport.write(0x11, buffer.data(), buffer.size()));
        HostIdf::readResult = ESP_OK;
        CHECK(transport.read(0x11, buffer.data(), buffer.size()) == FRAME_SIZE);
    });

    addTest("EspIdf/eight handles ninth rejected and end frees resources", [] {
        HostIdf::reset();
        Packet packet{};
        {
            EspIdfTransport transport(&HostIdf::bus);
            for (uint8_t index = 0; index < MAX_MODULES; ++index) {
                CHECK(transport.write(uint8_t(0x10 + index), packet.data(), packet.size()));
            }
            CHECK(!transport.write(0x30, packet.data(), packet.size()));
            CHECK(HostIdf::adds == MAX_MODULES);
            CHECK(transport.end());
            CHECK(HostIdf::removes == MAX_MODULES);
            CHECK(transport.end());
            CHECK(HostIdf::removes == MAX_MODULES);
            CHECK(transport.write(0x30, packet.data(), packet.size()));
        }
        CHECK(HostIdf::removes == MAX_MODULES + 1);
    });

    addTest("EspIdf/remove failure preserves handles for retry", [] {
        HostIdf::reset();
        EspIdfTransport transport(&HostIdf::bus);
        Packet packet{};
        CHECK(transport.write(0x11, packet.data(), packet.size()));
        HostIdf::removeResult = ESP_FAIL;
        CHECK(!transport.end());
        CHECK(transport.write(0x11, packet.data(), packet.size()));
        CHECK(HostIdf::adds == 1);
        HostIdf::removeResult = ESP_OK;
        CHECK(transport.end());
        CHECK(HostIdf::removes == 2);
    });
}
