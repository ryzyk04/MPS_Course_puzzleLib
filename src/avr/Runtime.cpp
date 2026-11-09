#include <stdlib.h>

// avr-libc supplies free(), but bare AVR has no C++ operator delete.
// Virtual Transport destructors need this symbol even for static objects.
void operator delete(void *pointer) noexcept
{
    free(pointer);
}
