#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "EarlyDriverPatch.h"

namespace EarlyDriverPatch {

inline bool EchoRangeFree(uint8_t page, uint8_t delay) {
  const uint32_t start = static_cast<uint32_t>(page) * 256;
  const uint32_t length = std::max(4u, static_cast<uint32_t>(delay & 15) * 2048);
  for (uint32_t offset = 0; offset < length; ++offset) {
    const uint32_t address = (start + offset) & 65535;
    if (address >= CODE_BEGIN && address < RESERVATION_END) {
      return false;
    }
  }
  return true;
}

// Presets must come from bounded decoded commands, not a raw byte search.
// Target handler $0A09 multiplies the second operand by eight in an 8-bit
// accumulator, then reads ESA/EDL at $0D14+X/$0D15+X. The first operand does
// not select the preset. This checks memory safety, not source echo fidelity.
inline bool ValidateEchoPresets(const std::vector<uint8_t>& aram,
                                const std::array<uint8_t, 128>& dsp,
                                const std::vector<uint8_t>& presets, std::string& error) {
  if (aram.size() != 65536) {
    error = "echo validation requires a complete ARAM image";
    return false;
  }
  std::array<bool, 256> pages{};
  std::array<bool, 16> delays{};
  pages[dsp[0x6d]] = true;
  delays[dsp[0x7d] & 15] = true;
  for (const auto preset : presets) {
    const uint32_t offset = static_cast<uint8_t>(preset * 8);
    pages[aram[0x0d14 + offset]] = true;
    delays[aram[0x0d15 + offset] & 15] = true;
  }
  // Tracks interleave; the DSP also latches its previous delay length until
  // the current echo cycle ends. Check every possible start/length pairing.
  for (unsigned page = 0; page < pages.size(); ++page) {
    if (!pages[page]) {
      continue;
    }
    for (unsigned delay = 0; delay < delays.size(); ++delay) {
      if (delays[delay] && !EchoRangeFree(static_cast<uint8_t>(page), static_cast<uint8_t>(delay))) {
        error = "echo preset or transition overlaps compatibility memory";
        return false;
      }
    }
  }
  error.clear();
  return true;
}

// Snapshot preflight for the fingerprinted stock bank layout: 23 sample
// directory entries at $5000, instruments at $505C, SFX at $4000. This proves
// current sample/echo separation only. The caller must also bound every song
// command's future memory effects and every ROM upload before installation.
inline bool ValidateSnapshotReservation(const std::vector<uint8_t>& aram,
                                        const std::array<uint8_t, 128>& dsp, uint32_t songEnd,
                                        Reservation& output, std::string& error) {
  auto fail = [&](const char* message) {
    error = message;
    return false;
  };
  if (aram.size() != 65536 || songEnd < 0x0d30 || songEnd > CODE_BEGIN) {
    return fail("song image exceeds the compatibility song window");
  }
  const QByteArray driver(reinterpret_cast<const char*>(aram.data() + DRIVER_BEGIN), DRIVER_END - DRIVER_BEGIN);
  if (QCryptographicHash::hash(driver, QCryptographicHash::Sha256).toHex() != DRIVER_SHA256 ||
      dsp[0x5d] != 0x50) {
    return fail("unsupported sound bank memory layout");
  }
  // The DSP wraps echo addresses at 64 KiB. Even EDL=0 accesses four bytes;
  // do not assume an empty buffer, or rely on the current echo-write-disable.
  if (!EchoRangeFree(dsp[0x6d], dsp[0x7d])) {
    return fail("echo buffer overlaps compatibility memory");
  }
  auto word = [&](uint32_t address) {
    return static_cast<uint32_t>(aram[address]) | (static_cast<uint32_t>(aram[address + 1]) << 8);
  };
  for (uint32_t sample = 0; sample < 23; ++sample) {
    const uint32_t start = word(0x5000 + sample * 4);
    const uint32_t loop = word(0x5002 + sample * 4);
    uint32_t address = start;
    bool ended = false;
    while (address >= 0x4000 && address + 9 <= 65536) {
      const uint8_t header = aram[address];
      if (header & 1) {
        // A looping sample must restart at a complete block in its stream.
        if ((header & 2) && (loop < start || loop > address || (loop - start) % 9 != 0)) {
          return fail("sample loop is outside its bounded BRR stream");
        }
        ended = true;
        break;
      }
      address += 9;
    }
    if (!ended) {
      return fail("sample data is unbounded or overlaps reserved low memory");
    }
  }
  for (uint32_t address = CODE_BEGIN; address < RESERVATION_END; ++address) {
    if (aram[address] != 0 && aram[address] != 255) {
      return fail("compatibility reservation contains existing data");
    }
  }
  output = {CODE_BEGIN, RESERVATION_END};
  error.clear();
  return true;
}
}  // namespace EarlyDriverPatch
