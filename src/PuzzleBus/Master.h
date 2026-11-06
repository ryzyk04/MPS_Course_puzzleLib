#pragma once
#include "Protocol.h"

namespace PuzzleBus {
// Reads exactly one prepared status packet. Implementations must bound I/O time.
class Transport {
 public:
  virtual ~Transport() {}
  virtual bool write(uint8_t address, const uint8_t *data, size_t size) = 0;
  virtual size_t read(uint8_t address, uint8_t *data, size_t capacity) = 0;
};
struct MasterConfig {
  uint32_t pollIntervalMs = 50; // Minimum interval between starts of full sweeps.
  uint8_t failuresBeforeOffline = 3;
};
struct Module {
  uint8_t address = 0;
  bool online = false;
  bool hasStatus = false;
  Status status;
};
enum class EventKind : uint8_t {
  Online, Offline, StatusReceived, CommandConfirmed, SmallErrors, BigErrors,
  Completed, RoundMismatch, CounterDecreased, IncompatibleVersion, TypeChanged
};
struct Event {
  EventKind kind = EventKind::StatusReceived;
  Module module; // Snapshot; safe to copy, not a reference into master storage.
  uint16_t count = 0; // Error delta for SmallErrors / BigErrors.
};
typedef void (*EventHandler)(const Event &event, void *context);

class PuzzleMaster {
 public:
  explicit PuzzleMaster(Transport &transport, const MasterConfig &config = MasterConfig());
  bool addModule(uint8_t address);
  size_t moduleCount() const { return count_; }
  const Module *module(uint8_t address) const;
  void setEventHandler(EventHandler handler, void *context = nullptr);
  bool configure(const MasterConfig &config);
  // One address per call. Call frequently from loop(); no delay() inside.
  void update(uint32_t now);
  bool start(uint8_t address, const RoundConfig &round);
  bool stop(uint8_t address);
  bool reset(uint8_t address);
  bool commandPending(uint8_t address) const;
  void cancelCommand(uint8_t address);
 private:
  struct Slot {
    Module module;
    Frame command;
    bool pending = false;
    uint8_t failures = 0;
    bool incompatible = false;
    RoundConfig tracked;
    uint16_t small = 0, big = 0;
    bool completed = false;
    bool countersDecreased = false;
  };
  Transport &transport_;
  MasterConfig config_;
  Slot slots_[MAX_MODULES];
  size_t count_ = 0, next_ = 0;
  uint32_t sweepAt_ = 0;
  bool begun_ = false;
  EventHandler handler_ = nullptr;
  void *context_ = nullptr;
  Slot *find(uint8_t address);
  const Slot *find(uint8_t address) const;
  void emit(EventKind kind, const Slot &slot, uint16_t count = 0);
  void poll(Slot &slot);
  void accept(Slot &slot, const Status &status);
};
}
