#include "PuzzleBus/Master.h"

namespace PuzzleBus {
PuzzleMaster::PuzzleMaster(Transport &t, const MasterConfig &c) : transport_(t) { configure(c); }
bool PuzzleMaster::configure(const MasterConfig &c) {
  if (c.pollIntervalMs > 0x7fffffffUL || c.failuresBeforeOffline == 0) return false;
  config_ = c; return true;
}
PuzzleMaster::Slot *PuzzleMaster::find(uint8_t address) {
  for (size_t i = 0; i < count_; ++i) if (slots_[i].module.address == address) return &slots_[i];
  return nullptr;
}
const PuzzleMaster::Slot *PuzzleMaster::find(uint8_t address) const {
  for (size_t i = 0; i < count_; ++i) if (slots_[i].module.address == address) return &slots_[i];
  return nullptr;
}
bool PuzzleMaster::addModule(uint8_t address) {
  if (address < 0x08 || address > 0x77 || count_ == MAX_MODULES || find(address)) return false;
  slots_[count_++].module.address = address;
  return true;
}
const Module *PuzzleMaster::module(uint8_t address) const {
  const Slot *s = find(address); return s ? &s->module : nullptr;
}
void PuzzleMaster::setEventHandler(EventHandler handler, void *context) {
  handler_ = handler; context_ = context;
}
void PuzzleMaster::emit(EventKind kind, const Slot &slot, uint16_t count) {
  if (!handler_) return;
  Event e; e.kind = kind; e.module = slot.module; e.count = count;
  handler_(e, context_);
}
bool PuzzleMaster::start(uint8_t address, const RoundConfig &r) {
  Slot *s = find(address);
  if (!s || !s->module.online || !validRound(r)) return false;
  // IDs must increase, except after an explicit reset.
  if (r.id < s->module.status.round.id || r.id < s->tracked.id) return false;
  if (r.id == s->module.status.round.id && !sameRound(r, s->module.status.round)) return false;
  if (r.id == s->tracked.id && !sameRound(r, s->tracked)) return false;
  if (s->pending && s->command.operation == Operation::Generate &&
      r.id == s->command.status.round.id && !sameRound(r, s->command.status.round)) return false;
  if (r.id != s->tracked.id) {
    s->tracked = r; s->small = s->big = 0;
    s->completed = false; s->countersDecreased = false;
  }
  s->command = Frame();
  s->command.operation = Operation::Generate;
  s->command.status.type = s->module.status.type;
  s->command.status.round = r; s->pending = true;
  return true;
}
bool PuzzleMaster::stop(uint8_t address) {
  Slot *s = find(address);
  if (!s || !s->module.online) return false;
  const uint64_t round = s->tracked.id ? s->tracked.id : s->module.status.round.id;
  if (!round) return false;
  s->command = Frame(); s->command.operation = Operation::Stop;
  s->command.status.type = s->module.status.type; s->command.status.round.id = round;
  s->pending = true; return true;
}
bool PuzzleMaster::reset(uint8_t address) {
  Slot *s = find(address);
  if (!s || !s->module.online) return false;
  s->command = Frame(); s->command.operation = Operation::Reset;
  s->command.status.type = s->module.status.type; s->pending = true; return true;
}
bool PuzzleMaster::commandPending(uint8_t address) const {
  const Slot *s = find(address); return s && s->pending;
}
void PuzzleMaster::cancelCommand(uint8_t address) { Slot *s = find(address); if (s) s->pending = false; }
void PuzzleMaster::update(uint32_t now) {
  if (!count_) return;
  if (next_ == 0) {
    if (begun_ && uint32_t(now - sweepAt_) < config_.pollIntervalMs) return;
    begun_ = true; sweepAt_ = now;
  }
  poll(slots_[next_]);
  if (++next_ == count_) next_ = 0;
}
void PuzzleMaster::poll(Slot &s) {
  uint8_t packet[FRAME_SIZE];
  if (s.pending && s.module.online && encode(s.command, packet, sizeof(packet)))
    transport_.write(s.module.address, packet, sizeof(packet));
  const size_t size = transport_.read(s.module.address, packet, sizeof(packet));
  Frame frame;
  const DecodeResult result = decode(packet, size, frame);
  if (result != DecodeResult::Ok || frame.operation != Operation::Status) {
    if (result == DecodeResult::IncompatibleVersion && !s.incompatible) {
      s.incompatible = true; emit(EventKind::IncompatibleVersion, s);
    }
    if (s.failures < UINT8_MAX) ++s.failures;
    if (s.module.online && s.failures >= config_.failuresBeforeOffline) {
      s.module.online = false; emit(EventKind::Offline, s);
    }
    return;
  }
  s.failures = 0; s.incompatible = false;
  accept(s, frame.status);
}
void PuzzleMaster::accept(Slot &s, const Status &status) {
  const bool wasOnline = s.module.online;
  const bool hadStatus = s.module.hasStatus;
  const Status previous = s.module.status;
  const bool changedType = hadStatus && previous.type != status.type;
  s.module.status = status; s.module.online = s.module.hasStatus = true;
  if (changedType) {
    s.pending = false; s.tracked.id = 0; s.small = s.big = 0;
    s.completed = s.countersDecreased = false;
    emit(EventKind::TypeChanged, s);
  }
  if (!wasOnline) emit(EventKind::Online, s);
  if (s.pending) {
    bool confirmed = false;
    switch (s.command.operation) {
      case Operation::Generate:
        confirmed = sameRound(s.command.status.round, status.round) &&
          status.state != State::Waiting && status.state != State::Preparing;
        break;
      case Operation::Stop:
        confirmed = status.round.id == s.command.status.round.id &&
          (status.state == State::Stopped || status.state == State::Solved || status.state == State::Failed);
        break;
      case Operation::Reset:
        confirmed = status.state == State::Waiting && status.round.id == 0;
        if (confirmed) {
          s.tracked.id = 0; s.small = s.big = 0;
          s.completed = s.countersDecreased = false;
        }
        break;
      default: break;
    }
    if (confirmed) { s.pending = false; emit(EventKind::CommandConfirmed, s); }
  }
  if (s.tracked.id && !sameRound(status.round, s.tracked)) {
    if (!hadStatus || !sameRound(previous.round, status.round))
      emit(EventKind::RoundMismatch, s);
  } else if (s.tracked.id) {
    const bool decreased = status.smallErrors < s.small || status.bigErrors < s.big;
    if (decreased && !s.countersDecreased) emit(EventKind::CounterDecreased, s);
    s.countersDecreased = decreased;
    // Keep high water marks across reconnects/reboots: never repeat a penalty.
    if (status.smallErrors > s.small) {
      const uint16_t delta = status.smallErrors - s.small;
      s.small = status.smallErrors; emit(EventKind::SmallErrors, s, delta);
    }
    if (status.bigErrors > s.big) {
      const uint16_t delta = status.bigErrors - s.big;
      s.big = status.bigErrors; emit(EventKind::BigErrors, s, delta);
    }
    if (!s.completed && (status.state == State::Solved || status.state == State::Failed)) {
      s.completed = true; emit(EventKind::Completed, s);
    }
  }
  emit(EventKind::StatusReceived, s);
}
}
