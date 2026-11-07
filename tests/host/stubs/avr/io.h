#pragma once

#include <stdint.h>

inline volatile uint8_t TWCR = 0;
inline volatile uint8_t TWAR = 0;
inline volatile uint8_t TWAMR = 0;
inline volatile uint8_t TWSR = 0;
inline volatile uint8_t TWDR = 0;

#define TWINT 7
#define TWEA 6
#define TWSTA 5
#define TWSTO 4
#define TWEN 2
#define TWIE 0
#define _BV(bit) (1U << (bit))
