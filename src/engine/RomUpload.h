#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Goof Troop U loader format, including sequential payloads crossing banks.
// Parsing is not ownership, driver qualification or permission to overwrite.
namespace RomUpload {
constexpr uint32_t TABLE_PC = 0x20000;
constexpr int SLOT_COUNT = 35;  // 105 bytes; boot data begins at $848069.
constexpr uint32_t MAXIMUM_SIZE = 0x400000;
constexpr unsigned HEADER_LIMIT = 64;

struct Block {
  uint32_t payloadPc;
  uint32_t address;
  uint32_t size;
};

struct Stream {
  uint32_t beginPc = 0;
  uint32_t endPc = 0;
  uint16_t entry = 0;
  std::vector<Block> blocks;
};

inline bool Read(const std::vector<uint8_t>& rom, uint32_t header, int slot,
                 Stream& output, std::string& error) {
  auto fail = [&](const char* message) {
    error = message;
    return false;
  };
  if ((header != 0 && header != 512) || header > rom.size() ||
      rom.size() - header > MAXIMUM_SIZE || slot < 0 || slot >= SLOT_COUNT) {
    return fail("upload outside qualified ROM bounds");
  }
  const auto size = static_cast<uint32_t>(rom.size() - header);
  constexpr uint32_t tableEnd = TABLE_PC + SLOT_COUNT * 3;
  if (size < tableEnd) {
    return fail("truncated upload table");
  }
  auto word = [&](uint32_t pc) {
    return static_cast<uint16_t>(rom[header + pc] | (rom[header + pc + 1] << 8));
  };
  const uint32_t pointer = TABLE_PC + static_cast<uint32_t>(slot) * 3;
  const auto low = word(pointer);
  const auto bank = rom[header + pointer + 2];
  if (low == 0 && bank == 0) {
    return fail("inactive upload slot");
  }
  Stream candidate;
  candidate.beginPc = ((bank | 0x84) & 0x7f) * 0x8000u + (low & 0x7fff);
  uint32_t cursor = candidate.beginPc;
  for (unsigned count = 0; count < HEADER_LIMIT; ++count) {
    if (cursor > size || size - cursor < 4) {
      return fail("truncated upload header");
    }
    const auto bytes = word(cursor);
    const auto address = word(cursor + 2);
    cursor += 4;
    if (bytes == 0) {
      candidate.entry = address;
      candidate.endPc = cursor;
      if (candidate.beginPc < tableEnd && TABLE_PC < candidate.endPc) {
        return fail("upload overlaps pointer table");
      }
      output = std::move(candidate);
      error.clear();
      return true;
    }
    if (bytes > size - cursor || static_cast<uint32_t>(address) + bytes > 65536) {
      return fail("upload payload outside ROM or ARAM");
    }
    candidate.blocks.push_back({cursor, address, bytes});
    cursor += bytes;
  }
  return fail("upload header limit exceeded");
}
}  // namespace RomUpload
