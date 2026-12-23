#pragma once
#include <cstdint>
#include "runtime/gs/ps2_gif_arbiter.h"
constexpr uint32_t PS2_VU1_CODE_SIZE = 0x4000, PS2_VU1_DATA_SIZE = 0x4000, PS2_VU0_CODE_SIZE = 0x1000, PS2_VU0_DATA_SIZE = 0x1000;
class PS2Memory { public:
 const uint8_t *getVU1Code() const { return nullptr; } const uint8_t *getVU0Code() const { return nullptr; }
 uint64_t getVU1CodeGeneration() const { return 0; } uint64_t getVU0CodeGeneration() const { return 0; }
 void submitGifPacket(GifPathId, const uint8_t *, uint32_t) {} };
