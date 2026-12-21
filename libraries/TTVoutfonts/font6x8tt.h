#ifndef FONT6X8TT_H
#define FONT6X8TT_H

#if defined(ARDUINO_ARCH_AVR) || defined(__AVR__)
#include <avr/pgmspace.h>
#else
#include <Arduino.h>
#ifndef PROGMEM
#define PROGMEM
#endif
#endif

extern const unsigned char font6x8tt[];

#endif
