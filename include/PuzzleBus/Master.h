#pragma once

#include "Protocol.h"
#include "Config.h"

namespace PuzzleBus {

// Доставка пакетов без привязки к конкретной шине.
// Реализация обязана ограничивать длительность блокирующих операций.
class Transport {
public:
    virtual ~Transport() {}

    virtual bool write(uint8_t address, const uint8_t *data, size_t size) = 0;
    virtual size_t read(uint8_t address, uint8_t *data, size_t capacity) = 0;
};

// Последний известный снимок. При потере связи status сохраняет старые данные.
struct Module {
    uint8_t address = 0;
    bool online = false;
    bool hasStatus = false;
    Status status;
};

enum class EventKind : uint8_t {
    Online,
    Offline,
    StatusReceived,
    CommandConfirmed,
    SmallErrors,
    BigErrors,
    Completed,
    RoundMismatch,
    CounterDecreased,
    IncompatibleVersion,
    TypeChanged
};

struct Event {
    EventKind kind = EventKind::StatusReceived;
    Module module;       // Копия состояния на момент события.
    uint16_t count = 0;   // Число НОВЫХ ошибок для SmallErrors / BigErrors.
};

// Вызывается синхронно из update(). Внутри обработчика нельзя менять master
// или начинать другой обмен по той же шине. Команды ставятся после update().
typedef void (*EventHandler)(const Event &event, void *context);

class PuzzleMaster {
public:
    explicit PuzzleMaster(
        Transport &transport,
        const MasterConfig &config = MasterConfig()
    );

    // Регистрирует адрес для обнаружения и опроса, но не выполняет обмен.
    bool addModule(uint8_t address);

    size_t moduleCount() const
    {
        return count_;
    }

    const Module *module(uint8_t address) const;

    void setEventHandler(EventHandler handler, void *context = nullptr);
    bool configure(const MasterConfig &config);

    // Опрашивает один адрес за вызов. now — время в миллисекундах.
    // Вызывать часто из loop(); ожидание периода не блокирует приложение.
    void update(uint32_t now);

    // Ставят команду в ожидание. true означает постановку, а не доставку.
    // Неотправленная команда заменяется новой. Уже отправленный Generate
    // с неизвестным исходом сначала должен быть замечен в ответе.
    bool start(uint8_t address, const RoundConfig &round);
    bool stop(uint8_t address);
    bool reset(uint8_t address);

    bool commandPending(uint8_t address) const;

    // Прекращает повторы; уже полученную ведомой команду не отменяет.
    void cancelCommand(uint8_t address);

private:
    struct Slot {
        Module module;

        // Команда повторяется при опросах до подтверждения состоянием.
        Frame command;
        bool pending = false;
        bool attempted = false;
        Operation afterGenerate = Operation::Status;
        bool requestedAttempted = false;

        // Последний заказанный раунд отдельно от фактически наблюдаемого.
        RoundConfig requested;

        uint8_t failures = 0;
        bool incompatible = false;

        // Учёт событий приложения отдельно от последнего ответа ведомой.
        RoundConfig tracked;
        uint16_t small = 0;
        uint16_t big = 0;
        bool completed = false;
        bool countersDecreased = false;
    };

    Transport &transport_;
    MasterConfig config_;
    Slot slots_[MAX_MODULES];

    // Курсор внутри обхода и время начала последнего обхода.
    size_t count_ = 0;
    size_t next_ = 0;
    uint32_t sweepAt_ = 0;
    bool begun_ = false;

    EventHandler handler_ = nullptr;
    void *context_ = nullptr;

    Slot *find(uint8_t address);
    const Slot *find(uint8_t address) const;

    void emit(EventKind kind, const Slot &slot, uint16_t count = 0);
    void poll(Slot &slot);
    void accept(Slot &slot, const Status &status);

    void clearTracking(Slot &slot);
    void trackRound(Slot &slot, const RoundConfig &round);
    void queueStop(Slot &slot, uint64_t round);
    void queueReset(Slot &slot);
    void confirmCommand(Slot &slot, const Status &status);
    void processGameStatus(Slot &slot, const Status &previous, bool hadStatus);
};

} // namespace PuzzleBus
