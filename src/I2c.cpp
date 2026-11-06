#include "PuzzleBus/I2c.h"
#include <string.h>

#if !defined(ARDUINO_ARCH_AVR) && !defined(ARDUINO_ARCH_ESP32)
#error "PuzzleBus I2C adapters currently support Arduino AVR and ESP32 only"
#endif
#if defined(ARDUINO_ARCH_AVR)
#include <util/atomic.h>
#define PB_LOCK ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
#define PB_UNLOCK }
#endif

namespace PuzzleBus {
bool I2cTransport::write(uint8_t address, const uint8_t *data, size_t size) {
  if (!data || size != FRAME_SIZE) return false;
  wire_.beginTransmission(address);
  const bool written = wire_.write(data, size) == size;
  const uint8_t result = wire_.endTransmission();
  return written && result == 0;
}
size_t I2cTransport::read(uint8_t address, uint8_t *data, size_t capacity) {
  if (!data || capacity < FRAME_SIZE) return 0;
  const size_t reported = wire_.requestFrom(address, uint8_t(FRAME_SIZE));
  size_t n = 0;
  while (wire_.available()) {
    const int value = wire_.read();
    if (value >= 0 && n < capacity) data[n++] = uint8_t(value);
  }
  return reported == FRAME_SIZE && n == FRAME_SIZE ? n : 0;
}
#if defined(ARDUINO_ARCH_AVR)
I2cNode *I2cNode::activeInstance_ = nullptr;
bool I2cNode::begin(uint8_t address) {
  if (active_ || activeInstance_ || address < 0x08 || address > 0x77 ||
      node_.status().type == PuzzleType::Unknown) return false;
  publish();
  activeInstance_ = this;
  wire_.onReceive(onReceive); wire_.onRequest(onRequest);
  wire_.begin(address);
  active_ = true; return true;
}
void I2cNode::end() {
  if (!active_) return;
  wire_.onReceive(nullptr); wire_.onRequest(nullptr); wire_.end();
  activeInstance_ = nullptr; active_ = false;
  PB_LOCK
    pending_ = false;
  PB_UNLOCK
}
void I2cNode::publish() {
  Frame f; f.status = node_.status();
  uint8_t packet[FRAME_SIZE];
  if (!encode(f, packet, sizeof(packet))) return;
  PB_LOCK
    memcpy(reply_, packet, sizeof(packet));
  PB_UNLOCK
}
void I2cNode::update() {
  if (!active_) return;
  uint8_t packet[FRAME_SIZE]; bool available;
  PB_LOCK
    available = pending_;
    if (available) { memcpy(packet, received_, sizeof(packet)); pending_ = false; }
  PB_UNLOCK
  if (available) {
    Frame f;
    if (decode(packet, sizeof(packet), f) != DecodeResult::Ok || !node_.receive(f)) {
      if (rejected_ != UINT16_MAX) ++rejected_;
    }
  }
  publish();
}
uint16_t I2cNode::droppedPackets() const {
  uint16_t n;
  PB_LOCK
    n = dropped_;
  PB_UNLOCK
  return n;
}
void I2cNode::onReceive(int size) {
  I2cNode *p = activeInstance_;
  if (!p) return;
  uint8_t packet[FRAME_SIZE]; size_t n = 0;
  while (p->wire_.available()) {
    const int value = p->wire_.read();
    if (value >= 0 && n < sizeof(packet)) packet[n++] = uint8_t(value);
  }
  PB_LOCK
    if (size != int(FRAME_SIZE) || n != FRAME_SIZE || p->pending_) {
      if (p->dropped_ != UINT16_MAX) ++p->dropped_;
    } else {
      memcpy(p->received_, packet, sizeof(packet)); p->pending_ = true;
    }
  PB_UNLOCK
}
void I2cNode::onRequest() {
  I2cNode *p = activeInstance_;
  if (!p) return;
  uint8_t packet[FRAME_SIZE];
  PB_LOCK
    memcpy(packet, p->reply_, sizeof(packet));
  PB_UNLOCK
  p->wire_.write(packet, sizeof(packet));
}
#endif
}
#undef PB_LOCK
#undef PB_UNLOCK
