#include "PuzzleBus/Node.h"

namespace PuzzleBus {

// Тип задаётся приложением и сохраняется при сбросе раунда.
PuzzleNode::PuzzleNode(PuzzleType type)
{
    status_.type = type;
}

// Принимает команду после decode(). true означает принятие или допустимый повтор.
// Игру здесь не вызываем: она позднее заберёт команду через takeCommand().
bool PuzzleNode::receive(const Frame &frame)
{
    // Команда для другого типа головоломки не должна менять наш модуль.
    if (frame.status.type != status_.type) {
        return false;
    }

    const RoundConfig &round = frame.status.round;

    if (frame.operation == Operation::Generate) {
        if (!validRound(round)) {
            return false;
        }

        // Мастер повторяет команды до подтверждения. Такой повтор не должен
        // пересоздавать задание или обнулять накопленные ошибки.
        if (round.id == status_.round.id) {
            return sameRound(round, status_.round);
        }

        // В ящике только одна команда. Старый раунд также не принимаем.
        if (pending_ || round.id < status_.round.id) {
            return false;
        }

        // Новый раунд начинает собственный учёт ошибок и этап подготовки.
        status_.round = round;
        status_.smallErrors = 0;
        status_.bigErrors = 0;
        status_.state = State::Preparing;
    } else if (frame.operation == Operation::Stop) {
        // Поздняя команда остановки прежнего раунда не должна остановить новый.
        if (round.id == 0 || round.id != status_.round.id) {
            return false;
        }

        // Остановка не отменяет уже полученный результат.
        if (status_.state == State::Stopped ||
            status_.state == State::Solved ||
            status_.state == State::Failed) {
            return true;
        }

        if (pending_) {
            return false;
        }

        status_.state = State::Stopped;
    } else if (frame.operation == Operation::Reset) {
        if (status_.state == State::Waiting && status_.round.id == 0) {
            return true;
        }

        if (pending_) {
            return false;
        }

        // Сброс очищает раунд, но тип установленной головоломки сохраняется.
        const PuzzleType type = status_.type;
        status_ = Status();
        status_.type = type;
    } else {
        return false;
    }

    // Игровая логика выполнит команду позже, в основном цикле приложения.
    command_.operation = frame.operation;
    command_.round = round;
    pending_ = true;

    return true;
}

// Выдаёт команду один раз и освобождает ящик; false означает, что команд нет.
bool PuzzleNode::takeCommand(Command &out)
{
    if (!pending_) {
        return false;
    }

    out = command_;
    pending_ = false;

    return true;
}

// Игровой код закончил подготовку. Это изменение попадёт в следующий статус.
bool PuzzleNode::ready()
{
    if (pending_ || status_.state != State::Preparing) {
        return false;
    }

    status_.state = State::Playing;
    return true;
}

// Регистрирует маленькую ошибку только во время игры; отдельный пакет не отправляет.
bool PuzzleNode::smallError()
{
    if (status_.state != State::Playing) {
        return false;
    }

    // На пределе 65535 оставляем максимум, чтобы счётчик не обнулился.
    if (status_.smallErrors != UINT16_MAX) {
        ++status_.smallErrors;
    }

    return true;
}

// Регистрирует большую ошибку; размер штрафа определяет приложение мастера.
bool PuzzleNode::bigError()
{
    if (status_.state != State::Playing) {
        return false;
    }

    if (status_.bigErrors != UINT16_MAX) {
        ++status_.bigErrors;
    }

    return true;
}

// Фиксирует итог только из Playing: solved=true — победа, false — поражение.
bool PuzzleNode::finish(bool solved)
{
    if (status_.state != State::Playing) {
        return false;
    }

    status_.state = solved ? State::Solved : State::Failed;
    return true;
}

} // namespace PuzzleBus
