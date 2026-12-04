#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "EarlyDriverPreview.h"
#include "RomUpload.h"

namespace EarlyDriverPatch {
struct PlannedUpload {
  int slot;
  std::vector<uint8_t> bytes;
};

struct RomPlan {
  std::vector<PlannedUpload> uploads;
};

// Static sound uploads qualified against the local stock ROM and CPU probes.
// Hash identities only: no commercial driver, samples or songs are bundled.
inline constexpr std::array<const char*, 3> STOCK_UPLOAD_SHA256 = {{
    "c2f0a1ad50b9be1e7985c09c1ecfcd398664be602ea185c60600f80171e89863",
    "8f28274a237139f220d87c20f48e2664198ec44bfe408abb60d7cd893986292b",
    "7c991747ce8b80d0b4c0a82dea190ae613f5e0dbb49182384b870645820adb5b",
}};

inline void AppendUploadWord(std::vector<uint8_t>& bytes, uint16_t value) {
  bytes.push_back(static_cast<uint8_t>(value));
  bytes.push_back(static_cast<uint8_t>(value >> 8));
}

inline void AppendUploadBlock(std::vector<uint8_t>& bytes, uint16_t address,
                              const uint8_t* data, uint16_t size) {
  AppendUploadWord(bytes, size);
  AppendUploadWord(bytes, address);
  bytes.insert(bytes.end(), data, data + size);
}

inline bool BuildSongUpload(int slot, const std::vector<uint8_t>& song,
                            const CompatibilityPolicy::Config& policy, const std::vector<uint8_t>& bank,
                            PlannedUpload& output, std::string& error) {
  if (slot < 16 || slot >= RomUpload::SLOT_COUNT) {
    error = "unsupported compatibility song slot";
    return false;
  }
  try {
    CompatibilityPolicy::Serialize(policy);
  } catch (const std::invalid_argument&) {
    error = "invalid ROM song compatibility policy";
    return false;
  }
  const bool enabled = policy.mode == CompatibilityPolicy::Mode::EarlyCapcomV1;
  const CompatibilityPolicy::Config validation = enabled ? policy : CompatibilityPolicy::Config{
      CompatibilityPolicy::Mode::EarlyCapcomV1, CompatibilityPolicy::Source::FinalFight, 88, false};
  std::vector<uint8_t> preview;
  SequenceEffects effects;
  if (!BuildSpc(bank, song, validation, preview, error) || !InspectSequenceEffects(song, effects, error)) {
    return false;
  }
  for (const auto preset : effects.echoPresets) {
    if (preset % 32 > 1) {
      error = "ROM song references an undeclared echo preset";
      return false;
    }
  }
  PlannedUpload candidate{slot, {}};
  const auto state = enabled ? InitialState(policy, effects.activeMask) : std::array<uint8_t, 256>{};
  AppendUploadBlock(candidate.bytes, STATE_BEGIN, state.data(), static_cast<uint16_t>(state.size()));
  for (const auto& hook : HOOKS) {
    const auto bytes = Decode(enabled ? hook.replacement : hook.original);
    AppendUploadBlock(candidate.bytes, hook.address, reinterpret_cast<const uint8_t*>(bytes.data()),
                      static_cast<uint16_t>(bytes.size()));
  }
  AppendUploadBlock(candidate.bytes, 0x0d20, song.data(), static_cast<uint16_t>(song.size()));
  AppendUploadWord(candidate.bytes, 0);
  AppendUploadWord(candidate.bytes, 0);
  output = std::move(candidate);
  error.clear();
  return true;
}

// Pure initial-install planner: caller still needs qualified CPU loader,
// owned ROM allocation, checksums, atomic output and current CPU transition
// tests. Existing patched upload layouts are deliberately not treated as stock.
inline bool BuildStockRomPlan(const std::vector<uint8_t>& rom, uint32_t header, int selectedSlot,
                              const std::vector<uint8_t>& sequence, const CompatibilityPolicy::Config& config,
                              const std::vector<uint8_t>& bank, RomPlan& output, std::string& error) {
  auto fail = [&](const char* message) {
    error = message;
    return false;
  };
  if ((header != 0 && header != 512) || header > rom.size()) {
    return fail("invalid compatibility ROM header");
  }
  const auto size = rom.size() - header;
  if (size < 0x80000 || size > RomUpload::MAXIMUM_SIZE || (size & (size - 1)) != 0 ||
      selectedSlot < 16 || selectedSlot >= RomUpload::SLOT_COUNT) {
    return fail("unsupported compatibility ROM size or song slot");
  }
  std::array<RomUpload::Stream, RomUpload::SLOT_COUNT> streams;
  for (int slot = 0; slot < RomUpload::SLOT_COUNT; ++slot) {
    if (slot >= 3 && slot < 16) {
      const auto pointer = header + RomUpload::TABLE_PC + slot * 3;
      if (rom[pointer] != 0 || rom[pointer + 1] != 0 || rom[pointer + 2] != 0) {
        return fail("unsupported additional sound upload slot");
      }
      continue;
    }
    if (!RomUpload::Read(rom, header, slot, streams[slot], error)) {
      return false;
    }
    const auto& stream = streams[slot];
    if (stream.entry != (slot == 0 ? 0x2c0 : 0) || stream.blocks.empty()) {
      return fail("unsupported sound upload entry or empty stream");
    }
    if (slot < 3) {
      const QByteArray bytes(reinterpret_cast<const char*>(rom.data() + header + stream.beginPc),
                            stream.endPc - stream.beginPc);
      if (QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() != STOCK_UPLOAD_SHA256[slot]) {
        return fail("unsupported or modified driver, SFX or sample upload");
      }
    } else if (stream.blocks.size() != 1 || stream.blocks.front().address != 0x0d20) {
      return fail("unsupported existing song upload layout");
    }
    for (const auto& block : stream.blocks) {
      if (block.address < RESERVATION_END && block.address + block.size > CODE_BEGIN) {
        return fail("existing ROM upload overlaps compatibility memory");
      }
    }
  }
  std::vector<uint8_t> preview;
  if (!BuildSpc(bank, sequence, config, preview, error)) {
    return false;
  }
  // The editor preview must use exactly the static bank this ROM uploads.
  for (int slot = 0; slot < 3; ++slot) {
    for (const auto& block : streams[slot].blocks) {
      if (!std::equal(rom.begin() + header + block.payloadPc,
                      rom.begin() + header + block.payloadPc + block.size,
                      bank.begin() + 256 + block.address)) {
        return fail("editor sound bank differs from the ROM upload bank");
      }
    }
  }
  // The fingerprinted boot upload declares exactly two echo presets.
  // Check both together, including old-delay/new-start transitions between
  // different songs, not merely each song's individually selected presets.
  const std::vector<uint8_t> stockAram(bank.begin() + 256, bank.begin() + 0x10100);
  std::array<uint8_t, 128> dsp{};
  std::copy_n(bank.begin() + 0x10100, dsp.size(), dsp.begin());
  if (!ValidateEchoPresets(stockAram, dsp, {0, 1}, error)) {
    return false;
  }
  RomPlan candidate;
  PlannedUpload boot{0, {}};
  for (const auto& block : streams[0].blocks) {
    AppendUploadBlock(boot.bytes, static_cast<uint16_t>(block.address),
                      rom.data() + header + block.payloadPc, static_cast<uint16_t>(block.size));
  }
  const auto code = Decode(CODE_HEX);
  AppendUploadBlock(boot.bytes, CODE_BEGIN, reinterpret_cast<const uint8_t*>(code.data()),
                    static_cast<uint16_t>(code.size()));
  const std::array<uint8_t, 256> cleared{};
  AppendUploadBlock(boot.bytes, STATE_BEGIN, cleared.data(), static_cast<uint16_t>(cleared.size()));
  AppendUploadWord(boot.bytes, 0);
  AppendUploadWord(boot.bytes, streams[0].entry);
  candidate.uploads.push_back(std::move(boot));
  for (int slot = 16; slot < RomUpload::SLOT_COUNT; ++slot) {
    const auto& block = streams[slot].blocks.front();
    std::vector<uint8_t> song = slot == selectedSlot ? sequence : std::vector<uint8_t>(
        rom.begin() + header + block.payloadPc, rom.begin() + header + block.payloadPc + block.size);
    PlannedUpload upload{slot, {}};
    // Validate future memory effects of every song, not just the enabled song.
    if (!BuildSongUpload(slot, song, slot == selectedSlot ? config : CompatibilityPolicy::Config{},
                         bank, upload, error)) {
      return false;
    }
    candidate.uploads.push_back(std::move(upload));
  }
  output = std::move(candidate);
  error.clear();
  return true;
}
}  // namespace EarlyDriverPatch
