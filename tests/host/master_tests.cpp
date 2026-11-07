#include "Fixtures.h"

void registerMasterTests()
{
    addTest("Config/master defaults come from the shared configuration header", [] {
        const MasterConfig config;
        CHECK(config.pollIntervalMs == Defaults::POLL_INTERVAL_MS);
        CHECK(config.failuresBeforeOffline == Defaults::FAILURES_BEFORE_OFFLINE);
        CHECK(Defaults::POLL_INTERVAL_MS <= 0x7FFFFFFFu);
        CHECK(Defaults::FAILURES_BEFORE_OFFLINE > 0);
    });

    addTest("Master/empty master and unknown address operations", [] {
        ScriptedTransport transport;
        PuzzleMaster master(transport);
        master.update(0);
        CHECK(transport.reads.empty());
        CHECK(master.moduleCount() == 0);
        CHECK(master.module(0x11) == nullptr);
        const PuzzleMaster &readOnly = master;
        CHECK(readOnly.module(0x11) == nullptr);
        CHECK(!master.start(0x11, roundConfig()));
        CHECK(!master.stop(0x11));
        CHECK(!master.reset(0x11));
        CHECK(!master.commandPending(0x11));
        master.cancelCommand(0x11);
    });

    addTest("Master/all 256 I2C address values", [] {
        for (unsigned address = 0; address <= UINT8_MAX; ++address) {
            ScriptedTransport transport;
            PuzzleMaster master(transport);
            const bool valid = address >= 0x08 && address <= 0x77;
            CHECK(master.addModule(uint8_t(address)) == valid);
            CHECK(master.moduleCount() == size_t(valid));
        }
    });

    addTest("Master/eight slots ninth rejected duplicate rejected", [] {
        ScriptedTransport transport;
        PuzzleMaster master(transport, fastConfig());
        for (uint8_t index = 0; index < MAX_MODULES; ++index) {
            CHECK(master.addModule(uint8_t(0x10 + index)));
            CHECK(master.moduleCount() == size_t(index + 1));
        }
        CHECK(!master.addModule(0x10));
        CHECK(!master.addModule(0x30));
        CHECK(master.moduleCount() == MAX_MODULES);
        for (size_t index = 0; index < MAX_MODULES; ++index) {
            master.update(0);
        }
        CHECK(transport.reads == std::vector<uint8_t>({0x10, 0x11, 0x12, 0x13,
                                                     0x14, 0x15, 0x16, 0x17}));
    });

    addTest("Master/registered but offline address cannot receive commands", [] {
        ScriptedTransport transport;
        PuzzleMaster master(transport);
        CHECK(master.addModule(0x11));
        CHECK(!master.module(0x11)->online);
        CHECK(!master.module(0x11)->hasStatus);
        CHECK(!master.start(0x11, roundConfig()));
        CHECK(!master.stop(0x11));
        CHECK(!master.reset(0x11));
    });

    addTest("Master/poll boundary zero one and default fifty milliseconds", [] {
        for (uint32_t interval : {0u, 1u, 50u, 0x7FFFFFFFu}) {
            ScriptedTransport transport;
            MasterConfig config;
            config.pollIntervalMs = interval;
            PuzzleMaster master(transport, config);
            CHECK(master.addModule(0x11));
            master.update(100);
            CHECK(transport.reads.size() == 1);

            if (interval != 0) {
                master.update(100 + interval - 1);
                CHECK(transport.reads.size() == 1);
            }

            master.update(100 + interval);
            CHECK(transport.reads.size() == 2);
        }
    });

    addTest("Master/poll interval applies to whole sweep not individual addresses", [] {
        ScriptedTransport transport;
        MasterConfig config;
        config.pollIntervalMs = 50;
        PuzzleMaster master(transport, config);
        CHECK(master.addModule(0x11));
        CHECK(master.addModule(0x12));
        master.update(0);
        master.update(1);
        CHECK(transport.reads.size() == 2);
        master.update(49);
        CHECK(transport.reads.size() == 2);
        master.update(50);
        master.update(51);
        CHECK(transport.reads.size() == 4);
    });

    addTest("Master/slow sweep and millis wraparound", [] {
        ScriptedTransport transport;
        MasterConfig config;
        config.pollIntervalMs = 50;
        PuzzleMaster master(transport, config);
        CHECK(master.addModule(0x11));
        CHECK(master.addModule(0x12));
        master.update(0);
        master.update(200);
        master.update(201);
        CHECK(transport.reads.size() == 3);

        ScriptedTransport wrappingTransport;
        PuzzleMaster wrapping(wrappingTransport, config);
        CHECK(wrapping.addModule(0x11));
        wrapping.update(0xFFFFFFF0u);
        wrapping.update(33);
        CHECK(wrappingTransport.reads.size() == 1);
        wrapping.update(34);
        CHECK(wrappingTransport.reads.size() == 2);
    });

    addTest("Master/configure rejects invalid boundaries without replacing settings", [] {
        ScriptedTransport transport;
        MasterConfig config;
        config.pollIntervalMs = 1;
        PuzzleMaster master(transport, config);
        CHECK(master.addModule(0x11));

        for (uint32_t invalid : {0x80000000u, UINT32_MAX}) {
            config.pollIntervalMs = invalid;
            CHECK(!master.configure(config));
        }
        config.pollIntervalMs = 0;
        config.failuresBeforeOffline = 0;
        CHECK(!master.configure(config));

        master.update(0);
        master.update(0);
        CHECK(transport.reads.size() == 1);
        master.update(1);
        CHECK(transport.reads.size() == 2);
        config.failuresBeforeOffline = UINT8_MAX;
        CHECK(master.configure(config));
        master.update(1);
        CHECK(transport.reads.size() == 3);
    });

    addTest("Master/invalid constructor config falls back to defaults", [] {
        ScriptedTransport transport;
        MasterConfig invalid;
        invalid.failuresBeforeOffline = 0;
        invalid.pollIntervalMs = UINT32_MAX;
        PuzzleMaster master(transport, invalid);
        CHECK(master.addModule(0x11));
        master.update(0);
        if (Defaults::POLL_INTERVAL_MS > 0) {
            master.update(Defaults::POLL_INTERVAL_MS - 1);
            CHECK(transport.reads.size() == 1);
        }
        master.update(Defaults::POLL_INTERVAL_MS);
        CHECK(transport.reads.size() == 2);
    });

    addTest("Master/online once snapshots copied and callback can be removed", [] {
        MasterFixture fixture;
        fixture.observe(playingStatus());
        CHECK(fixture.log.count(EventKind::Online) == 0);
        CHECK(fixture.log.count(EventKind::StatusReceived) == 1);

        const Event saved = fixture.log.events.back();
        Status changed = playingStatus();
        changed.smallErrors = 99;
        fixture.observe(changed);
        CHECK(saved.module.status.smallErrors == 0);
        CHECK(fixture.master.module(fixture.address)->status.smallErrors == 99);

        const size_t count = fixture.log.events.size();
        fixture.master.setEventHandler(nullptr);
        fixture.observe(changed);
        CHECK(fixture.log.events.size() == count);
    });

    for (uint8_t threshold : {uint8_t(1), uint8_t(3), uint8_t(UINT8_MAX)}) {
        addTest("Master/offline threshold and recovery n=" + std::to_string(threshold), [threshold] {
            MasterFixture fixture;
            CHECK(fixture.master.configure(fastConfig(threshold)));
            fixture.transport.replies.clear();

            for (unsigned failure = 1; failure < threshold; ++failure) {
                fixture.master.update(0);
                CHECK(fixture.master.module(fixture.address)->online);
            }
            fixture.master.update(0);
            CHECK(!fixture.master.module(fixture.address)->online);
            CHECK(fixture.master.module(fixture.address)->hasStatus);
            CHECK(fixture.log.count(EventKind::Offline) == 1);

            for (unsigned repeat = 0; repeat < 300; ++repeat) {
                fixture.master.update(0);
            }
            CHECK(fixture.log.count(EventKind::Offline) == 1);
            fixture.observe(playingStatus());
            CHECK(fixture.master.module(fixture.address)->online);
            CHECK(fixture.log.count(EventKind::Online) == 1);
        });
    }

    addTest("Master/successful read resets consecutive failure count", [] {
        MasterFixture fixture;
        fixture.transport.replies.clear();
        fixture.master.update(0);
        fixture.master.update(0);
        fixture.observe(playingStatus());
        fixture.transport.replies.clear();
        fixture.master.update(0);
        fixture.master.update(0);
        CHECK(fixture.master.module(fixture.address)->online);
        fixture.master.update(0);
        CHECK(!fixture.master.module(fixture.address)->online);
    });

    addTest("Master/invalid packets wrong operation and future version are not online", [] {
        MasterFixture fixture;
        CHECK(fixture.master.configure(fastConfig(1)));
        auto packet = statusPacket(playingStatus());
        packet[0] = 0;
        fixture.transport.replies[fixture.address] = {packet.begin(), packet.end()};
        fixture.master.update(0);
        CHECK(!fixture.master.module(fixture.address)->online);

        packet = packetFor(commandFrame(Operation::Generate));
        fixture.transport.replies[fixture.address] = {packet.begin(), packet.end()};
        fixture.master.update(0);
        CHECK(!fixture.master.module(fixture.address)->online);

        packet = statusPacket(playingStatus());
        packet[1] = 2;
        repairCrc(packet);
        fixture.transport.replies[fixture.address] = {packet.begin(), packet.end()};
        fixture.master.update(0);
        fixture.master.update(0);
        CHECK(fixture.log.count(EventKind::IncompatibleVersion) == 1);
        CHECK(!fixture.master.module(fixture.address)->online);

        fixture.observe(playingStatus());
        CHECK(fixture.master.module(fixture.address)->online);
        fixture.transport.replies[fixture.address] = {packet.begin(), packet.end()};
        fixture.master.update(0);
        CHECK(fixture.log.count(EventKind::IncompatibleVersion) == 2);
    });

    addTest("Master/start validates IDs seeds difficulties and repeated parameters", [] {
        MasterFixture fixture;
        for (const RoundConfig &invalid : {roundConfig(0), roundConfig(1, 10000),
                                           roundConfig(1, 1, 3)}) {
            CHECK(!fixture.master.start(fixture.address, invalid));
        }

        fixture.track(2);
        CHECK(!fixture.master.start(fixture.address, roundConfig(1)));
        CHECK(!fixture.master.start(fixture.address, roundConfig(2, 0)));
        CHECK(!fixture.master.start(fixture.address, roundConfig(2, 1234, 2)));
        CHECK(fixture.master.start(fixture.address, roundConfig(2)));
        CHECK(fixture.master.start(fixture.address, roundConfig(UINT64_MAX, 9999, 2)));
        CHECK(!fixture.master.start(fixture.address, roundConfig(UINT64_MAX, 9998, 2)));
        CHECK(!fixture.master.start(fixture.address, roundConfig(3)));
    });

    addTest("Master/conflicting reported config cannot replace tracked parameters", [] {
        MasterFixture fixture;
        fixture.track();
        Status conflict = playingStatus();
        conflict.round.seed = 0;
        fixture.observe(conflict);
        CHECK(!fixture.master.start(fixture.address, roundConfig(1, 0)));
    });

    addTest("Master/generate waits for correct config and completed preparation", [] {
        MasterFixture fixture;
        CHECK(fixture.master.start(fixture.address, roundConfig()));

        Status status = playingStatus();
        status.state = State::Preparing;
        fixture.observe(status);
        CHECK(fixture.master.commandPending(fixture.address));

        status.state = State::Playing;
        status.round.seed = 0;
        fixture.observe(status);
        CHECK(fixture.master.commandPending(fixture.address));

        fixture.observe(playingStatus());
        CHECK(!fixture.master.commandPending(fixture.address));
        CHECK(fixture.log.count(EventKind::CommandConfirmed) == 1);
        fixture.observe(playingStatus());
        CHECK(fixture.log.count(EventKind::CommandConfirmed) == 1);
    });

    addTest("Master/write failures retry without inventing an acknowledgement", [] {
        MasterFixture fixture;
        fixture.transport.writeResult = false;
        CHECK(fixture.master.start(fixture.address, roundConfig()));
        fixture.master.update(0);
        fixture.master.update(0);
        CHECK(fixture.transport.writes.size() == 2);
        CHECK(fixture.master.commandPending(fixture.address));
        CHECK(fixture.master.module(fixture.address)->online);
        fixture.observe(playingStatus());
        CHECK(!fixture.master.commandPending(fixture.address));
    });

    addTest("Master/cancel prevents further transmission", [] {
        MasterFixture fixture;
        CHECK(fixture.master.start(fixture.address, roundConfig()));
        fixture.master.cancelCommand(fixture.address);
        CHECK(!fixture.master.commandPending(fixture.address));
        fixture.master.update(0);
        CHECK(fixture.transport.writes.empty());
    });

    addTest("Master/stop rejects waiting and confirms only matching round", [] {
        MasterFixture fixture;
        CHECK(!fixture.master.stop(fixture.address));
        fixture.track();
        CHECK(fixture.master.stop(fixture.address));

        Status status = playingStatus(2);
        status.state = State::Stopped;
        fixture.observe(status);
        CHECK(fixture.master.commandPending(fixture.address));
        status = playingStatus();
        fixture.observe(status);
        CHECK(fixture.master.commandPending(fixture.address));
        status.state = State::Stopped;
        fixture.observe(status);
        CHECK(!fixture.master.commandPending(fixture.address));
    });

    for (State state : {State::Solved, State::Failed}) {
        addTest("Master/stop accepts existing result state=" +
                std::to_string(static_cast<unsigned>(state)), [state] {
            MasterFixture fixture;
            fixture.track();
            CHECK(fixture.master.stop(fixture.address));
            Status status = playingStatus();
            status.state = state;
            fixture.observe(status);
            CHECK(!fixture.master.commandPending(fixture.address));
        });
    }

    addTest("Master/reset acknowledgement clears history and allows smaller ID", [] {
        MasterFixture fixture;
        fixture.track(50);
        CHECK(fixture.master.reset(fixture.address));
        fixture.observe(playingStatus(50));
        CHECK(fixture.master.commandPending(fixture.address));
        Status waiting;
        waiting.type = PuzzleType::Simon;
        fixture.observe(waiting);
        CHECK(!fixture.master.commandPending(fixture.address));
        CHECK(fixture.master.start(fixture.address, roundConfig(1)));
    });

    addTest("Master/error deltas boundaries deduplication and completion event order", [] {
        MasterFixture fixture;
        fixture.track();
        Status status = playingStatus();
        status.smallErrors = 65534;
        status.bigErrors = 65534;
        fixture.observe(status);
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 65534);
        CHECK(fixture.log.errors(EventKind::BigErrors) == 65534);

        status.smallErrors = UINT16_MAX;
        status.bigErrors = UINT16_MAX;
        status.state = State::Failed;
        fixture.log.clear();
        fixture.observe(status);
        CHECK(fixture.log.events.size() == 4);
        CHECK(fixture.log.events[0].kind == EventKind::SmallErrors);
        CHECK(fixture.log.events[0].count == 1);
        CHECK(fixture.log.events[1].kind == EventKind::BigErrors);
        CHECK(fixture.log.events[1].count == 1);
        CHECK(fixture.log.events[2].kind == EventKind::Completed);
        CHECK(fixture.log.events[2].module.status.state == State::Failed);
        CHECK(fixture.log.events[3].kind == EventKind::StatusReceived);

        fixture.log.clear();
        fixture.observe(status);
        CHECK(fixture.log.count(EventKind::SmallErrors) == 0);
        CHECK(fixture.log.count(EventKind::BigErrors) == 0);
        CHECK(fixture.log.count(EventKind::Completed) == 0);
    });

    addTest("Master/counter decrease notification high water marks and recovery", [] {
        MasterFixture fixture;
        fixture.track();
        Status status = playingStatus();
        status.smallErrors = 10;
        status.bigErrors = 5;
        fixture.observe(status);
        fixture.log.clear();

        status.smallErrors = 0;
        status.bigErrors = 0;
        fixture.observe(status);
        fixture.observe(status);
        CHECK(fixture.log.count(EventKind::CounterDecreased) == 1);
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 0);

        status.smallErrors = 11;
        status.bigErrors = 6;
        fixture.observe(status);
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 1);
        CHECK(fixture.log.errors(EventKind::BigErrors) == 1);

        status.smallErrors = 0;
        fixture.observe(status);
        CHECK(fixture.log.count(EventKind::CounterDecreased) == 2);
    });

    addTest("Master/untracked snapshots do not produce game events", [] {
        MasterFixture fixture;
        Status status = playingStatus();
        status.smallErrors = 10;
        status.bigErrors = 5;
        status.state = State::Solved;
        fixture.observe(status);
        CHECK(fixture.log.count(EventKind::SmallErrors) == 0);
        CHECK(fixture.log.count(EventKind::BigErrors) == 0);
        CHECK(fixture.log.count(EventKind::Completed) == 0);
    });

    addTest("Master/repeated start and reconnect preserve error and result deduplication", [] {
        MasterFixture fixture;
        fixture.track();
        Status status = playingStatus();
        status.smallErrors = 4;
        status.state = State::Solved;
        fixture.observe(status);
        CHECK(fixture.master.start(fixture.address, roundConfig()));
        fixture.observe(status);
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 4);
        CHECK(fixture.log.count(EventKind::Completed) == 1);

        fixture.transport.replies.clear();
        for (int repeat = 0; repeat < 3; ++repeat) {
            fixture.master.update(0);
        }
        fixture.observe(status);
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 4);
        CHECK(fixture.log.count(EventKind::Completed) == 1);

        CHECK(fixture.master.start(fixture.address, roundConfig(2)));
        status = playingStatus(2);
        status.smallErrors = 1;
        status.state = State::Solved;
        fixture.observe(status);
        CHECK(fixture.log.errors(EventKind::SmallErrors) == 5);
        CHECK(fixture.log.count(EventKind::Completed) == 2);
    });

    addTest("Master/wrong round and reboot are reported once per transition", [] {
        MasterFixture fixture;
        fixture.track(5);
        Status old = playingStatus(4);
        old.smallErrors = 100;
        old.state = State::Solved;
        fixture.observe(old);
        fixture.observe(old);
        CHECK(fixture.log.count(EventKind::RoundMismatch) == 1);
        CHECK(fixture.log.count(EventKind::SmallErrors) == 0);
        CHECK(fixture.log.count(EventKind::Completed) == 0);

        Status rebooted;
        rebooted.type = PuzzleType::Simon;
        fixture.observe(rebooted);
        fixture.observe(rebooted);
        CHECK(fixture.log.count(EventKind::RoundMismatch) == 2);
        CHECK(fixture.transport.writes.size() == 1);
    });

    addTest("Master/type change cancels pending command and tracking", [] {
        MasterFixture fixture;
        fixture.track();
        CHECK(fixture.master.start(fixture.address, roundConfig(2)));
        Status replacement = playingStatus(2);
        replacement.type = PuzzleType::Labyrinth;
        replacement.smallErrors = 10;
        replacement.state = State::Solved;
        fixture.observe(replacement);
        CHECK(!fixture.master.commandPending(fixture.address));
        CHECK(fixture.log.count(EventKind::TypeChanged) == 1);
        CHECK(fixture.log.count(EventKind::Completed) == 0);
        CHECK(fixture.log.count(EventKind::SmallErrors) == 0);
        fixture.observe(replacement);
        CHECK(fixture.log.count(EventKind::TypeChanged) == 1);
    });

    addTest("Master/eight addresses isolate counters and completion events", [] {
        ScriptedTransport transport;
        PuzzleMaster master(transport, fastConfig());
        EventLog log;
        master.setEventHandler(EventLog::receive, &log);

        for (uint8_t index = 0; index < MAX_MODULES; ++index) {
            const uint8_t address = uint8_t(0x10 + index);
            CHECK(master.addModule(address));
            Status waiting;
            waiting.type = PuzzleType::Simon;
            transport.reply(address, waiting);
        }
        for (size_t index = 0; index < MAX_MODULES; ++index) {
            master.update(0);
        }

        for (uint8_t index = 0; index < MAX_MODULES; ++index) {
            const uint8_t address = uint8_t(0x10 + index);
            CHECK(master.start(address, roundConfig(index + 1)));
            Status status = playingStatus(index + 1);
            status.smallErrors = index + 1;
            status.state = State::Solved;
            transport.reply(address, status);
        }

        log.clear();
        for (size_t index = 0; index < MAX_MODULES * 2; ++index) {
            master.update(0);
        }
        CHECK(log.count(EventKind::Completed) == MAX_MODULES);
        CHECK(log.errors(EventKind::SmallErrors) == 36);
        CHECK(log.count(EventKind::SmallErrors) == MAX_MODULES);
    });
}
