#include "Fixtures.h"

namespace {

PuzzleNode nodeInState(State state)
{
    PuzzleNode node(PuzzleType::Simon);
    if (state == State::Waiting) {
        return node;
    }

    CHECK(node.receive(commandFrame(Operation::Generate)));
    if (state == State::Preparing) {
        return node;
    }

    Command command;
    CHECK(node.takeCommand(command));
    CHECK(node.ready());

    if (state == State::Solved || state == State::Failed) {
        CHECK(node.finish(state == State::Solved));
    } else if (state == State::Stopped) {
        CHECK(node.receive(commandFrame(Operation::Stop)));
        CHECK(node.takeCommand(command));
    }

    return node;
}

} // namespace

void registerNodeTests()
{
    addTest("Node/constructor initial snapshot and empty mailbox", [] {
        for (PuzzleType type : {PuzzleType::Wires, PuzzleType::Simon,
                                PuzzleType::Labyrinth, PuzzleType::Virtual}) {
            PuzzleNode node(type);
            CHECK(node.status().type == type);
            CHECK(node.status().state == State::Waiting);
            CHECK(node.status().round.id == 0);
            CHECK(node.status().smallErrors == 0);
            CHECK(node.status().bigErrors == 0);

            Command sentinel;
            sentinel.operation = Operation::Stop;
            sentinel.round = roundConfig(UINT64_MAX);
            CHECK(!node.takeCommand(sentinel));
            CHECK(sentinel.operation == Operation::Stop);
            CHECK(sentinel.round.id == UINT64_MAX);
        }
    });

    addTest("Node/generate mailbox ready and duplicate are separate steps", [] {
        PuzzleNode node(PuzzleType::Simon);
        const Frame generate = commandFrame(Operation::Generate);
        CHECK(node.receive(generate));
        CHECK(node.status().state == State::Preparing);
        CHECK(!node.ready());
        CHECK(node.receive(generate));

        Command command;
        CHECK(node.takeCommand(command));
        CHECK(command.operation == Operation::Generate);
        CHECK(sameRound(command.round, generate.status.round));
        CHECK(!node.takeCommand(command));
        CHECK(node.ready());
        CHECK(!node.ready());

        CHECK(node.smallError());
        CHECK(node.receive(generate));
        CHECK(node.status().state == State::Playing);
        CHECK(node.status().smallErrors == 1);
        CHECK(!node.takeCommand(command));
    });

    addTest("Node/invalid generate parameters leave state untouched", [] {
        const std::vector<RoundConfig> invalid = {
            roundConfig(0), roundConfig(1, 10000), roundConfig(1, UINT16_MAX),
            roundConfig(1, 1, 3), roundConfig(1, 1, UINT8_MAX)
        };

        for (const RoundConfig &round : invalid) {
            PuzzleNode node(PuzzleType::Simon);
            const Status before = node.status();
            CHECK(!node.receive(commandFrame(Operation::Generate, round)));
            CHECK(equalStatus(node.status(), before));
        }
    });

    addTest("Node/generate boundary parameters and maximum round ID", [] {
        for (uint16_t seed : {uint16_t(0), uint16_t(9999)}) {
            for (uint8_t difficulty : {uint8_t(0), uint8_t(2)}) {
                PuzzleNode node(PuzzleType::Simon);
                beginPlaying(node, roundConfig(UINT64_MAX, seed, difficulty));
                CHECK(node.status().round.id == UINT64_MAX);
                CHECK(!node.receive(commandFrame(Operation::Generate, roundConfig(1))));
                CHECK(node.receive(commandFrame(Operation::Generate,
                                                roundConfig(UINT64_MAX, seed, difficulty))));
            }
        }
    });

    addTest("Node/wrong type status and unknown operation are rejected", [] {
        PuzzleNode node(PuzzleType::Simon);
        const Status before = node.status();
        Frame frame = commandFrame(Operation::Generate);
        frame.status.type = PuzzleType::Wires;
        CHECK(!node.receive(frame));

        for (Operation operation : {Operation::Status, static_cast<Operation>(0),
                                     static_cast<Operation>(255)}) {
            frame = commandFrame(operation);
            CHECK(!node.receive(frame));
        }

        CHECK(equalStatus(node.status(), before));
    });

    addTest("Node/pending command is never overwritten", [] {
        PuzzleNode node(PuzzleType::Simon);
        CHECK(node.receive(commandFrame(Operation::Generate, roundConfig(2))));
        CHECK(!node.receive(commandFrame(Operation::Generate, roundConfig(3))));
        CHECK(!node.receive(commandFrame(Operation::Stop, roundConfig(2))));
        CHECK(!node.receive(commandFrame(Operation::Reset)));

        Command command;
        CHECK(node.takeCommand(command));
        CHECK(command.operation == Operation::Generate);
        CHECK(command.round.id == 2);
    });

    addTest("Node/same ID conflicts and old rounds preserve progress", [] {
        PuzzleNode node(PuzzleType::Simon);
        beginPlaying(node, roundConfig(2));
        CHECK(node.smallError());

        for (const RoundConfig &round : {roundConfig(1), roundConfig(2, 0),
                                         roundConfig(2, 1234, 0)}) {
            const Status before = node.status();
            CHECK(!node.receive(commandFrame(Operation::Generate, round)));
            CHECK(equalStatus(node.status(), before));
        }

        CHECK(node.receive(commandFrame(Operation::Generate, roundConfig(3))));
        CHECK(node.status().smallErrors == 0);
        CHECK(node.status().bigErrors == 0);
        CHECK(node.status().state == State::Preparing);
    });

    for (State state : {State::Waiting, State::Preparing, State::Playing,
                         State::Solved, State::Failed, State::Stopped}) {
        const std::string suffix = std::to_string(static_cast<unsigned>(state));

        addTest("Node/error and finish permissions state=" + suffix, [state] {
            PuzzleNode node = nodeInState(state);
            CHECK(node.smallError() == (state == State::Playing));
            CHECK(node.bigError() == (state == State::Playing));

            const bool playable = state == State::Playing;
            CHECK(node.finish(true) == playable);
            if (playable) {
                CHECK(node.status().state == State::Solved);
            }

            CHECK(!node.smallError());
            CHECK(!node.bigError());
            CHECK(!node.finish(false));
        });

        addTest("Node/reset and restart state=" + suffix, [state] {
            PuzzleNode node = nodeInState(state);
            Command command;
            // Preparing может иметь ещё не извлечённую Generate.
            node.takeCommand(command);

            CHECK(node.receive(commandFrame(Operation::Reset)));
            CHECK(node.status().state == State::Waiting);
            CHECK(node.status().round.id == 0);
            CHECK(node.status().smallErrors == 0);
            CHECK(node.status().bigErrors == 0);
            CHECK(node.status().type == PuzzleType::Simon);
            CHECK(node.receive(commandFrame(Operation::Reset)));
            CHECK(node.takeCommand(command) == (state != State::Waiting));

            beginPlaying(node, roundConfig(1));
        });

        addTest("Node/stop permissions and idempotence state=" + suffix, [state] {
            PuzzleNode node = nodeInState(state);
            Command command;
            node.takeCommand(command);

            CHECK(!node.receive(commandFrame(Operation::Stop, roundConfig(0))));
            CHECK(!node.receive(commandFrame(Operation::Stop, roundConfig(2))));

            if (state == State::Waiting) {
                CHECK(!node.receive(commandFrame(Operation::Stop)));
                return;
            }

            const bool terminal = state == State::Solved || state == State::Failed ||
                                  state == State::Stopped;
            CHECK(node.receive(commandFrame(Operation::Stop)));
            CHECK(node.status().state == (terminal ? state : State::Stopped));
            CHECK(node.receive(commandFrame(Operation::Stop)));
            CHECK(node.takeCommand(command) == !terminal);
            CHECK(!node.takeCommand(command));
        });

        addTest("Node/new generate from state=" + suffix, [state] {
            PuzzleNode node = nodeInState(state);
            Command command;
            node.takeCommand(command);
            CHECK(node.receive(commandFrame(Operation::Generate, roundConfig(2, 0, 2))));
            CHECK(node.status().state == State::Preparing);
            CHECK(node.status().round.id == 2);
            CHECK(node.status().smallErrors == 0);
            CHECK(node.status().bigErrors == 0);
        });
    }

    addTest("Node/small and big counters cross 65534 65535 without wrapping", [] {
        PuzzleNode node(PuzzleType::Simon);
        beginPlaying(node);

        for (uint32_t count = 0; count < 65534; ++count) {
            CHECK(node.smallError());
            CHECK(node.bigError());
        }
        CHECK(node.status().smallErrors == 65534);
        CHECK(node.status().bigErrors == 65534);

        CHECK(node.smallError());
        CHECK(node.bigError());
        CHECK(node.status().smallErrors == UINT16_MAX);
        CHECK(node.status().bigErrors == UINT16_MAX);

        for (int repeat = 0; repeat < 3; ++repeat) {
            CHECK(node.smallError());
            CHECK(node.bigError());
            CHECK(node.status().smallErrors == UINT16_MAX);
            CHECK(node.status().bigErrors == UINT16_MAX);
        }
    });

    addTest("Node/failed result is preserved by duplicate generate and stop", [] {
        PuzzleNode node(PuzzleType::Simon);
        beginPlaying(node);
        CHECK(node.bigError());
        CHECK(node.finish(false));
        CHECK(node.receive(commandFrame(Operation::Generate)));
        CHECK(node.receive(commandFrame(Operation::Stop)));
        CHECK(node.status().state == State::Failed);
        CHECK(node.status().bigErrors == 1);
    });
}
