#pragma once
#include "Protocol.h"

namespace PuzzleBus {
// Call from the main loop only, never from an I2C interrupt.
class PuzzleNode {
 public:
  explicit PuzzleNode(PuzzleType type);
  const Status &status() const { return status_; }
  bool receive(const Frame &frame);
  bool takeCommand(Command &command);
  bool ready();
  bool smallError();
  bool bigError();
  bool finish(bool solved);
 private:
  Status status_;
  Command command_;
  bool pending_ = false;
};
}
