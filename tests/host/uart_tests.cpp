#include "Test.h"
#include <PuzzleBus/UartProtocol.h>

namespace {
const bool registered = [] {
    addTest("UART/shared generation bounds and full width IDs", [] {
        uint64_t id = 0;
        uint16_t seed = 0;
        uint8_t difficulty = 0;
        CHECK(uartParseGeneration("E:GENERATE:18446744073709551615:9999:2", id, seed, difficulty));
        CHECK(id == UINT64_MAX && seed == 9999 && difficulty == 2);
        for (const char *bad : {"E:GENERATE:0:0:0", "E:GENERATE:1:10000:0",
             "E:GENERATE:1:0:3", "E:GENERATE:18446744073709551616:0:0",
             "E:GENERATE:-1:0:0", "E:GENERATE:1:0:0:0"}) {
            CHECK(!uartParseGeneration(bad, id, seed, difficulty));
        }
    });
    addTest("UART/shared gateway envelopes counter limits and ACK", [] {
        uint8_t type = 0;
        uint64_t id = 0;
        uint16_t count = 0;
        char event[8] = {};
        CHECK(PuzzleBus::GatewayUart::parseEvent("G:2:ERROR:18446744073709551615:65535",
                                               type, event, id, count));
        CHECK(type == 2 && id == UINT64_MAX && count == UINT16_MAX);
        CHECK(PuzzleBus::GatewayUart::parseEvent("E:GACK:3:SOLVED:1:0",
                                               type, event, id, count, "E:GACK:"));
        for (const char *bad : {"G:1:ERROR:1:1", "G:2:ERROR:1:65536",
             "G:2:ERROR:1:1:1", "G:2:INVALID:1:1", "G:2:ERROR:-1:1"}) {
            CHECK(!PuzzleBus::GatewayUart::parseEvent(bad, type, event, id, count));
        }
        CHECK(!PuzzleBus::GatewayUart::parseEvent(nullptr, type, event, id, count));
    });
    addTest("UART/shared output zero max and line overflow recovery", [] {
        struct Sink {
            std::string text;
            void print(const char *value) { text += value; }
        } sink;
        uartPrintId(sink, 0);
        CHECK(sink.text == "0");
        sink.text.clear();
        uartPrintId(sink, UINT64_MAX);
        CHECK(sink.text == "18446744073709551615");
        UartLineReader reader;
        unsigned lines = 0;
        auto callback = [&](const char *text) {
            ++lines;
            CHECK(std::string(text) == "E:PING");
        };
        const std::string overflow = std::string(60, 'x') + "\nE:PING\r\n";
        for (char byte : overflow) { reader.feed(byte, callback); }
        CHECK(lines == 1);
    });
    return true;
}();
}
