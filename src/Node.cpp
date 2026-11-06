#include "PuzzleBus/Node.h"

namespace PuzzleBus {
PuzzleNode::PuzzleNode(PuzzleType type) { status_.type = type; }
bool PuzzleNode::receive(const Frame &f) {
  if (f.status.type != status_.type) return false;
  const RoundConfig &r = f.status.round;
  if (f.operation == Operation::Generate) {
    if (!validRound(r)) return false;
    if (r.id == status_.round.id) return sameRound(r, status_.round);
    if (pending_ || r.id < status_.round.id) return false;
    status_.round = r;
    status_.smallErrors = status_.bigErrors = 0;
    status_.state = State::Preparing;
  } else if (f.operation == Operation::Stop) {
    if (r.id == 0 || r.id != status_.round.id) return false;
    if (status_.state == State::Stopped || status_.state == State::Solved ||
        status_.state == State::Failed) return true;
    if (pending_) return false;
    status_.state = State::Stopped;
  } else if (f.operation == Operation::Reset) {
    if (status_.state == State::Waiting && status_.round.id == 0) return true;
    if (pending_) return false;
    const PuzzleType type = status_.type;
    status_ = Status(); status_.type = type;
  } else return false;
  command_.operation = f.operation; command_.round = r;
  pending_ = true;
  return true;
}
bool PuzzleNode::takeCommand(Command &out) {
  if (!pending_) return false;
  out = command_; pending_ = false;
  return true;
}
bool PuzzleNode::ready() {
  if (pending_ || status_.state != State::Preparing) return false;
  status_.state = State::Playing; return true;
}
bool PuzzleNode::smallError() {
  if (status_.state != State::Playing) return false;
  if (status_.smallErrors != UINT16_MAX) ++status_.smallErrors;
  return true;
}
bool PuzzleNode::bigError() {
  if (status_.state != State::Playing) return false;
  if (status_.bigErrors != UINT16_MAX) ++status_.bigErrors;
  return true;
}
bool PuzzleNode::finish(bool solved) {
  if (status_.state != State::Playing) return false;
  status_.state = solved ? State::Solved : State::Failed;
  return true;
}
}
