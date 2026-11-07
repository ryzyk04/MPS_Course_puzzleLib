#include "Fixtures.h"

#include <limits>
#include <random>

void registerProtocolTests()
{
    addTest("Protocol/CRC standard vector and empty input", [] {
        const uint8_t vector[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
        CHECK(crc16(vector, sizeof(vector)) == 0x4B37);
        CHECK(crc16(nullptr, 0) == 0xFFFF);
    });

    for (uint64_t id : {uint64_t(0), uint64_t(1), UINT64_MAX}) {
        for (uint16_t seed : {uint16_t(0), uint16_t(9999), uint16_t(10000), uint16_t(UINT16_MAX)}) {
            for (uint8_t difficulty : {uint8_t(0), uint8_t(2), uint8_t(3), uint8_t(UINT8_MAX)}) {
                const std::string name = "Protocol/validRound id=" + std::to_string(id) +
                    " seed=" + std::to_string(seed) + " difficulty=" + std::to_string(difficulty);
                addTest(name, [=] {
                    CHECK(validRound(roundConfig(id, seed, difficulty)) ==
                          (id != 0 && seed <= 9999 && difficulty <= 2));
                });
            }
        }
    }

    addTest("Protocol/sameRound compares every field including 64-bit ID", [] {
        const RoundConfig first = roundConfig();
        CHECK(sameRound(first, first));
        CHECK(!sameRound(first, roundConfig(2)));
        CHECK(!sameRound(first, roundConfig(1, 1235)));
        CHECK(!sameRound(first, roundConfig(1, 1234, 2)));
        CHECK(!sameRound(roundConfig(1), roundConfig(uint64_t(1) << 32 | 1)));
    });

    addTest("Protocol/fixed wire vector verifies offsets byte order and CRC", [] {
        const Packet expected = {
            0xB7, 0x01, 0x80, 0x02, 0x08, 0x07, 0x06, 0x05,
            0x04, 0x03, 0x02, 0x01, 0x0F, 0x27, 0x02, 0x02,
            0xFE, 0xFF, 0xFF, 0xFF, 0x09, 0xEC
        };
        Frame source;
        source.status = playingStatus(0x0102030405060708ULL);
        source.status.round.seed = 9999;
        source.status.round.difficulty = 2;
        source.status.smallErrors = 65534;
        source.status.bigErrors = 65535;

        CHECK(packetFor(source) == expected);
        Frame decoded;
        CHECK(decode(expected.data(), expected.size(), decoded) == DecodeResult::Ok);
        CHECK(equalStatus(decoded.status, source.status));
        CHECK(decoded.operation == Operation::Status);
    });

    addTest("Protocol/encode rejects null and all surrounding buffer sizes", [] {
        Frame source;
        source.status = playingStatus();
        CHECK(!encode(source, nullptr, FRAME_SIZE));

        for (size_t size : {size_t(0), size_t(1), FRAME_SIZE - 1, FRAME_SIZE + 1,
                            std::numeric_limits<size_t>::max()}) {
            std::array<uint8_t, FRAME_SIZE + 2> buffer;
            buffer.fill(0xA5);
            const auto original = buffer;
            CHECK(!encode(source, buffer.data() + 1, size));
            CHECK(buffer == original);
        }
    });

    addTest("Protocol/encode writes exactly the packet and preserves canaries", [] {
        std::array<uint8_t, FRAME_SIZE + 2> buffer;
        buffer.fill(0xA5);
        Frame source;
        source.status = playingStatus(UINT64_MAX);
        CHECK(encode(source, buffer.data() + 1, FRAME_SIZE));
        CHECK(buffer.front() == 0xA5);
        CHECK(buffer.back() == 0xA5);
    });

    addTest("Protocol/decode size errors preserve output", [] {
        Frame sentinel;
        sentinel.status = playingStatus(UINT64_MAX);
        sentinel.status.smallErrors = 4321;
        Frame decoded = sentinel;
        const Packet packet = statusPacket(playingStatus());

        CHECK(decode(nullptr, FRAME_SIZE, decoded) == DecodeResult::InvalidSize);
        CHECK(equalStatus(decoded.status, sentinel.status));

        for (size_t size : {size_t(0), size_t(1), FRAME_SIZE - 1, FRAME_SIZE + 1,
                            std::numeric_limits<size_t>::max()}) {
            CHECK(decode(packet.data(), size, decoded) == DecodeResult::InvalidSize);
            CHECK(equalStatus(decoded.status, sentinel.status));
            CHECK(decoded.operation == sentinel.operation);
        }
    });

    addTest("Protocol/every single-bit packet corruption is rejected", [] {
        const Packet original = statusPacket(playingStatus(UINT64_MAX));
        for (size_t byte = 0; byte < original.size(); ++byte) {
            for (uint8_t bit = 0; bit < 8; ++bit) {
                Packet damaged = original;
                damaged[byte] ^= uint8_t(1 << bit);
                Frame decoded;
                decoded.status = playingStatus(99);
                const Status before = decoded.status;
                CHECK(decode(damaged.data(), damaged.size(), decoded) != DecodeResult::Ok);
                CHECK(equalStatus(decoded.status, before));
            }
        }
    });

    addTest("Protocol/version magic and CRC validation precedence", [] {
        Packet packet = statusPacket(playingStatus());
        Frame decoded;

        packet[1] = 2;
        CHECK(decode(packet.data(), packet.size(), decoded) == DecodeResult::InvalidCrc);
        repairCrc(packet);
        CHECK(decode(packet.data(), packet.size(), decoded) == DecodeResult::IncompatibleVersion);

        packet[0] = 0;
        CHECK(decode(packet.data(), packet.size(), decoded) == DecodeResult::InvalidHeader);
    });

    addTest("Protocol/all 256 operation values are checked independently", [] {
        const Packet original = statusPacket(playingStatus());
        for (unsigned value = 0; value <= UINT8_MAX; ++value) {
            Packet packet = original;
            packet[2] = uint8_t(value);
            repairCrc(packet);
            Frame decoded;
            const bool allowed = value == 1 || value == 2 || value == 3 || value == 128;
            CHECK((decode(packet.data(), packet.size(), decoded) == DecodeResult::Ok) == allowed);
        }
    });

    addTest("Protocol/all 256 type state and difficulty byte values", [] {
        for (unsigned value = 0; value <= UINT8_MAX; ++value) {
            for (size_t offset : {size_t(3), size_t(14), size_t(15)}) {
                Packet packet = statusPacket(playingStatus());
                packet[offset] = uint8_t(value);
                repairCrc(packet);
                Frame decoded;
                const bool allowed = offset == 3 ? value != 0 :
                                     offset == 14 ? value <= 2 : value <= 5;
                CHECK((decode(packet.data(), packet.size(), decoded) == DecodeResult::Ok) == allowed);
            }
        }
    });

    addTest("Protocol/invalid fields fail encoding without partial output", [] {
        std::vector<Frame> invalid;
        Frame frame;
        frame.status = playingStatus();

        Frame changed = frame;
        changed.status.type = PuzzleType::Unknown;
        invalid.push_back(changed);
        changed = frame;
        changed.status.round.seed = 10000;
        invalid.push_back(changed);
        changed = frame;
        changed.status.round.difficulty = 3;
        invalid.push_back(changed);
        changed = frame;
        changed.status.state = static_cast<State>(6);
        invalid.push_back(changed);
        changed = frame;
        changed.operation = static_cast<Operation>(0);
        invalid.push_back(changed);

        for (Operation operation : {Operation::Generate, Operation::Stop}) {
            changed = frame;
            changed.operation = operation;
            changed.status.round.id = 0;
            invalid.push_back(changed);
        }

        changed = frame;
        changed.status.round.id = 0;
        invalid.push_back(changed);

        for (const Frame &bad : invalid) {
            Packet packet;
            packet.fill(0x5A);
            const Packet before = packet;
            CHECK(!encode(bad, packet.data(), packet.size()));
            CHECK(packet == before);
        }
    });

    addTest("Protocol/zero round permitted for reset and initial waiting status", [] {
        for (Operation operation : {Operation::Reset, Operation::Status}) {
            Frame frame;
            frame.operation = operation;
            frame.status.type = PuzzleType::Simon;
            const Packet packet = packetFor(frame);
            Frame decoded;
            CHECK(decode(packet.data(), packet.size(), decoded) == DecodeResult::Ok);
            CHECK(decoded.status.round.id == 0);
        }
    });

    addTest("Protocol/seed decode boundaries with repaired CRC", [] {
        for (uint16_t seed : {uint16_t(0), uint16_t(9999), uint16_t(10000), uint16_t(UINT16_MAX)}) {
            Packet packet = statusPacket(playingStatus());
            packet[12] = uint8_t(seed);
            packet[13] = uint8_t(seed >> 8);
            repairCrc(packet);
            Frame decoded;
            CHECK((decode(packet.data(), packet.size(), decoded) == DecodeResult::Ok) ==
                  (seed <= 9999));
        }
    });

    addTest("Protocol/20000 arbitrary packets preserve outputs on rejection", [] {
        std::mt19937 random(0xBADF00Du);
        for (size_t iteration = 0; iteration < 20000; ++iteration) {
            Packet packet;
            for (uint8_t &byte : packet) {
                byte = uint8_t(random());
            }
            Frame decoded;
            decoded.status = playingStatus(UINT64_MAX);
            const Frame before = decoded;
            const DecodeResult result = decode(packet.data(), packet.size(), decoded);
            if (result == DecodeResult::Ok) {
                CHECK(packetFor(decoded) == packet);
            } else {
                CHECK(equalStatus(decoded.status, before.status));
                CHECK(decoded.operation == before.operation);
            }
        }
    });

    addTest("Protocol/10000 deterministic round trips and output reinitialization", [] {
        std::mt19937_64 random(0x50555A5A4C45ULL);
        Frame decoded;
        decoded.status.round.id = UINT64_MAX;

        for (size_t iteration = 0; iteration < 10000; ++iteration) {
            Frame frame;
            frame.operation = static_cast<Operation>(
                std::array<uint8_t, 4>{1, 2, 3, 128}[random() % 4]);
            frame.status.type = static_cast<PuzzleType>(1 + random() % 255);
            frame.status.round.id = random() | 1;
            frame.status.round.seed = uint16_t(random() % 10000);
            frame.status.round.difficulty = uint8_t(random() % 3);
            frame.status.state = static_cast<State>(random() % 6);
            frame.status.smallErrors = uint16_t(random());
            frame.status.bigErrors = uint16_t(random());

            const Packet packet = packetFor(frame);
            CHECK(decode(packet.data(), packet.size(), decoded) == DecodeResult::Ok);
            CHECK(equalStatus(frame.status, decoded.status));
            CHECK(frame.operation == decoded.operation);
        }
    });
}
