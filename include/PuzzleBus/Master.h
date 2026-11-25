#pragma once

#include "Protocol.h"
#include "Config.h"

namespace PuzzleBus {

// Доставка пакетов без привязки к конкретной шине.
// Реализация обязана ограничивать длительность блокирующих операций.
class Transport {
public:
    virtual ~Transport() {}

    // Отправить байты по адресу; успех передачи ещё не означает выполнение команды.
    virtual bool write(uint8_t address, const uint8_t *data, size_t size) = 0;
    // Прочитать ответ в data; вернуть число прочитанных байтов, 0 при ошибке.
    virtual size_t read(uint8_t address, uint8_t *data, size_t capacity) = 0;
};

// Последний известный снимок. При потере связи status сохраняет старые данные.
struct Module {
    uint8_t address = 0;     // Адрес конкретной платы на шине.
    bool online = false;    // Отвечает ли модуль по результатам последних опросов.
    bool hasStatus = false; // Был ли хотя бы один корректный ответ.
    Status status;          // Последний корректный ответ, даже если связь потеряна.
};

// События для приложения мастера; сами по себе время и штрафы не изменяют.
enum class EventKind : uint8_t {
    Online,              // Модуль впервые ответил или восстановил связь.
    Offline,             // Достигнут порог неудачных опросов подряд.
    StatusReceived,      // Принят очередной корректный статус.
    CommandConfirmed,    // В статусе обнаружен результат ожидающей команды.
    SmallErrors,         // Увеличился счётчик маленьких ошибок.
    BigErrors,           // Увеличился счётчик больших ошибок.
    Completed,           // Впервые получен итог Solved или Failed данного раунда.
    RoundMismatch,       // Модуль отвечает о другом раунде.
    CounterDecreased,     // Счётчик стал меньше уже учтённого значения.
    IncompatibleVersion, // Ответ имеет неподдерживаемую версию формата.
    TypeChanged          // По тому же адресу ответил другой тип головоломки.
};

// Данные одного уведомления обработчику приложения.
struct Event {
    EventKind kind = EventKind::StatusReceived;
    Module module;       // Копия состояния на момент события.
    uint16_t count = 0;   // Число НОВЫХ ошибок для SmallErrors / BigErrors.
};

// Вызывается синхронно из update(). Внутри обработчика нельзя менять master
// или начинать другой обмен по той же шине. Команды ставятся после update().
typedef void (*EventHandler)(const Event &event, void *context);

// По очереди опрашивает модули, повторяет команды и выделяет события из статусов.
class PuzzleMaster {
public:
    // Использует переданный транспорт; сам шину не создаёт и не освобождает.
    explicit PuzzleMaster(
        Transport &transport,
        const MasterConfig &config = MasterConfig()
    );

    // Регистрирует адрес для обнаружения и опроса, но не выполняет обмен.
    bool addModule(uint8_t address);

    // Сколько адресов зарегистрировано, включая временно отключённые.
    size_t moduleCount() const
    {
        return count_;
    }

    // Последние данные адреса; nullptr, если адрес не зарегистрирован.
    const Module *module(uint8_t address) const;

    // handler получает события; context передаётся ему без изменений.
    void setEventHandler(EventHandler handler, void *context = nullptr);
    // Применяет допустимые настройки; при false прежние настройки сохраняются.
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

    // Осталась ли команда, которую нужно отправлять до подтверждения.
    bool commandPending(uint8_t address) const;

    // Прекращает повторы; уже полученную ведомой команду не отменяет.
    void cancelCommand(uint8_t address);

private:
    // Внутренняя запись одного адреса: ответ, команда и история уже выданных событий.
    struct Slot {
        Module module;

        // Команда повторяется при опросах до подтверждения состоянием.
        Frame command;
        bool pending = false;   // Команда ожидает подтверждения.
        bool attempted = false; // Текущую команду уже пробовали записать на шину.
        Operation afterGenerate = Operation::Status; // Отложенный Stop/Reset; Status — нет.
        bool requestedAttempted = false; // Запуск пытались отправить, но ещё не увидели в ответе.

        // Последний заказанный раунд отдельно от фактически наблюдаемого.
        RoundConfig requested;

        uint8_t failures = 0;       // Неудачные опросы подряд.
        bool incompatible = false; // Уведомление о несовместимой версии уже выдано.

        // Учёт событий приложения отдельно от последнего ответа ведомой.
        RoundConfig tracked; // Раунд, для которого выдаём игровые события.
        uint16_t small = 0;   // Максимум уже учтённых маленьких ошибок.
        uint16_t big = 0;     // Максимум уже учтённых больших ошибок.
        bool completed = false; // Итог этого раунда уже выдан приложению.
        bool countersDecreased = false; // Снижение счётчиков уже отмечено.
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

    // Поиск внутренней записи по адресу; nullptr, если её нет.
    Slot *find(uint8_t address);
    const Slot *find(uint8_t address) const;

    // Вызвать обработчик приложения с копией текущих данных модуля.
    void emit(EventKind kind, const Slot &slot, uint16_t count = 0);
    // Одна попытка отправки ожидающей команды и одно чтение ответа.
    void poll(Slot &slot);
    // Сохранить корректный статус, проверить подтверждения и игровые события.
    void accept(Slot &slot, const Status &status);

    // Забыть заказанный раунд и историю событий, не удаляя адрес модуля.
    void clearTracking(Slot &slot);
    // Начать учёт ошибок и завершения указанного раунда.
    void trackRound(Slot &slot, const RoundConfig &round);
    // Подготовить пакет Stop без немедленной отправки.
    void queueStop(Slot &slot, uint64_t round);
    // Подготовить пакет Reset без немедленной отправки.
    void queueReset(Slot &slot);
    // По новому статусу решить, выполнена ли ожидающая команда.
    void confirmCommand(Slot &slot, const Status &status);
    // Найти новые ошибки и итог, исключив повторное уведомление о тех же событиях.
    void processGameStatus(Slot &slot, const Status &previous, bool hadStatus);
};

} // namespace PuzzleBus
