#pragma once

#include <algorithm>
#include <cstring>

#include "EarlyDriverRom.h"

namespace EarlyDriverPatch {
// $2BE0 maximum song bytes plus state/hooks fit in 12 KiB. Larger fixed
// footprints would exhaust encodable starts in the first 1 MiB expansion.
constexpr uint32_t OWNED_UPLOAD_CAPACITY = 0x3000;
constexpr uint32_t OWNED_UPLOAD_TRAILER = 52;
constexpr uint32_t OWNED_UPLOAD_BYTES = OWNED_UPLOAD_CAPACITY + OWNED_UPLOAD_TRAILER;
constexpr char OWNED_UPLOAD_TAG[] = "GTBOOPR2";

struct StoredUpload {
  RomUpload::Stream stream;
  CompatibilityPolicy::Config policy;
};

inline uint32_t UploadSizeWord(const uint8_t* bytes) {
  return bytes[0] | (static_cast<uint32_t>(bytes[1]) << 8) |
         (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
}

inline QByteArray UploadDigest(const uint8_t* payload, uint32_t size, const uint8_t* trailer) {
  QByteArray data(reinterpret_cast<const char*>(payload), size);
  data.append(reinterpret_cast<const char*>(trailer), 20);
  return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

// A tag or blank padding is not sufficient. Recognize the complete stream,
// policy, state, hook bytes, payload digest, and fixed zero-padded footprint.
// This is format recognition, not authentication of an untrusted contributor.
inline bool ReadOwnedUpload(const std::vector<uint8_t>& rom, uint32_t header, int slot,
                            StoredUpload& output, std::string& error) {
  auto fail = [&](const char* message) {
    error = message;
    return false;
  };
  StoredUpload candidate;
  if (!RomUpload::Read(rom, header, slot, candidate.stream, error)) {
    return false;
  }
  const auto& stream = candidate.stream;
  const auto size = stream.endPc - stream.beginPc;
  if ((slot != 0 && (slot < 16 || slot >= RomUpload::SLOT_COUNT)) || stream.beginPc < 0x80000 ||
      size > OWNED_UPLOAD_CAPACITY ||
      static_cast<uint64_t>(header) + stream.beginPc + OWNED_UPLOAD_BYTES > rom.size()) {
    return fail("upload is outside a recognized editor-owned footprint");
  }
  const auto* payload = rom.data() + header + stream.beginPc;
  const auto* trailer = payload + OWNED_UPLOAD_CAPACITY;
  if (std::memcmp(trailer, OWNED_UPLOAD_TAG, 8) != 0 || trailer[8] != slot ||
      trailer[13] != 0 || trailer[14] != 0 || trailer[15] != 0 || UploadSizeWord(trailer + 16) != size ||
      !std::all_of(payload + size, trailer, [](uint8_t byte) { return byte == 0; })) {
    return fail("owned upload metadata or padding is invalid");
  }
  const auto digest = UploadDigest(payload, size, trailer);
  if (std::memcmp(digest.data(), trailer + 20, 32) != 0) {
    return fail("owned upload digest mismatch");
  }
  if (trailer[9] == 0) {
    if (trailer[10] != 0 || trailer[11] != 0 || trailer[12] != 0) {
      return fail("stock upload has unexpected source settings");
    }
  } else if (trailer[9] == 1 && slot != 0 && (trailer[10] == 1 || trailer[10] == 2) && trailer[12] <= 1) {
    candidate.policy = {CompatibilityPolicy::Mode::EarlyCapcomV1,
                        trailer[10] == 1 ? CompatibilityPolicy::Source::FinalFight :
                                           CompatibilityPolicy::Source::UnSquadron,
                        trailer[11], trailer[12] != 0};
  } else {
    return fail("owned upload policy is unsupported");
  }
  const auto matches = [&](const RomUpload::Block& block, uint32_t address, const QByteArray& bytes) {
    return block.address == address && block.size == static_cast<uint32_t>(bytes.size()) &&
        std::memcmp(rom.data() + header + block.payloadPc, bytes.data(), bytes.size()) == 0;
  };
  if (slot == 0) {
    if (stream.entry != 0x2c0 || stream.blocks.size() != 4 ||
        !matches(stream.blocks[2], CODE_BEGIN, Decode(CODE_HEX)) ||
        !matches(stream.blocks[3], STATE_BEGIN, QByteArray(256, 0))) {
      return fail("owned boot extension or initial state is invalid");
    }
    std::vector<uint8_t> stock;
    for (unsigned index = 0; index < 2; ++index) {
      const auto& block = stream.blocks[index];
      AppendUploadBlock(stock, static_cast<uint16_t>(block.address), rom.data() + header + block.payloadPc,
                        static_cast<uint16_t>(block.size));
    }
    AppendUploadWord(stock, 0);
    AppendUploadWord(stock, 0x2c0);
    const QByteArray bytes(reinterpret_cast<const char*>(stock.data()), stock.size());
    if (QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() != STOCK_UPLOAD_SHA256[0]) {
      return fail("owned boot driver fingerprint mismatch");
    }
  } else {
    if (stream.entry != 0 || stream.blocks.size() != HOOKS.size() + 2) {
      return fail("owned song upload layout is invalid");
    }
    const auto& song = stream.blocks.back();
    if (song.address != 0x0d20) {
      return fail("owned song is not at the canonical address");
    }
    const std::vector<uint8_t> image(rom.begin() + header + song.payloadPc,
                                    rom.begin() + header + song.payloadPc + song.size);
    SequenceEffects effects;
    if (!InspectSequenceEffects(image, effects, error)) {
      return false;
    }
    for (const auto preset : effects.echoPresets) {
      if (preset % 32 > 1) {
        return fail("owned song references an undeclared echo preset");
      }
    }
    const bool enabled = candidate.policy.mode == CompatibilityPolicy::Mode::EarlyCapcomV1;
    const auto state = enabled ? InitialState(candidate.policy, effects.activeMask) : std::array<uint8_t, 256>{};
    if (!matches(stream.blocks[0], STATE_BEGIN,
                  QByteArray(reinterpret_cast<const char*>(state.data()), state.size()))) {
      return fail("owned song initialization disagrees with its policy");
    }
    for (size_t index = 0; index < HOOKS.size(); ++index) {
      const auto& hook = HOOKS[index];
      if (!matches(stream.blocks[index + 1], hook.address, Decode(enabled ? hook.replacement : hook.original))) {
        return fail("owned song hook disagrees with its policy");
      }
    }
  }
  output = std::move(candidate);
  error.clear();
  return true;
}

inline bool ReadOwnedRom(const std::vector<uint8_t>& rom, uint32_t header,
                         std::vector<StoredUpload>& output, std::string& error) {
  auto fail = [&](const char* message) {
    error = message;
    return false;
  };
  if ((header != 0 && header != 512) || header > rom.size()) {
    return fail("invalid owned ROM header");
  }
  const auto size = rom.size() - header;
  if (size < 0x100000 || size > RomUpload::MAXIMUM_SIZE || (size & (size - 1)) != 0) {
    return fail("invalid owned ROM size");
  }
  std::vector<StoredUpload> candidate;
  for (int slot = 0; slot < RomUpload::SLOT_COUNT; ++slot) {
    if (slot >= 3 && slot < 16) {
      const auto pointer = header + RomUpload::TABLE_PC + slot * 3;
      if (rom[pointer] != 0 || rom[pointer + 1] != 0 || rom[pointer + 2] != 0) {
        return fail("unsupported additional owned ROM upload");
      }
    } else if (slot != 1 && slot != 2) {
      StoredUpload upload;
      if (!ReadOwnedUpload(rom, header, slot, upload, error)) {
        return false;
      }
      for (const auto& previous : candidate) {
        if (upload.stream.beginPc < previous.stream.beginPc + OWNED_UPLOAD_BYTES &&
            previous.stream.beginPc < upload.stream.beginPc + OWNED_UPLOAD_BYTES) {
          return fail("owned upload footprints overlap");
        }
      }
      candidate.push_back(std::move(upload));
    }
  }
  for (int slot = 1; slot < 3; ++slot) {
    RomUpload::Stream stream;
    if (!RomUpload::Read(rom, header, slot, stream, error)) {
      return false;
    }
    const QByteArray bytes(reinterpret_cast<const char*>(rom.data() + header + stream.beginPc),
                          stream.endPc - stream.beginPc);
    if (QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() != STOCK_UPLOAD_SHA256[slot]) {
      return fail("owned ROM SFX or sample upload is modified");
    }
    for (const auto& upload : candidate) {
      if (stream.beginPc < upload.stream.beginPc + OWNED_UPLOAD_BYTES && upload.stream.beginPc < stream.endPc) {
        return fail("static sound upload overlaps an owned footprint");
      }
    }
  }
  output = std::move(candidate);
  error.clear();
  return true;
}

inline bool WriteOwnedUpload(std::vector<uint8_t>& rom, uint32_t header, uint32_t pc,
                             const PlannedUpload& upload, const CompatibilityPolicy::Config& policy,
                             std::string& error) {
  if ((header != 0 && header != 512) || pc < 0x80000 || ((pc / 0x8000) & 4) == 0 ||
      static_cast<uint64_t>(header) + pc + OWNED_UPLOAD_BYTES > rom.size() || upload.bytes.empty() ||
      upload.bytes.size() > OWNED_UPLOAD_CAPACITY ||
      (upload.slot != 0 && (upload.slot < 16 || upload.slot >= RomUpload::SLOT_COUNT)) ||
      (upload.slot == 0 && policy.mode != CompatibilityPolicy::Mode::Stock)) {
    error = "owned upload write is outside its declared bounds";
    return false;
  }
  try {
    CompatibilityPolicy::Serialize(policy);
  } catch (const std::invalid_argument&) {
    error = "owned upload write has an invalid policy";
    return false;
  }
  auto* payload = rom.data() + header + pc;
  std::fill_n(payload, OWNED_UPLOAD_BYTES, 0);
  std::copy(upload.bytes.begin(), upload.bytes.end(), payload);
  auto* trailer = payload + OWNED_UPLOAD_CAPACITY;
  std::memcpy(trailer, OWNED_UPLOAD_TAG, 8);
  trailer[8] = static_cast<uint8_t>(upload.slot);
  if (policy.mode == CompatibilityPolicy::Mode::EarlyCapcomV1) {
    trailer[9] = 1;
    trailer[10] = policy.source == CompatibilityPolicy::Source::FinalFight ? 1 : 2;
    trailer[11] = policy.headerVolume;
    trailer[12] = policy.mono ? 1 : 0;
  }
  const auto size = static_cast<uint32_t>(upload.bytes.size());
  for (unsigned index = 0; index < 4; ++index) {
    trailer[16 + index] = static_cast<uint8_t>(size >> (index * 8));
  }
  const auto digest = UploadDigest(payload, size, trailer);
  std::memcpy(trailer + 20, digest.data(), 32);
  const auto pointer = header + RomUpload::TABLE_PC + upload.slot * 3;
  rom[pointer] = static_cast<uint8_t>(pc & 0x7fff);
  rom[pointer + 1] = static_cast<uint8_t>((pc & 0x7fff) >> 8);
  rom[pointer + 2] = static_cast<uint8_t>((pc / 0x8000) & ~0x84);
  error.clear();
  return true;
}

inline void UpdateRomHeader(std::vector<uint8_t>& rom, uint32_t header) {
  uint8_t sizeCode = 9;
  for (size_t size = 0x80000; size < rom.size() - header; size *= 2) {
    ++sizeCode;
  }
  rom[header + 0x7fd7] = sizeCode;
  rom[header + 0x7fdc] = rom[header + 0x7fdd] = 255;
  rom[header + 0x7fde] = rom[header + 0x7fdf] = 0;
  uint32_t sum = 0;
  for (size_t index = header; index < rom.size(); ++index) {
    sum += rom[index];
  }
  const auto complement = static_cast<uint16_t>(~sum);
  rom[header + 0x7fdc] = static_cast<uint8_t>(complement);
  rom[header + 0x7fdd] = static_cast<uint8_t>(complement >> 8);
  rom[header + 0x7fde] = static_cast<uint8_t>(sum);
  rom[header + 0x7fdf] = static_cast<uint8_t>(sum >> 8);
}

// Memory-only initial installation. Never reuse any preexisting expansion,
// including old editor song blocks, and never write the source file.
inline bool BuildInitialRomImage(const std::vector<uint8_t>& rom, uint32_t header, int selectedSlot,
                                 const std::vector<uint8_t>& sequence, const CompatibilityPolicy::Config& config,
                                 const std::vector<uint8_t>& bank, std::vector<uint8_t>& output, std::string& error) {
  RomPlan plan;
  if (!BuildStockRomPlan(rom, header, selectedSlot, sequence, config, bank, plan, error)) {
    return false;
  }
  const auto oldSize = static_cast<uint32_t>(rom.size() - header);
  if (oldSize >= RomUpload::MAXIMUM_SIZE) {
    error = "ROM cannot expand; existing expansion is not owned";
    return false;
  }
  const uint32_t newSize = oldSize * 2;
  std::vector<uint32_t> positions;
  uint32_t cursor = oldSize;
  for (const auto& upload : plan.uploads) {
    while (cursor < newSize && ((cursor / 0x8000) & 4) == 0) {
      cursor = (cursor / 0x8000 + 1) * 0x8000;
    }
    if (upload.bytes.size() > OWNED_UPLOAD_CAPACITY || cursor >= newSize || OWNED_UPLOAD_BYTES > newSize - cursor) {
      error = "no safely appended space for the complete compatibility upload set";
      return false;
    }
    positions.push_back(cursor);
    cursor += OWNED_UPLOAD_BYTES;
  }
  auto candidate = rom;
  candidate.resize(header + newSize, 255);
  for (size_t index = 0; index < plan.uploads.size(); ++index) {
    const auto& upload = plan.uploads[index];
    if (!WriteOwnedUpload(candidate, header, positions[index], upload,
                          upload.slot == selectedSlot ? config : CompatibilityPolicy::Config{}, error)) {
      return false;
    }
  }
  UpdateRomHeader(candidate, header);
  std::vector<StoredUpload> checked;
  if (!ReadOwnedRom(candidate, header, checked, error)) {
    return false;
  }
  output.swap(candidate);
  error.clear();
  return true;
}

// Temporary virtual view for the stock-layout validator. It is never saved:
// strip only fully recognized wrapper streams in a private copy, preserving
// all original song payloads and the exact qualified boot driver.
inline std::vector<uint8_t> StockViewOfOwnedRom(const std::vector<uint8_t>& rom, uint32_t header,
                                               const std::vector<StoredUpload>& stored) {
  auto view = rom;
  for (size_t index = 0; index < stored.size(); ++index) {
    const auto& stream = stored[index].stream;
    std::vector<uint8_t> bytes;
    if (index == 0) {
      for (unsigned blockIndex = 0; blockIndex < 2; ++blockIndex) {
        const auto& block = stream.blocks[blockIndex];
        AppendUploadBlock(bytes, static_cast<uint16_t>(block.address), rom.data() + header + block.payloadPc,
                          static_cast<uint16_t>(block.size));
      }
    } else {
      const auto& song = stream.blocks.back();
      AppendUploadBlock(bytes, 0x0d20, rom.data() + header + song.payloadPc, static_cast<uint16_t>(song.size));
    }
    AppendUploadWord(bytes, 0);
    AppendUploadWord(bytes, index == 0 ? 0x2c0 : 0);
    std::copy(bytes.begin(), bytes.end(), view.begin() + header + stream.beginPc);
  }
  return view;
}

struct OwnedSong {
  std::vector<uint8_t> sequence;
  CompatibilityPolicy::Config policy;
  uint32_t blobPc = 0;
};

// Reopen requires global ownership and current bank/memory preflight, not just
// recognition of the selected slot. Missing/corrupt metadata never means stock.
inline bool ReadOwnedSong(const std::vector<uint8_t>& rom, uint32_t header, int slot,
                          const std::vector<uint8_t>& bank, OwnedSong& output, std::string& error) {
  if (slot < 16 || slot >= RomUpload::SLOT_COUNT) {
    error = "unsupported owned ROM song slot";
    return false;
  }
  std::vector<StoredUpload> stored;
  if (!ReadOwnedRom(rom, header, stored, error)) {
    return false;
  }
  const auto& selected = stored[slot - 15];
  const auto& song = selected.stream.blocks.back();
  OwnedSong candidate;
  candidate.sequence.assign(rom.begin() + header + song.payloadPc,
                             rom.begin() + header + song.payloadPc + song.size);
  candidate.policy = selected.policy;
  candidate.blobPc = selected.stream.beginPc;
  const CompatibilityPolicy::Config validation = candidate.policy.mode == CompatibilityPolicy::Mode::EarlyCapcomV1 ?
      candidate.policy : CompatibilityPolicy::Config{
          CompatibilityPolicy::Mode::EarlyCapcomV1, CompatibilityPolicy::Source::FinalFight, 88, false};
  RomPlan checked;
  const auto view = StockViewOfOwnedRom(rom, header, stored);
  if (!BuildStockRomPlan(view, header, slot, candidate.sequence, validation, bank, checked, error)) {
    return false;
  }
  output = std::move(candidate);
  error.clear();
  return true;
}

// Rewrite exactly one fully validated owned footprint; do not expand, change
// other songs' policies or consume any unowned ROM space. Even stock exports
// retain the wrapper that explicitly restores stock hooks/state on song load.
inline bool BuildUpdatedRomImage(const std::vector<uint8_t>& rom, uint32_t header, int slot,
                                 const std::vector<uint8_t>& sequence, const CompatibilityPolicy::Config& policy,
                                 const std::vector<uint8_t>& bank, std::vector<uint8_t>& output, std::string& error) {
  OwnedSong previous;
  if (!ReadOwnedSong(rom, header, slot, bank, previous, error)) {
    return false;
  }
  PlannedUpload upload{slot, {}};
  if (!BuildSongUpload(slot, sequence, policy, bank, upload, error)) {
    return false;
  }
  auto candidate = rom;
  const auto pointer = header + RomUpload::TABLE_PC + slot * 3;
  const std::array<uint8_t, 3> originalPointer{{rom[pointer], rom[pointer + 1], rom[pointer + 2]}};
  if (!WriteOwnedUpload(candidate, header, previous.blobPc, upload, policy, error)) {
    return false;
  }
  // Preserve valid noncanonical OR/mask aliases instead of silently reencoding.
  std::copy(originalPointer.begin(), originalPointer.end(), candidate.begin() + pointer);
  UpdateRomHeader(candidate, header);
  OwnedSong checked;
  if (!ReadOwnedSong(candidate, header, slot, bank, checked, error)) {
    return false;
  }
  output.swap(candidate);
  error.clear();
  return true;
}
}  // namespace EarlyDriverPatch
