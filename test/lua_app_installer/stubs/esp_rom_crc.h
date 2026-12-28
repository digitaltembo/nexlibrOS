#pragma once

#include <cstdint>

inline uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t* data, const uint32_t len) {
  crc = ~crc;
  for (uint32_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}
