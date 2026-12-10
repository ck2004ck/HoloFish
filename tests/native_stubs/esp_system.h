#pragma once
#include <stdint.h>
inline uint32_t esp_random(){static uint32_t n=319;n=n*1664525+1013904223;return n;}
