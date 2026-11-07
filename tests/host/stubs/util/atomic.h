#pragma once

// Модель сохраняет и восстанавливает логическое состояние прерываний.
// Настоящую атомарность AVR и конкуренцию ISR на компьютере она не доказывает.
inline bool hostInterruptsEnabled = true;
inline size_t hostAtomicEntries = 0;

class HostAtomicBlock {
public:
    HostAtomicBlock() : previous_(hostInterruptsEnabled)
    {
        hostInterruptsEnabled = false;
        ++hostAtomicEntries;
    }

    ~HostAtomicBlock()
    {
        hostInterruptsEnabled = previous_;
    }

    explicit operator bool() const { return active_; }
    void finish() { active_ = false; }

private:
    bool previous_;
    bool active_ = true;
};

#define ATOMIC_RESTORESTATE 0
#define ATOMIC_BLOCK(mode) for (HostAtomicBlock atomicBlock; atomicBlock; atomicBlock.finish())
