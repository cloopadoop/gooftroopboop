#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "RawFile.h"
#include "formats/CapcomSnes/CapcomTrackTraversal.h"

namespace EarlyDriverPatch {
struct SequenceEffects {
  uint8_t activeMask = 0;
  std::vector<uint8_t> echoPresets;
};

// Canonical target image at $0D20, with eight big-endian pointers and no
// source priority byte. Run after source conversion and instrument mapping,
// and again after edits. This does not establish source instrument fidelity.
inline bool InspectSequenceEffects(const std::vector<uint8_t>& image, SequenceEffects& output, std::string& error) {
  constexpr uint32_t BASE = 0x0d20;
  constexpr uint32_t LIMIT = 0x3900;
  auto fail = [&](const char* message) {
    error = message;
    return false;
  };
  if (image.size() < 17 || image.size() > LIMIT - BASE) {
    return fail("compatibility sequence has an invalid size");
  }
  std::vector<uint8_t> bytes(BASE + image.size(), 0);
  std::copy(image.begin(), image.end(), bytes.begin() + BASE);
  VirtFile raw(bytes.data(), static_cast<uint32_t>(bytes.size()), "compatibility-sequence");
  SequenceEffects candidate;
  for (unsigned track = 0; track < 8; ++track) {
    const uint32_t start = raw.readShortBE(BASE + track * 2);
    if (start < BASE + 16 || start >= bytes.size()) {
      return fail("compatibility track pointer leaves the supplied image");
    }
    if (bytes[start] != 0x17) {
      candidate.activeMask |= static_cast<uint8_t>(1u << (7 - track));
    }
    CapcomTrackTraversalResult traversal;
    if (!CapcomTrackTraversal::Traverse(&raw, start, &traversal, &error, true)) {
      return false;
    }
    bool hasProgram = false;
    for (const auto& step : traversal.steps) {
      const auto& cmd = step.cmd;
      if (cmd.origAbsOffset < BASE + 16 || cmd.origAbsOffset >= bytes.size() ||
          cmd.sizeBytes > bytes.size() - cmd.origAbsOffset || cmd.type == CapcomCmdType::Unknown) {
        return fail("compatibility command is truncated or leaves the supplied image");
      }
      if (cmd.type == CapcomCmdType::LFO && (cmd.params.size() != 2 || cmd.params[0] > 3)) {
        return fail("unsupported early-driver LFO subtype");
      }
      if (cmd.type == CapcomCmdType::EchoParam) {
        if (cmd.params.size() != 2) {
          return fail("truncated echo preset command");
        }
        candidate.echoPresets.push_back(cmd.params[1]);
      }
      if (cmd.type == CapcomCmdType::ProgramChange) {
        if (cmd.params.size() != 1 || cmd.params[0] >= 24) {
          return fail("compatibility program is outside the supported target bank");
        }
        hasProgram = true;
      }
      if (cmd.type == CapcomCmdType::Note && !hasProgram) {
        return fail("compatibility note requires an explicit target program");
      }
    }
  }
  output = std::move(candidate);
  error.clear();
  return true;
}
}  // namespace EarlyDriverPatch
