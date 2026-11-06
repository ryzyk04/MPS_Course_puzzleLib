#pragma once
#include <Arduino.h>
#include <Wire.h>
#include "Master.h"
#include "Node.h"

namespace PuzzleBus {
// Application initializes Wire as master and configures pins, clock and timeout.
class I2cTransport : public Transport {
 public:
  explicit I2cTransport(TwoWire &wire) : wire_(wire) {}
  bool write(uint8_t address, const uint8_t *data, size_t size) override;
  size_t read(uint8_t address, uint8_t *data, size_t capacity) override;
 private:
  TwoWire &wire_;
};

#if defined(ARDUINO_ARCH_AVR)
// Wire's callbacks have no context pointer: one active adapter per firmware.
class I2cNode {
 public:
  explicit I2cNode(PuzzleNode &node, TwoWire &wire) : node_(node), wire_(wire) {}
  ~I2cNode() { end(); }
  I2cNode(const I2cNode &) = delete;
  I2cNode &operator=(const I2cNode &) = delete;
  bool begin(uint8_t address);
  void end();
  // Main loop only. Call again after changing node state to publish immediately.
  void update();
  uint16_t droppedPackets() const;
  uint16_t rejectedPackets() const { return rejected_; }
 private:
  PuzzleNode &node_;
  TwoWire &wire_;
  bool active_ = false;
  volatile bool pending_ = false;
  volatile uint16_t dropped_ = 0;
  uint16_t rejected_ = 0;
  uint8_t received_[FRAME_SIZE] = {};
  uint8_t reply_[FRAME_SIZE] = {};
  void publish();
  static I2cNode *activeInstance_;
  static void onReceive(int size);
  static void onRequest();
};
#endif
}
