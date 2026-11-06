#include "PuzzleBus/Protocol.h"

namespace PuzzleBus {
namespace {
bool validType(PuzzleType t) { return static_cast<uint8_t>(t) != 0; }
bool validFields(const Frame &f) {
  const Status &s = f.status;
  if (!validType(s.type) || s.round.seed > 9999 || s.round.difficulty > 2 ||
      static_cast<uint8_t>(s.state) > static_cast<uint8_t>(State::Stopped)) return false;
  switch (f.operation) {
    case Operation::Generate: return validRound(s.round);
    case Operation::Stop: return s.round.id != 0;
    case Operation::Reset: return true;
    case Operation::Status:
      return s.state == State::Waiting || s.round.id != 0;
    default: return false;
  }
}
uint16_t read16(const uint8_t *p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
void write16(uint8_t *p, uint16_t n) { p[0] = uint8_t(n); p[1] = uint8_t(n >> 8); }
}
bool validRound(const RoundConfig &r) { return r.id != 0 && r.seed <= 9999 && r.difficulty <= 2; }
bool sameRound(const RoundConfig &a, const RoundConfig &b) {
  return a.id == b.id && a.seed == b.seed && a.difficulty == b.difficulty;
}
uint16_t crc16(const uint8_t *data, size_t size) {
  uint16_t crc = 0xffff;
  while (size--) {
    crc ^= *data++;
    for (uint8_t i = 0; i < 8; ++i)
      crc = uint16_t((crc >> 1) ^ ((crc & 1) ? 0xa001 : 0));
  }
  return crc;
}
bool encode(const Frame &f, uint8_t *out, size_t size) {
  if (!out || size != FRAME_SIZE || !validFields(f)) return false;
  out[0] = 0xb7; out[1] = PROTOCOL_VERSION;
  out[2] = static_cast<uint8_t>(f.operation); out[3] = static_cast<uint8_t>(f.status.type);
  for (uint8_t i = 0; i < 8; ++i) out[4 + i] = uint8_t(f.status.round.id >> (8 * i));
  write16(out + 12, f.status.round.seed);
  out[14] = f.status.round.difficulty; out[15] = static_cast<uint8_t>(f.status.state);
  write16(out + 16, f.status.smallErrors); write16(out + 18, f.status.bigErrors);
  write16(out + 20, crc16(out, 20));
  return true;
}
DecodeResult decode(const uint8_t *data, size_t size, Frame &out) {
  if (!data || size != FRAME_SIZE) return DecodeResult::InvalidSize;
  if (data[0] != 0xb7) return DecodeResult::InvalidHeader;
  if (read16(data + 20) != crc16(data, 20)) return DecodeResult::InvalidCrc;
  if (data[1] != PROTOCOL_VERSION) return DecodeResult::IncompatibleVersion;
  Frame f;
  f.operation = static_cast<Operation>(data[2]);
  f.status.type = static_cast<PuzzleType>(data[3]);
  for (uint8_t i = 0; i < 8; ++i) f.status.round.id |= uint64_t(data[4 + i]) << (8 * i);
  f.status.round.seed = read16(data + 12); f.status.round.difficulty = data[14];
  f.status.state = static_cast<State>(data[15]);
  f.status.smallErrors = read16(data + 16); f.status.bigErrors = read16(data + 18);
  if (!validFields(f)) return DecodeResult::InvalidFields;
  out = f;
  return DecodeResult::Ok;
}
}
