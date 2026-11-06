#pragma once
#include <stddef.h>
#include <stdint.h>

namespace PuzzleBus {
constexpr uint8_t PROTOCOL_VERSION = 1;
constexpr size_t FRAME_SIZE = 22;
constexpr size_t MAX_MODULES = 8;

// A module's bus address identifies the instance; type identifies the puzzle.
enum class PuzzleType : uint8_t { Unknown = 0, Wires = 1, Simon = 2, Labyrinth = 3, Virtual = 127 };
enum class Operation : uint8_t { Generate = 1, Stop = 2, Reset = 3, Status = 128 };
enum class State : uint8_t {
  Waiting = 0, Preparing = 1, Playing = 2, Solved = 3, Failed = 4, Stopped = 5
};
enum class DecodeResult : uint8_t { Ok, InvalidSize, InvalidHeader, InvalidCrc, IncompatibleVersion, InvalidFields };

struct RoundConfig {
  uint64_t id = 0;
  uint16_t seed = 0;
  uint8_t difficulty = 0;
};
struct Status {
  PuzzleType type = PuzzleType::Unknown;
  RoundConfig round;
  State state = State::Waiting;
  uint16_t smallErrors = 0;
  uint16_t bigErrors = 0;
};
struct Frame {
  Operation operation = Operation::Status;
  Status status;
};
struct Command {
  Operation operation = Operation::Reset;
  RoundConfig round;
};

bool validRound(const RoundConfig &round);
bool sameRound(const RoundConfig &a, const RoundConfig &b);
uint16_t crc16(const uint8_t *data, size_t size);
bool encode(const Frame &frame, uint8_t *out, size_t size);
DecodeResult decode(const uint8_t *data, size_t size, Frame &frame);
}
