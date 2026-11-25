#include "PuzzleBus/Master.h"

namespace PuzzleBus {

// Сохраняем транспорт приложения; обращения к шине начнутся только в update().
PuzzleMaster::PuzzleMaster(Transport &transport, const MasterConfig &config)
    : transport_(transport)
{
    configure(config);
}

// Проверяем диапазон периода и ненулевой порог отключения до замены настроек.
bool PuzzleMaster::configure(const MasterConfig &config)
{
    if (config.pollIntervalMs > 0x7FFFFFFFUL ||
        config.failuresBeforeOffline == 0) {
        return false;
    }

    config_ = config;
    return true;
}

// Ищем запись только среди зарегистрированных адресов.
PuzzleMaster::Slot *PuzzleMaster::find(uint8_t address)
{
    for (size_t index = 0; index < count_; ++index) {
        if (slots_[index].module.address == address) {
            return &slots_[index];
        }
    }

    return nullptr;
}

// Тот же поиск для чтения из const-методов, без права менять запись.
const PuzzleMaster::Slot *PuzzleMaster::find(uint8_t address) const
{
    for (size_t index = 0; index < count_; ++index) {
        if (slots_[index].module.address == address) {
            return &slots_[index];
        }
    }

    return nullptr;
}

// Добавляем адрес в список опроса. Зарезервированные адреса и повторы запрещены.
bool PuzzleMaster::addModule(uint8_t address)
{
    if (address < 0x08 || address > 0x77 ||
        count_ == MAX_MODULES || find(address)) {
        return false;
    }

    slots_[count_].module.address = address;
    ++count_;

    return true;
}

// Отдаём приложению данные модуля, скрывая внутренние флаги и очередь команды.
const Module *PuzzleMaster::module(uint8_t address) const
{
    const Slot *slot = find(address);
    return slot ? &slot->module : nullptr;
}

// nullptr отключает уведомления; context позволяет передать обработчику объект приложения.
void PuzzleMaster::setEventHandler(EventHandler handler, void *context)
{
    handler_ = handler;
    context_ = context;
}

// Событие — локальный вызов функции приложения, а не новый пакет на шине.
void PuzzleMaster::emit(EventKind kind, const Slot &slot, uint16_t count)
{
    if (!handler_) {
        return;
    }

    Event event;
    event.kind = kind;
    event.module = slot.module;
    event.count = count;

    handler_(event, context_);
}

// Ставим Generate в единственный ящик этого адреса. До опроса записи на шину нет.
bool PuzzleMaster::start(uint8_t address, const RoundConfig &round)
{
    Slot *slot = find(address);

    if (!slot || !slot->module.online || !validRound(round)) {
        return false;
    }

    // Номер не должен идти назад ни относительно ведомой, ни относительно
    // уже поставленного в ожидание раунда. Reset очищает это ограничение.
    if (round.id < slot->module.status.round.id || round.id < slot->tracked.id ||
        round.id < slot->requested.id) {
        return false;
    }

    // Один и тот же номер всегда должен означать одинаковые параметры.
    if (round.id == slot->module.status.round.id &&
        !sameRound(round, slot->module.status.round)) {
        return false;
    }

    if (round.id == slot->tracked.id && !sameRound(round, slot->tracked)) {
        return false;
    }

    if (round.id == slot->requested.id && !sameRound(round, slot->requested)) {
        return false;
    }

    // Даже неудачная запись могла дойти: ждём статуса, проясняющего её результат.
    const bool awaitingObservation = slot->requested.id && slot->requestedAttempted &&
        !sameRound(slot->module.status.round, slot->requested);

    // Не вытесняем уже отправленный запуск, пока его исход неизвестен.
    // Приложение повторит новый start() после очередного ответа.
    if (awaitingObservation && !sameRound(round, slot->requested)) {
        return false;
    }

    if (slot->pending && slot->command.operation == Operation::Generate &&
        sameRound(round, slot->command.status.round)) {
        return true;
    }

    // Пока новая команда в пути, продолжаем учитывать действующую игру.
    slot->requested = round;
    slot->requestedAttempted = awaitingObservation;
    if (sameRound(round, slot->module.status.round)) {
        trackRound(*slot, round);
    }

    // Собираем новый пакет и разрешаем его отправку при следующих опросах.
    slot->command = Frame();
    slot->command.operation = Operation::Generate;
    slot->command.status.type = slot->module.status.type;
    slot->command.status.round = round;
    slot->pending = true;
    slot->attempted = awaitingObservation;
    slot->afterGenerate = Operation::Status;

    return true;
}

// Если запуск ещё в пути, сначала выясняем его раунд, затем отправляем Stop.
bool PuzzleMaster::stop(uint8_t address)
{
    Slot *slot = find(address);

    if (!slot || !slot->module.online) {
        return false;
    }

    if (slot->requested.id && slot->requestedAttempted &&
        !sameRound(slot->module.status.round, slot->requested)) {
        // cancelCommand() прекращает повторы, но запись уже могла дойти.
        slot->command = Frame();
        slot->command.operation = Operation::Generate;
        slot->command.status.type = slot->module.status.type;
        slot->command.status.round = slot->requested;
        slot->pending = true;
        slot->afterGenerate = Operation::Stop;
        return true;
    }

    if (slot->pending && slot->command.operation == Operation::Generate) {
        if (slot->attempted) {
            // Запись могла дойти даже при ошибке транспорта. Сначала наблюдаем
            // этот раунд, затем останавливаем именно его.
            slot->afterGenerate = Operation::Stop;
            return true;
        }

        // Неотправленный запуск отменяется без изменения текущей игры.
        slot->pending = false;
        slot->requested = RoundConfig();
        slot->requestedAttempted = false;
        if (slot->module.status.round.id == 0) {
            return true;
        }
    }

    const uint64_t round = slot->module.status.round.id;
    if (!round) {
        return false;
    }

    queueStop(*slot, round);

    return true;
}

// Сброс также не должен обгонять уже отправленный запуск с неизвестным исходом.
bool PuzzleMaster::reset(uint8_t address)
{
    Slot *slot = find(address);

    if (!slot || !slot->module.online) {
        return false;
    }

    if (slot->requested.id && slot->requestedAttempted &&
        !sameRound(slot->module.status.round, slot->requested)) {
        slot->command = Frame();
        slot->command.operation = Operation::Generate;
        slot->command.status.type = slot->module.status.type;
        slot->command.status.round = slot->requested;
        slot->pending = true;
        slot->afterGenerate = Operation::Reset;
        return true;
    }

    if (slot->pending && slot->command.operation == Operation::Generate &&
        slot->attempted) {
        slot->afterGenerate = Operation::Reset;
        return true;
    }

    queueReset(*slot);

    return true;
}

// Наличие команды в ожидании не означает, что она уже попала на шину.
bool PuzzleMaster::commandPending(uint8_t address) const
{
    const Slot *slot = find(address);
    return slot && slot->pending;
}

// Убираем будущие повторы. Исполнение уже доставленного пакета отменить нельзя.
void PuzzleMaster::cancelCommand(uint8_t address)
{
    Slot *slot = find(address);

    if (slot) {
        if (slot->pending && slot->command.operation == Operation::Generate &&
            !slot->attempted) {
            slot->requested = RoundConfig();
            slot->requestedAttempted = false;
        }
        slot->pending = false;
        slot->afterGenerate = Operation::Status;
    }
}

// Один вызов обслуживает максимум один адрес; ожидание периода делается возвратом.
void PuzzleMaster::update(uint32_t now)
{
    if (!count_) {
        return;
    }

    // Период ограничивает начало обхода, а не каждую отдельную транзакцию.
    // Вычитание uint32_t сохраняет работу при переполнении millis().
    if (next_ == 0) {
        if (begun_ && uint32_t(now - sweepAt_) < config_.pollIntervalMs) {
            return;
        }

        begun_ = true;
        sweepAt_ = now;
    }

    // Следующий адрес обслужится при следующем вызове update(), без паузы 50 мс
    // между соседними адресами. Период проверяется только в начале полного обхода.
    poll(slots_[next_]);
    ++next_;

    if (next_ == count_) {
        next_ = 0;
    }
}

// Общий буфер используется сначала для команды, затем для прочитанного ответа.
void PuzzleMaster::poll(Slot &slot)
{
    uint8_t packet[FRAME_SIZE];

    // Запись сама по себе не подтверждает выполнение команды.
    // Даже после ошибки записи читаем состояние: предыдущая попытка могла дойти.
    if (slot.pending && slot.module.online &&
        encode(slot.command, packet, sizeof(packet))) {
        slot.attempted = true;
        if (slot.command.operation == Operation::Generate) {
            slot.requestedAttempted = true;
        }
        transport_.write(slot.module.address, packet, sizeof(packet));
    }

    // Чтение выполняем и для offline-модулей, чтобы заметить восстановление связи.
    const size_t size = transport_.read(slot.module.address, packet, sizeof(packet));

    Frame frame;
    const DecodeResult result = decode(packet, size, frame);

    if (result != DecodeResult::Ok || frame.operation != Operation::Status) {
        // Не повторяем уведомление о версии на каждом неудачном опросе.
        if (result == DecodeResult::IncompatibleVersion && !slot.incompatible) {
            slot.incompatible = true;
            emit(EventKind::IncompatibleVersion, slot);
        }

        // Ошибка длины, CRC, полей или неверная операция считаются неудачным опросом.
        if (slot.failures < UINT8_MAX) {
            ++slot.failures;
        }

        if (slot.module.online &&
            slot.failures >= config_.failuresBeforeOffline) {
            slot.module.online = false;
            emit(EventKind::Offline, slot);
        }

        return;
    }

    // Один корректный ответ прерывает последовательность неудачных опросов.
    slot.failures = 0;
    slot.incompatible = false;

    accept(slot, frame.status);
}

// Старый снимок нужен для сравнения, новый — для событий и подтверждения команды.
void PuzzleMaster::accept(Slot &slot, const Status &status)
{
    const bool wasOnline = slot.module.online;
    const bool hadStatus = slot.module.hasStatus;
    const Status previous = slot.module.status;
    const bool changedType = hadStatus && previous.type != status.type;

    slot.module.status = status;
    slot.module.online = true;
    slot.module.hasStatus = true;

    // По адресу появилась другая головоломка. Не переносим на неё команды
    // и историю событий предыдущего устройства.
    if (changedType) {
        slot.pending = false;
        clearTracking(slot);
        emit(EventKind::TypeChanged, slot);
    }

    if (!wasOnline) {
        emit(EventKind::Online, slot);
    }

    // Раунд замечен в ответе: теперь его ошибки можно учитывать, даже в Preparing.
    if (slot.requested.id && sameRound(status.round, slot.requested)) {
        slot.requestedAttempted = false;
        trackRound(slot, status.round);
    }

    confirmCommand(slot, status);
    processGameStatus(slot, previous, hadStatus);

    emit(EventKind::StatusReceived, slot);
}

// Очищаем историю раунда при подтверждённом Reset или смене типа устройства.
void PuzzleMaster::clearTracking(Slot &slot)
{
    slot.tracked = RoundConfig();
    slot.requested = RoundConfig();
    slot.requestedAttempted = false;
    slot.afterGenerate = Operation::Status;
    slot.small = 0;
    slot.big = 0;
    slot.completed = false;
    slot.countersDecreased = false;
}

// Повтор того же раунда сохраняет историю, новый раунд начинает её с нуля.
void PuzzleMaster::trackRound(Slot &slot, const RoundConfig &round)
{
    if (sameRound(slot.tracked, round)) {
        return;
    }

    slot.tracked = round;
    slot.small = 0;
    slot.big = 0;
    slot.completed = false;
    slot.countersDecreased = false;
}

// Stop содержит ID того раунда, который требуется остановить.
void PuzzleMaster::queueStop(Slot &slot, uint64_t round)
{
    slot.command = Frame();
    slot.command.operation = Operation::Stop;
    slot.command.status.type = slot.module.status.type;
    slot.command.status.round.id = round;
    slot.pending = true;
    slot.attempted = false;
    slot.afterGenerate = Operation::Status;
}

// Reset очищает состояние модуля целиком и не требует ID текущего раунда.
void PuzzleMaster::queueReset(Slot &slot)
{
    if (slot.pending && slot.command.operation == Operation::Generate && !slot.attempted) {
        slot.requested = RoundConfig();
        slot.requestedAttempted = false;
    }

    slot.command = Frame();
    slot.command.operation = Operation::Reset;
    slot.command.status.type = slot.module.status.type;
    slot.pending = true;
    slot.attempted = false;
    slot.afterGenerate = Operation::Status;
}

// Команда подтверждается содержимым статуса, а не успешной записью транспорта.
void PuzzleMaster::confirmCommand(Slot &slot, const Status &status)
{
    if (!slot.pending) {
        return;
    }

    bool confirmed = false;

    switch (slot.command.operation) {
        case Operation::Generate:
            // Отложенный Stop/Reset можно отправить сразу после появления раунда,
            // не дожидаясь, пока игровой код закончит подготовку.
            if (slot.afterGenerate != Operation::Status &&
                sameRound(slot.command.status.round, status.round)) {
                if (slot.afterGenerate == Operation::Stop) {
                    queueStop(slot, status.round.id);
                } else {
                    queueReset(slot);
                }
                return;
            }

            // Preparing означает, что игровой код ещё не закончил генерацию.
            confirmed = sameRound(slot.command.status.round, status.round) &&
                        status.state != State::Waiting &&
                        status.state != State::Preparing;
            break;

        case Operation::Stop:
            // Уже завершённая головоломка тоже не требует дальнейшей остановки.
            confirmed = status.round.id == slot.command.status.round.id &&
                        (status.state == State::Stopped ||
                         status.state == State::Solved ||
                         status.state == State::Failed);
            break;

        case Operation::Reset:
            // Признак выполненного сброса: ожидание без активного раунда.
            confirmed = status.state == State::Waiting && status.round.id == 0;

            if (confirmed) {
                clearTracking(slot);
            }
            break;

        default:
            break;
    }

    if (confirmed) {
        slot.pending = false;
        emit(EventKind::CommandConfirmed, slot);
    }
}

// Выделяем события из накопительных счётчиков; штрафы определяет внешний обработчик.
void PuzzleMaster::processGameStatus(
    Slot &slot,
    const Status &previous,
    bool hadStatus
)
{
    const Status &status = slot.module.status;

    // Без явного start() мастер только наблюдает, не выдавая игровые события.
    if (!slot.tracked.id) {
        return;
    }

    if (!sameRound(status.round, slot.tracked)) {
        if (!hadStatus || !sameRound(previous.round, status.round)) {
            emit(EventKind::RoundMismatch, slot);
        }

        return;
    }

    // Снижение может указывать на перезапуск модуля. Уже учтённые ошибки не забываем.
    const bool decreased =
        status.smallErrors < slot.small || status.bigErrors < slot.big;

    if (decreased && !slot.countersDecreased) {
        emit(EventKind::CounterDecreased, slot);
    }

    slot.countersDecreased = decreased;

    // Сохраняем максимумы даже после переподключения или сброса счётчика.
    // Один и тот же ответ не должен повторно начислять штраф.
    if (status.smallErrors > slot.small) {
        // Например, было 2, стало 5: приложению сообщаем о трёх новых ошибках.
        const uint16_t delta = status.smallErrors - slot.small;
        slot.small = status.smallErrors;

        emit(EventKind::SmallErrors, slot, delta);
    }

    if (status.bigErrors > slot.big) {
        const uint16_t delta = status.bigErrors - slot.big;
        slot.big = status.bigErrors;

        emit(EventKind::BigErrors, slot, delta);
    }

    // Сначала отдаём все новые ошибки, затем итог головоломки — один раз.
    if (!slot.completed &&
        (status.state == State::Solved || status.state == State::Failed)) {
        slot.completed = true;
        emit(EventKind::Completed, slot);
    }
}

} // namespace PuzzleBus
