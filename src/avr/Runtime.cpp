#include <stdlib.h>

// Для сборки без Arduino: avr-libc даёт free(), но не C++ operator delete.
// Он нужен компоновщику из-за виртуального деструктора Transport,
// даже если приложение создаёт объекты статически и само delete не вызывает.
void operator delete(void *pointer) noexcept
{
    free(pointer);
}
