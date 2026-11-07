#include "Fixtures.h"

namespace {

struct IntegrationFixture {
    NodeTransport transport;
    EventLog log;
    PuzzleMaster master;

    IntegrationFixture() : master(transport, fastConfig())
    {
        CHECK(master.addModule(0x11));
        master.setEventHandler(EventLog::receive, &log);
        master.update(0);
        CHECK(master.module(0x11)->online);
        log.clear();
    }

    void start(uint64_t id = 1)
    {
        CHECK(master.start(0x11, roundConfig(id)));
        master.update(0);
        CHECK(transport.node.status().state == State::Playing);
        CHECK(!master.commandPending(0x11));
        log.clear();
    }

    void settle(unsigned attempts = 5)
    {
        for (unsigned attempt = 0; attempt < attempts; ++attempt) {
            master.update(0);
        }
    }
};

} // namespace

void registerIntegrationTests()
{
    for (bool solved : {false, true}) {
        addTest(std::string("Integration/round lifecycle result=") +
                (solved ? "solved" : "failed"), [solved] {
            IntegrationFixture fixture;
            fixture.start();
            CHECK(fixture.transport.node.smallError());
            CHECK(fixture.transport.node.bigError());
            CHECK(fixture.transport.node.finish(solved));
            fixture.settle();
            CHECK(fixture.log.errors(EventKind::SmallErrors) == 1);
            CHECK(fixture.log.errors(EventKind::BigErrors) == 1);
            CHECK(fixture.log.count(EventKind::Completed) == 1);
            CHECK(fixture.master.module(0x11)->status.state ==
                  (solved ? State::Solved : State::Failed));

            CHECK(fixture.master.reset(0x11));
            fixture.settle();
            CHECK(fixture.transport.node.status().state == State::Waiting);
            CHECK(!fixture.master.commandPending(0x11));
            fixture.start(2);
        });
    }

    addTest("Integration/lost generate is retried and creates exactly one game", [] {
        IntegrationFixture fixture;
        fixture.transport.loseWrite = true;
        CHECK(fixture.master.start(0x11, roundConfig()));
        fixture.settle(3);
        CHECK(fixture.master.commandPending(0x11));
        CHECK(fixture.transport.generated == 0);

        fixture.transport.loseWrite = false;
        fixture.settle(3);
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.generated == 1);
    });

    addTest("Integration/lost replies after delivered generate preserve progress", [] {
        IntegrationFixture fixture;
        fixture.transport.loseRead = true;
        CHECK(fixture.master.start(0x11, roundConfig()));
        fixture.master.update(0);
        CHECK(fixture.transport.generated == 1);
        CHECK(fixture.transport.node.smallError());
        fixture.settle(4);
        CHECK(!fixture.master.module(0x11)->online);

        fixture.transport.loseRead = false;
        fixture.settle(4);
        CHECK(fixture.master.module(0x11)->online);
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.generated == 1);
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 1);
    });

    addTest("Integration/delayed publication causes harmless duplicate commands", [] {
        IntegrationFixture fixture;
        fixture.transport.refreshOnRead = false;
        CHECK(fixture.master.start(0x11, roundConfig()));
        fixture.settle(4);
        CHECK(fixture.transport.generated == 1);
        CHECK(fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.smallError());

        fixture.transport.refreshOnRead = true;
        fixture.settle(3);
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.generated == 1);
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 1);
    });

    addTest("Integration/preparation needs explicit ready before confirmation", [] {
        IntegrationFixture fixture;
        fixture.transport.autoReady = false;
        CHECK(fixture.master.start(0x11, roundConfig()));
        fixture.settle(3);
        CHECK(fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.status().state == State::Preparing);
        CHECK(!fixture.transport.node.smallError());
        CHECK(fixture.transport.node.ready());
        fixture.master.update(0);
        CHECK(!fixture.master.commandPending(0x11));
    });

    addTest("Integration/stop after acknowledged generation reaches stopped state", [] {
        IntegrationFixture fixture;
        fixture.start();
        CHECK(fixture.master.stop(0x11));
        fixture.settle();
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.status().state == State::Stopped);
        CHECK(!fixture.transport.node.smallError());
    });

    addTest("Integration/cancel after delivery cannot undo an executed command", [] {
        IntegrationFixture fixture;
        fixture.transport.refreshOnRead = false;
        CHECK(fixture.master.start(0x11, roundConfig()));
        fixture.master.update(0);
        CHECK(fixture.transport.generated == 1);
        fixture.master.cancelCommand(0x11);
        fixture.transport.refreshOnRead = true;
        fixture.settle();
        CHECK(fixture.transport.node.status().state == State::Playing);
        CHECK(!fixture.master.commandPending(0x11));
    });

    addTest("Integration/disconnect preserves counts and detects reboot without replay", [] {
        IntegrationFixture fixture;
        fixture.start();
        CHECK(fixture.transport.node.smallError());
        fixture.master.update(0);
        fixture.transport.connected = false;
        fixture.settle();
        CHECK(!fixture.master.module(0x11)->online);
        fixture.transport.connected = true;
        fixture.settle();
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 1);

        const size_t writes = fixture.transport.writes;
        fixture.transport.node = PuzzleNode(PuzzleType::Simon);
        fixture.settle();
        CHECK(fixture.log.count(EventKind::RoundMismatch) == 1);
        CHECK(fixture.transport.writes == writes);
        CHECK(fixture.transport.node.status().state == State::Waiting);
    });

    addTest("Integration/old round errors remain tracked while new writes are lost", [] {
        IntegrationFixture fixture;
        fixture.start(1);
        fixture.transport.loseWrite = true;
        CHECK(fixture.master.start(0x11, roundConfig(2)));
        CHECK(fixture.transport.node.smallError());
        fixture.master.update(0);
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 1);
        CHECK(fixture.master.commandPending(0x11));
        fixture.transport.loseWrite = false;
        fixture.settle();
        CHECK(fixture.transport.node.status().round.id == 2);
        CHECK(fixture.transport.node.smallError());
        fixture.settle();
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 2);
    });

    addTest("Integration/stop after attempted lost write eventually settles", [] {
        IntegrationFixture fixture;
        fixture.start();
        fixture.transport.loseWrite = true;
        CHECK(fixture.master.start(0x11, roundConfig(2)));
        fixture.master.update(0);
        CHECK(fixture.master.stop(0x11));
        fixture.transport.loseWrite = false;
        fixture.settle(10);
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.status().state == State::Stopped);
    });

    addTest("Integration/stop preparing round does not require game ready", [] {
        IntegrationFixture fixture;
        fixture.transport.autoReady = false;
        CHECK(fixture.master.start(0x11, roundConfig()));
        fixture.master.update(0);
        CHECK(fixture.transport.node.status().state == State::Preparing);
        CHECK(fixture.master.stop(0x11));
        fixture.settle();
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.status().state == State::Stopped);
    });

    addTest("Integration/cancel delivered round still observes later errors", [] {
        IntegrationFixture fixture;
        fixture.start();
        fixture.transport.refreshOnRead = false;
        CHECK(fixture.master.start(0x11, roundConfig(2)));
        fixture.master.update(0);
        fixture.master.cancelCommand(0x11);
        CHECK(!fixture.master.start(0x11, roundConfig(2, 9999)));
        CHECK(fixture.transport.node.smallError());
        fixture.transport.refreshOnRead = true;
        fixture.settle();
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 1);
        CHECK(fixture.master.module(0x11)->status.round.id == 2);
    });

    addTest("Integration/repeated start preserves knowledge of an in-flight write", [] {
        IntegrationFixture fixture;
        fixture.start();
        fixture.transport.refreshOnRead = false;
        CHECK(fixture.master.start(0x11, roundConfig(2)));
        fixture.master.update(0);
        CHECK(fixture.master.start(0x11, roundConfig(2)));
        CHECK(fixture.master.stop(0x11));
        fixture.transport.refreshOnRead = true;
        fixture.settle();
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.status().state == State::Stopped);
    });

    addTest("Integration/cancel then stop still settles a delivered unseen round", [] {
        IntegrationFixture fixture;
        fixture.start();
        fixture.transport.refreshOnRead = false;
        CHECK(fixture.master.start(0x11, roundConfig(2)));
        fixture.master.update(0);
        fixture.master.cancelCommand(0x11);
        CHECK(!fixture.master.start(0x11, roundConfig(3)));
        CHECK(fixture.master.stop(0x11));
        fixture.transport.refreshOnRead = true;
        fixture.settle();
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.status().state == State::Stopped);
        CHECK(fixture.master.start(0x11, roundConfig(3)));
    });

    addTest("Integration/requeue same delivered round after cancel is safe to stop", [] {
        IntegrationFixture fixture;
        fixture.start();
        fixture.transport.refreshOnRead = false;
        CHECK(fixture.master.start(0x11, roundConfig(2)));
        fixture.master.update(0);
        fixture.master.cancelCommand(0x11);
        CHECK(fixture.master.start(0x11, roundConfig(2)));
        CHECK(fixture.master.stop(0x11));
        fixture.transport.refreshOnRead = true;
        fixture.settle();
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.status().state == State::Stopped);
    });

    addTest("Integration/reset behind delivered generate waits past a stale waiting reply", [] {
        IntegrationFixture fixture;
        fixture.transport.refreshOnRead = false;
        CHECK(fixture.master.start(0x11, roundConfig()));
        fixture.master.update(0);
        CHECK(fixture.master.reset(0x11));
        fixture.master.update(0);
        CHECK(fixture.master.commandPending(0x11));
        fixture.transport.refreshOnRead = true;
        fixture.settle();
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.status().state == State::Waiting);
        CHECK(fixture.master.start(0x11, roundConfig(1)));
    });

    addTest("Integration/cancel delivered reset allows a fresh smaller round", [] {
        IntegrationFixture fixture;
        fixture.start(5);
        fixture.transport.refreshOnRead = false;
        CHECK(fixture.master.reset(0x11));
        fixture.master.update(0);
        fixture.master.cancelCommand(0x11);
        fixture.transport.refreshOnRead = true;
        fixture.settle();
        // Повтор Reset подтверждает нулевое состояние и очищает историю номеров.
        CHECK(fixture.master.reset(0x11));
        fixture.settle();
        CHECK(fixture.master.start(0x11, roundConfig(1)));
    });

    addTest("Integration/reset can stop an observed Preparing generation", [] {
        IntegrationFixture fixture;
        fixture.transport.autoReady = false;
        CHECK(fixture.master.start(0x11, roundConfig()));
        fixture.master.update(0);
        CHECK(fixture.master.reset(0x11));
        fixture.settle();
        CHECK(fixture.transport.node.status().state == State::Waiting);
        CHECK(!fixture.master.commandPending(0x11));
    });

    addTest("Integration/reset replaces an unsent generation without running it", [] {
        IntegrationFixture fixture;
        CHECK(fixture.master.start(0x11, roundConfig(5)));
        CHECK(fixture.master.reset(0x11));
        fixture.settle();
        CHECK(fixture.transport.generated == 0);
        CHECK(fixture.transport.node.status().state == State::Waiting);
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.master.start(0x11, roundConfig(1)));
    });

    addTest("Integration/REGRESSION stop before generate transmission settles", [] {
        IntegrationFixture fixture;
        CHECK(fixture.master.start(0x11, roundConfig()));
        CHECK(fixture.master.stop(0x11));
        fixture.settle(10);
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.status().state != State::Playing);
    });

    addTest("Integration/REGRESSION stopping a queued replacement stops the old game", [] {
        IntegrationFixture fixture;
        fixture.start(1);
        CHECK(fixture.master.start(0x11, roundConfig(2)));
        CHECK(fixture.master.stop(0x11));
        fixture.settle(10);
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.status().state != State::Playing);
    });

    addTest("Integration/stop delivered generate even while published snapshot is old", [] {
        IntegrationFixture fixture;
        fixture.transport.refreshOnRead = false;
        CHECK(fixture.master.start(0x11, roundConfig()));
        fixture.master.update(0);
        CHECK(fixture.transport.node.status().state == State::Playing);
        CHECK(fixture.master.stop(0x11));
        fixture.master.update(0);
        fixture.transport.refreshOnRead = true;
        fixture.settle();
        CHECK(!fixture.master.commandPending(0x11));
        CHECK(fixture.transport.node.status().state == State::Stopped);
    });

    addTest("Integration/REGRESSION cancel unsent replacement preserves active round", [] {
        IntegrationFixture fixture;
        fixture.start(1);
        CHECK(fixture.master.start(0x11, roundConfig(2)));
        fixture.master.cancelCommand(0x11);

        CHECK(fixture.transport.node.smallError());
        CHECK(fixture.transport.node.finish(true));
        fixture.settle();
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 1);
        CHECK(fixture.log.count(EventKind::Completed) == 1);
    });
}
