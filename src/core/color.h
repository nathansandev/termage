#ifndef TERMAGE_CORE_COLOR_H
#define TERMAGE_CORE_COLOR_H

#include <stdint.h>

typedef struct TermageColorSpec
{
    uint16_t mode;
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t idx;
} TermageColorSpec;

void Color_ToSpec24(uint8_t r, uint8_t g, uint8_t b, TermageColorSpec *spec);
void Color_ToSpec256(uint8_t r, uint8_t g, uint8_t b, TermageColorSpec *spec);
void Color_ToSpec16(uint8_t r, uint8_t g, uint8_t b, TermageColorSpec *spec);

#endif
