#pragma once

#include <algorithm>
#include <cstring>

#include "EarlyDriverMemory.h"
#include "EarlyDriverSequence.h"

namespace EarlyDriverPatch {
// Fresh stock-bank preview only. Does not write files, mutate the editor,
// authorize ROM uploads, or claim source instrument/echo equivalence.
inline bool BuildSpc(const std::vector<uint8_t>& bank, const std::vector<uint8_t>& sequence,
                     const CompatibilityPolicy::Config& config, std::vector<uint8_t>& output,
                     std::string& error) {
  constexpr char SIGNATURE[] = "SNES-SPC700 Sound File Data";
  if (bank.size() < 0x10180 || std::memcmp(bank.data(), SIGNATURE, sizeof(SIGNATURE) - 1) != 0) {
    error = "compatibility preview requires a complete stock SPC sound bank";
    return false;
  }
  SequenceEffects effects;
  if (!InspectSequenceEffects(sequence, effects, error)) {
    return false;
  }
  std::vector<uint8_t> aram(bank.begin() + 256, bank.begin() + 0x10100);
  std::array<uint8_t, 128> dsp{};
  std::copy_n(bank.begin() + 0x10100, dsp.size(), dsp.begin());
  std::copy(sequence.begin(), sequence.end(), aram.begin() + 0x0d20);
  Reservation reservation{};
  if (!ValidateSnapshotReservation(aram, dsp, static_cast<uint32_t>(0x0d20 + sequence.size()), reservation, error) ||
      !ValidateEchoPresets(aram, dsp, effects.echoPresets, error) ||
      !InstallFresh(aram, reservation, config, effects.activeMask, error)) {
    return false;
  }
  auto candidate = bank;
  std::copy(aram.begin(), aram.end(), candidate.begin() + 256);
  output.swap(candidate);
  error.clear();
  return true;
}
}  // namespace EarlyDriverPatch
