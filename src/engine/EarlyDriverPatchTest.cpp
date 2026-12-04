#include "EarlyDriverPatch.h"
#include "EarlyDriverMemory.h"
#include "EarlyDriverSequence.h"
#include "EarlyDriverPreview.h"
#include "EarlyDriverRom.h"
#include "EarlyDriverRomStorage.h"
#include "RomUpload.h"

#include <fstream>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
size_t s_checks = 0;
void CheckAt(bool condition, int line) {
  ++s_checks;
  if (!condition) {
    throw std::runtime_error("early driver patch regression failed at test line " + std::to_string(line));
  }
}
#define Check(...) CheckAt((__VA_ARGS__), __LINE__)

bool Matches(const QByteArray& bytes, const std::vector<uint8_t>& image, uint32_t address) {
  return std::equal(bytes.begin(), bytes.end(), image.begin() + address,
                    [](char a, uint8_t b) { return static_cast<uint8_t>(a) == b; });
}

void TestRomUploads() {
  const uint32_t begin = 0x3fffe;  // First header itself crosses $87/$88.
  std::vector<uint8_t> rom(0x100000, 0xff);
  auto word = [&](uint32_t at, uint16_t value) {
    rom[at] = static_cast<uint8_t>(value);
    rom[at + 1] = static_cast<uint8_t>(value >> 8);
  };
  word(RomUpload::TABLE_PC, 0x7ffe);
  rom[RomUpload::TABLE_PC + 2] = 3;
  word(begin, 3);
  word(begin + 2, 0x3900);
  rom[begin + 4] = 1;
  rom[begin + 5] = 2;
  rom[begin + 6] = 3;
  word(begin + 7, 2);
  word(begin + 9, 0x3d00);
  rom[begin + 11] = 4;
  rom[begin + 12] = 5;
  word(begin + 13, 0);
  word(begin + 15, 0x2c0);
  RomUpload::Stream result;
  std::string error;
  Check(RomUpload::Read(rom, 0, 0, result, error));
  Check(error.empty() && result.beginPc == begin && result.endPc == begin + 17 && result.entry == 0x2c0);
  Check(result.blocks.size() == 2 && result.blocks[0].payloadPc == begin + 4 &&
        result.blocks[0].address == 0x3900 && result.blocks[0].size == 3 &&
        result.blocks[1].payloadPc == begin + 11 && result.blocks[1].address == 0x3d00);
  const auto expected = result;
  auto reject = [&](const std::vector<uint8_t>& image, uint32_t header, int slot) {
    Check(!RomUpload::Read(image, header, slot, result, error));
    Check(!error.empty() && result.beginPc == expected.beginPc && result.endPc == expected.endPc &&
          result.entry == expected.entry && result.blocks.size() == expected.blocks.size());
    for (size_t i = 0; i < expected.blocks.size(); ++i) {
      Check(result.blocks[i].payloadPc == expected.blocks[i].payloadPc &&
            result.blocks[i].address == expected.blocks[i].address && result.blocks[i].size == expected.blocks[i].size);
    }
  };
  // Every possible truncation of the stream must fail without replacing output.
  for (uint32_t end = begin; end < begin + 17; ++end) {
    auto truncated = rom;
    truncated.resize(end);
    reject(truncated, 0, 0);
  }
  reject({}, 0, 0);
  reject(rom, 1, 0);
  reject(rom, 513, 0);
  reject(rom, 0, -1);
  for (int slot = RomUpload::SLOT_COUNT; slot < 256; ++slot) {
    reject(rom, 0, slot);
  }
  auto headered = rom;
  headered.insert(headered.begin(), 512, 0xa5);
  Check(RomUpload::Read(headered, 512, 0, result, error));
  Check(result.beginPc == begin && result.endPc == begin + 17);
  // Loader ORs bank and masks the word; these encoded aliases resolve identically.
  for (uint8_t bank : {3, 7, 0x83, 0x87}) {
    rom[RomUpload::TABLE_PC + 2] = bank;
    for (uint16_t low : {0x7ffe, 0xfffe}) {
      word(RomUpload::TABLE_PC, low);
      Check(RomUpload::Read(rom, 0, 0, result, error) && result.beginPc == begin);
    }
  }
  word(begin + 2, 0xffff);
  reject(rom, 0, 0);  // Three bytes cannot fit at $FFFF.
  word(begin, 1);
  // Rewrite the shortened stream's terminator; exactly one byte at $FFFF is legal.
  word(begin + 5, 0);
  word(begin + 7, 0x2c0);
  Check(RomUpload::Read(rom, 0, 0, result, error));
  Check(result.blocks[0].address == 0xffff && result.blocks[0].size == 1);
  result = expected;
  word(RomUpload::TABLE_PC, 0);
  rom[RomUpload::TABLE_PC + 2] = 0;
  reject(rom, 0, 0);
  // A nonzero pointer back into the declared table is never a valid upload.
  word(RomUpload::TABLE_PC, 3);
  word(RomUpload::TABLE_PC + 3, 0);
  word(RomUpload::TABLE_PC + 5, 0);
  reject(rom, 0, 0);
  word(RomUpload::TABLE_PC, 0x7ffe);
  rom[RomUpload::TABLE_PC + 2] = 3;
  // 63 payloads + terminating header fit the bound; 64 payloads do not.
  for (unsigned block = 0; block < 64; ++block) {
    word(begin + block * 5, 1);
    word(begin + block * 5 + 2, 0x3900);
    rom[begin + block * 5 + 4] = 0;
  }
  word(begin + 64 * 5, 0);
  word(begin + 64 * 5 + 2, 0);
  reject(rom, 0, 0);
  word(begin + 63 * 5, 0);
  word(begin + 63 * 5 + 2, 0);
  Check(RomUpload::Read(rom, 0, 0, result, error) && result.blocks.size() == 63);
}

void TestRomFixture(const char* path) {
  std::ifstream input(path, std::ios::binary);
  const std::vector<uint8_t> rom{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
  Check(!rom.empty());
  const uint32_t header = rom.size() % 0x8000 == 512 ? 512 : 0;
  Check(rom.size() - header == 0x80000);
  std::vector<uint8_t> boot(65536, 0xff);
  unsigned active = 0;
  std::string error;
  for (int slot = 0; slot < RomUpload::SLOT_COUNT; ++slot) {
    RomUpload::Stream stream;
    const bool valid = RomUpload::Read(rom, header, slot, stream, error);
    Check(valid == (slot < 3 || slot >= 16));
    if (!valid) {
      continue;
    }
    ++active;
    Check(stream.endPc > stream.beginPc && !stream.blocks.empty());
    Check(stream.entry == (slot == 0 ? 0x2c0 : 0));
    for (const auto& block : stream.blocks) {
      // Known stock uploads do not occupy extension code or state.
      Check(block.address >= EarlyDriverPatch::RESERVATION_END ||
            block.address + block.size <= EarlyDriverPatch::CODE_BEGIN);
      if (slot == 0) {
        std::copy_n(rom.begin() + header + block.payloadPc, block.size, boot.begin() + block.address);
      }
    }
    if (slot >= 16) {
      Check(stream.blocks.size() == 1 && stream.blocks[0].address == 0xd20);
    }
  }
  Check(active == 22);
  const QByteArray driver(reinterpret_cast<const char*>(boot.data() + EarlyDriverPatch::DRIVER_BEGIN),
                          EarlyDriverPatch::DRIVER_END - EarlyDriverPatch::DRIVER_BEGIN);
  Check(QCryptographicHash::hash(driver, QCryptographicHash::Sha256).toHex() == EarlyDriverPatch::DRIVER_SHA256);
  std::cout << "22 stock ROM upload streams and boot driver fingerprint passed\n";
}

void TestRomPlan(const char* path, const std::vector<uint8_t>& bank, const std::vector<uint8_t>& song) {
  using namespace EarlyDriverPatch;
  std::ifstream input(path, std::ios::binary);
  const std::vector<uint8_t> rom{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
  const auto original = rom;
  const uint32_t header = rom.size() % 0x8000 == 512 ? 512 : 0;
  const CompatibilityPolicy::Config config{CompatibilityPolicy::Mode::EarlyCapcomV1,
                                          CompatibilityPolicy::Source::FinalFight, 88, false};
  RomPlan plan;
  std::string error;
  const bool planned = BuildStockRomPlan(rom, header, 16, song, config, bank, plan, error);
  if (!planned) {
    throw std::runtime_error("ROM plan rejected: " + error);
  }
  Check(planned);
  Check(error.empty() && rom == original && plan.uploads.size() == 20 && plan.uploads[0].slot == 0);
  const auto expected = plan;
  auto reject = [&](const std::vector<uint8_t>& image, uint32_t offset, int slot,
                    const std::vector<uint8_t>& sequence, CompatibilityPolicy::Config policy,
                    const std::vector<uint8_t>& soundBank) {
    Check(!BuildStockRomPlan(image, offset, slot, sequence, policy, soundBank, plan, error));
    Check(!error.empty() && plan.uploads.size() == expected.uploads.size());
    for (size_t i = 0; i < plan.uploads.size(); ++i) {
      Check(plan.uploads[i].slot == expected.uploads[i].slot && plan.uploads[i].bytes == expected.uploads[i].bytes);
    }
  };
  reject(rom, 0, 15, song, config, bank);
  reject(rom, 0, 35, song, config, bank);
  reject(rom, 1, 16, song, config, bank);
  reject(rom, header, 16, song, {}, bank);
  reject(rom, header, 16, {}, config, bank);
  reject(rom, header, 16, song, config, {});
  for (int slot = 0; slot < 3; ++slot) {
    RomUpload::Stream upload;
    Check(RomUpload::Read(rom, header, slot, upload, error));
    auto changed = rom;
    changed[header + upload.blocks.front().payloadPc] ^= 1;
    reject(changed, header, 16, song, config, bank);
  }
  auto extra = rom;
  std::copy_n(extra.begin() + header + RomUpload::TABLE_PC + 16 * 3, 3,
              extra.begin() + header + RomUpload::TABLE_PC + 3 * 3);
  reject(extra, header, 16, song, config, bank);
  auto bankMismatch = bank;
  bankMismatch[256 + 0x4000] ^= 1;
  reject(rom, header, 16, song, config, bankMismatch);
  auto occupied = rom;
  RomUpload::Stream upload;
  Check(RomUpload::Read(rom, header, 17, upload, error));
  occupied[header + upload.beginPc + 2] = 0;
  occupied[header + upload.beginPc + 3] = 0x39;
  reject(occupied, header, 16, song, config, bank);
  for (unsigned preset = 0; preset < 256; ++preset) {
    auto echoSong = song;
    echoSong.insert(echoSong.end() - 1, {0x1b, 0, static_cast<uint8_t>(preset)});
    if (preset % 32 <= 1) {
      RomPlan echoPlan;
      Check(BuildStockRomPlan(rom, header, 16, echoSong, config, bank, echoPlan, error));
      Check(echoPlan.uploads.size() == 20);
    } else {
      reject(rom, header, 16, echoSong, config, bank);
    }
  }
  // Independent byte-stream interpreter, not the production ROM parser.
  // This proves upload construction/ordering, not emulated runtime fidelity.
  auto replay = [&](const PlannedUpload& upload, std::vector<uint8_t>& aram) {
    const auto& bytes = upload.bytes;
    size_t cursor = 0;
    for (unsigned count = 0; count < 64; ++count) {
      Check(cursor + 4 <= bytes.size());
      const uint32_t size = bytes[cursor] | (bytes[cursor + 1] << 8);
      const uint32_t address = bytes[cursor + 2] | (bytes[cursor + 3] << 8);
      cursor += 4;
      if (size == 0) {
        Check(cursor == bytes.size() && address == (upload.slot == 0 ? 0x2c0u : 0u));
        return;
      }
      Check(cursor + size <= bytes.size() && address + size <= aram.size());
      std::copy_n(bytes.begin() + cursor, size, aram.begin() + address);
      cursor += size;
    }
    Check(false);
  };
  std::vector<uint8_t> aram(65536, 0xff);
  replay(plan.uploads[0], aram);
  const auto code = Decode(CODE_HEX);
  Check(Matches(code, aram, CODE_BEGIN));
  Check(std::all_of(aram.begin() + STATE_BEGIN, aram.begin() + RESERVATION_END,
                    [](uint8_t byte) { return byte == 0; }));
  for (const auto& hook : HOOKS) {
    const auto bytes = Decode(hook.original);
    Check(Matches(bytes, aram, hook.address));
  }
  for (int index : {1, 2, 1, 19}) {
    const auto& planned = plan.uploads[index];
    replay(planned, aram);
    const bool enabled = planned.slot == 16;
    for (const auto& hook : HOOKS) {
      const auto bytes = Decode(enabled ? hook.replacement : hook.original);
      Check(Matches(bytes, aram, hook.address));
    }
    const auto state = enabled ? InitialState(config, 0x80) : std::array<uint8_t, 256>{};
    Check(std::equal(state.begin(), state.end(), aram.begin() + STATE_BEGIN));
    Check(Matches(code, aram, CODE_BEGIN));
  }
  // Every unselected song keeps its exact source payload and restores stock mode.
  for (size_t index = 2; index < plan.uploads.size(); ++index) {
    const auto& planned = plan.uploads[index];
    Check(planned.slot == static_cast<int>(index + 15));
    replay(planned, aram);
    Check(RomUpload::Read(rom, header, planned.slot, upload, error));
    const auto& block = upload.blocks.front();
    Check(std::equal(rom.begin() + header + block.payloadPc,
                     rom.begin() + header + block.payloadPc + block.size, aram.begin() + 0xd20));
    for (const auto& hook : HOOKS) {
      Check(Matches(Decode(hook.original), aram, hook.address));
    }
    Check(std::all_of(aram.begin() + STATE_BEGIN, aram.begin() + RESERVATION_END,
                      [](uint8_t byte) { return byte == 0; }));
    Check(Matches(code, aram, CODE_BEGIN));
  }
  // Selection is not hardcoded to slot 16. Qualify every selectable slot
  // for both source profiles and explicit stereo/mono state.
  for (const auto source : {CompatibilityPolicy::Source::FinalFight, CompatibilityPolicy::Source::UnSquadron}) {
    const bool mono = source == CompatibilityPolicy::Source::UnSquadron;
    const CompatibilityPolicy::Config policy{CompatibilityPolicy::Mode::EarlyCapcomV1, source,
                                            static_cast<uint8_t>(mono ? 120 : 88), mono};
    for (int selected = 16; selected < RomUpload::SLOT_COUNT; ++selected) {
      Check(BuildStockRomPlan(rom, header, selected, song, policy, bank, plan, error));
      Check(plan.uploads.size() == 20);
      replay(plan.uploads[selected - 15], aram);
      const auto state = InitialState(policy, 0x80);
      Check(std::equal(state.begin(), state.end(), aram.begin() + STATE_BEGIN));
      Check(std::equal(song.begin(), song.end(), aram.begin() + 0xd20));
      for (const auto& hook : HOOKS) {
        Check(Matches(Decode(hook.replacement), aram, hook.address));
      }
      const int restore = selected == 16 ? 17 : 16;
      replay(plan.uploads[restore - 15], aram);
      for (const auto& hook : HOOKS) {
        Check(Matches(Decode(hook.original), aram, hook.address));
      }
      Check(std::all_of(aram.begin() + STATE_BEGIN, aram.begin() + RESERVATION_END,
                        [](uint8_t byte) { return byte == 0; }));
      Check(Matches(code, aram, CODE_BEGIN));
    }
  }
  auto headered = rom;
  if (header == 0) {
    headered.insert(headered.begin(), 512, 0xa5);
    Check(BuildStockRomPlan(headered, 512, 16, song, config, bank, plan, error));
    for (size_t index = 0; index < expected.uploads.size(); ++index) {
      Check(plan.uploads[index].slot == expected.uploads[index].slot &&
            plan.uploads[index].bytes == expected.uploads[index].bytes);
    }
  }
  std::cout << "ROM plan: boot, 19 song streams, activation/restoration and rejection controls passed\n";

  std::vector<uint8_t> installed{0x55};
  // CPU qualification needs explicit volume/pan/octave/duration/tempo and a
  // continuing melody, not the intentionally tiny sequence validation fixture.
  std::vector<uint8_t> playbackSong(song.begin(), song.begin() + 17);
  playbackSong.insert(playbackSong.end(), {8, 0, 9, 4, 5, 2, 0, 6, 255, 7, 127, 0x19, 127, 0x18, 192});
  const uint32_t loop = 0x0d20 + static_cast<uint32_t>(playbackSong.size());
  playbackSong.insert(playbackSong.end(), {0x81, 0x83, 0x85, 0x83, 0x16,
                                          static_cast<uint8_t>(loop >> 8), static_cast<uint8_t>(loop)});
  if (!BuildInitialRomImage(rom, header, 16, playbackSong, config, bank, installed, error)) {
    throw std::runtime_error("ROM storage rejected: " + error);
  }
  Check(true);
  Check(installed.size() == header + 0x100000 && rom == original);
  std::vector<StoredUpload> stored;
  Check(ReadOwnedRom(installed, header, stored, error) && stored.size() == 20);
  // Every original byte stays unchanged except the declared table pointers
  // and standard size/checksum header fields. Old uploads are not erased.
  for (uint32_t pc = 0; pc < rom.size() - header; ++pc) {
    const bool table = pc >= RomUpload::TABLE_PC && pc < RomUpload::TABLE_PC + 3 ||
        pc >= RomUpload::TABLE_PC + 16 * 3 && pc < RomUpload::TABLE_PC + RomUpload::SLOT_COUNT * 3;
    const bool metadata = pc == 0x7fd7 || pc >= 0x7fdc && pc < 0x7fe0;
    if (!table && !metadata) {
      Check(installed[header + pc] == rom[header + pc]);
    }
  }
  Check(std::equal(rom.begin(), rom.begin() + header, installed.begin()));
  Check(installed[header + 0x7fd7] == 10);
  uint32_t sum = 0;
  for (size_t pc = header; pc < installed.size(); ++pc) {
    sum += installed[pc];
  }
  const uint32_t recorded = installed[header + 0x7fde] | (installed[header + 0x7fdf] << 8);
  const uint32_t complement = installed[header + 0x7fdc] | (installed[header + 0x7fdd] << 8);
  Check(recorded == (sum & 65535) && (complement ^ recorded) == 65535);
  for (size_t index = 0; index < stored.size(); ++index) {
    const auto& upload = stored[index];
    Check(upload.stream.beginPc >= 0x80000 && (upload.stream.beginPc / 0x8000 & 4) != 0);
    Check(CompatibilityPolicy::Serialize(upload.policy) ==
          CompatibilityPolicy::Serialize(index == 1 ? config : CompatibilityPolicy::Config{}));
  }
  const auto goodStored = stored;
  auto rejectOwned = [&](const std::vector<uint8_t>& image) {
    Check(!ReadOwnedRom(image, header, stored, error));
    Check(!error.empty() && stored.size() == goodStored.size());
    for (size_t index = 0; index < stored.size(); ++index) {
      Check(stored[index].stream.beginPc == goodStored[index].stream.beginPc &&
            stored[index].stream.endPc == goodStored[index].stream.endPc &&
            stored[index].stream.blocks.size() == goodStored[index].stream.blocks.size() &&
            CompatibilityPolicy::Serialize(stored[index].policy) ==
                CompatibilityPolicy::Serialize(goodStored[index].policy));
    }
  };
  const auto bootPc = stored[0].stream.beginPc;
  // Every byte of the ownership trailer is checked, including policy and digest.
  for (unsigned offset = 0; offset < OWNED_UPLOAD_TRAILER; ++offset) {
    auto changed = installed;
    changed[header + bootPc + OWNED_UPLOAD_CAPACITY + offset] ^= 1;
    rejectOwned(changed);
  }
  auto padded = installed;
  padded[header + stored[0].stream.endPc] = 1;
  rejectOwned(padded);
  auto alias = installed;
  std::copy_n(alias.begin() + header + RomUpload::TABLE_PC + 16 * 3, 3,
              alias.begin() + header + RomUpload::TABLE_PC + 17 * 3);
  rejectOwned(alias);
  // Updating a digest does not make altered hooks, code or policy recognizable.
  auto resign = [&](std::vector<uint8_t>& image, const StoredUpload& upload) {
    const auto pc = upload.stream.beginPc;
    auto* payload = image.data() + header + pc;
    auto* trailer = payload + OWNED_UPLOAD_CAPACITY;
    const auto digest = UploadDigest(payload, upload.stream.endPc - pc, trailer);
    std::memcpy(trailer + 20, digest.data(), 32);
  };
  auto codeMismatch = installed;
  codeMismatch[header + stored[0].stream.blocks[2].payloadPc] ^= 1;
  resign(codeMismatch, stored[0]);
  rejectOwned(codeMismatch);
  for (size_t hook = 0; hook < HOOKS.size(); ++hook) {
    auto changed = installed;
    changed[header + stored[1].stream.blocks[hook + 1].payloadPc] ^= 1;
    resign(changed, stored[1]);
    rejectOwned(changed);
  }
  auto policyMismatch = installed;
  policyMismatch[header + stored[1].stream.beginPc + OWNED_UPLOAD_CAPACITY + 11] ^= 1;
  resign(policyMismatch, stored[1]);
  rejectOwned(policyMismatch);
  // Existing expanded space is opaque, even if filled with FF. Append beyond
  // all of it; never borrow old graphics/hack allocations for the patch.
  auto expanded = rom;
  expanded.resize(header + 0x100000, 0x5a);
  std::vector<uint8_t> expandedOutput;
  Check(BuildInitialRomImage(expanded, header, 16, playbackSong, config, bank, expandedOutput, error));
  Check(expandedOutput.size() == header + 0x200000);
  Check(std::equal(expanded.begin() + header + 0x80000, expanded.end(),
                   expandedOutput.begin() + header + 0x80000));
  Check(ReadOwnedRom(expandedOutput, header, stored, error));
  Check(std::all_of(stored.begin(), stored.end(), [](const StoredUpload& upload) {
    return upload.stream.beginPc >= 0x100000;
  }));
  const auto expandedOwned = expandedOutput;
  auto full = rom;
  full.resize(header + RomUpload::MAXIMUM_SIZE, 255);
  const auto beforeFailure = expandedOutput;
  Check(!BuildInitialRomImage(full, header, 16, playbackSong, config, bank, expandedOutput, error));
  Check(expandedOutput == beforeFailure);
  if (header == 0) {
    auto withHeader = rom;
    withHeader.insert(withHeader.begin(), 512, 0xa5);
    Check(BuildInitialRomImage(withHeader, 512, 16, playbackSong, config, bank, expandedOutput, error));
    Check(std::equal(withHeader.begin(), withHeader.begin() + 512, expandedOutput.begin()));
    Check(std::equal(installed.begin(), installed.end(), expandedOutput.begin() + 512));
  }
  OwnedSong reopened;
  Check(ReadOwnedSong(installed, header, 16, bank, reopened, error));
  Check(reopened.sequence == playbackSong && reopened.blobPc == goodStored[1].stream.beginPc &&
        CompatibilityPolicy::Serialize(reopened.policy) == CompatibilityPolicy::Serialize(config));
  std::vector<uint8_t> reused;
  Check(BuildUpdatedRomImage(installed, header, 16, playbackSong, config, bank, reused, error));
  Check(reused == installed);  // Exact no-op: no growth, pointer or metadata drift.
  auto onlyFootprint = [&](const std::vector<uint8_t>& before, const std::vector<uint8_t>& after, int slot) {
    Check(before.size() == after.size());
    RomUpload::Stream stream;
    Check(RomUpload::Read(before, header, slot, stream, error));
    const uint32_t begin = header + stream.beginPc;
    const uint32_t end = begin + OWNED_UPLOAD_BYTES;
    Check(std::equal(before.begin(), before.begin() + header + 0x7fdc, after.begin()));
    Check(std::equal(before.begin() + header + 0x7fe0, before.begin() + begin,
                     after.begin() + header + 0x7fe0));
    Check(std::equal(before.begin() + end, before.end(), after.begin() + end));
  };
  const CompatibilityPolicy::Config secondPolicy{CompatibilityPolicy::Mode::EarlyCapcomV1,
      CompatibilityPolicy::Source::UnSquadron, 120, true};
  Check(BuildUpdatedRomImage(installed, header, 17, playbackSong, secondPolicy, bank, reused, error));
  onlyFootprint(installed, reused, 17);
  Check(ReadOwnedSong(reused, header, 17, bank, reopened, error));
  Check(reopened.sequence == playbackSong &&
        CompatibilityPolicy::Serialize(reopened.policy) == CompatibilityPolicy::Serialize(secondPolicy));
  Check(ReadOwnedSong(reused, header, 16, bank, reopened, error));
  Check(CompatibilityPolicy::Serialize(reopened.policy) == CompatibilityPolicy::Serialize(config));
  const auto twoEnabled = reused;
  Check(BuildUpdatedRomImage(twoEnabled, header, 16, playbackSong, {}, bank, reused, error));
  onlyFootprint(twoEnabled, reused, 16);
  Check(ReadOwnedSong(reused, header, 16, bank, reopened, error));
  Check(reopened.sequence == playbackSong && reopened.policy.mode == CompatibilityPolicy::Mode::Stock);
  Check(ReadOwnedSong(reused, header, 17, bank, reopened, error));
  Check(CompatibilityPolicy::Serialize(reopened.policy) == CompatibilityPolicy::Serialize(secondPolicy));
  auto growing = playbackSong;
  growing.resize(CODE_BEGIN - 0x0d20, 0x17);
  const auto stockRestored = reused;
  Check(BuildUpdatedRomImage(stockRestored, header, 16, growing, config, bank, reused, error));
  onlyFootprint(stockRestored, reused, 16);
  Check(ReadOwnedSong(reused, header, 16, bank, reopened, error) && reopened.sequence == growing);
  const auto grown = reused;
  Check(BuildUpdatedRomImage(grown, header, 16, playbackSong, config, bank, reused, error));
  onlyFootprint(grown, reused, 16);
  Check(ReadOwnedSong(reused, header, 16, bank, reopened, error) && reopened.sequence == playbackSong);
  Check(BuildUpdatedRomImage(expandedOwned, header, 34, playbackSong, secondPolicy, bank, reused, error));
  onlyFootprint(expandedOwned, reused, 34);
  Check(std::equal(expandedOwned.begin() + header + 0x80000, expandedOwned.begin() + header + 0x100000,
                   reused.begin() + header + 0x80000));
  for (int selected = 16; selected < RomUpload::SLOT_COUNT; ++selected) {
    const auto policy = selected % 2 ? secondPolicy : config;
    Check(BuildUpdatedRomImage(installed, header, selected, playbackSong, policy, bank, reused, error));
    onlyFootprint(installed, reused, selected);
    Check(ReadOwnedSong(reused, header, selected, bank, reopened, error));
    Check(reopened.sequence == playbackSong &&
          CompatibilityPolicy::Serialize(reopened.policy) == CompatibilityPolicy::Serialize(policy));
  }
  // Rewrites work at the standard size ceiling because no expansion is needed.
  auto fullOwned = installed;
  fullOwned.resize(header + RomUpload::MAXIMUM_SIZE, 0x5a);
  UpdateRomHeader(fullOwned, header);
  Check(BuildUpdatedRomImage(fullOwned, header, 17, playbackSong, secondPolicy, bank, reused, error));
  onlyFootprint(fullOwned, reused, 17);
  Check(std::equal(fullOwned.begin() + header + 0x100000, fullOwned.end(),
                   reused.begin() + header + 0x100000));
  // Preserve loader's valid OR/mask alias bits in the table entry.
  auto pointerAlias = installed;
  pointerAlias[header + RomUpload::TABLE_PC + 16 * 3 + 1] |= 0x80;
  pointerAlias[header + RomUpload::TABLE_PC + 16 * 3 + 2] |= 0x84;
  UpdateRomHeader(pointerAlias, header);
  Check(BuildUpdatedRomImage(pointerAlias, header, 16, playbackSong, config, bank, reused, error));
  Check(reused == pointerAlias);
  const auto beforeReuseFailure = reused;
  const auto beforeReopenFailure = reopened;
  Check(!BuildUpdatedRomImage(codeMismatch, header, 16, playbackSong, config, bank, reused, error));
  Check(reused == beforeReuseFailure);
  Check(!BuildUpdatedRomImage(installed, header, 16, {}, config, bank, reused, error));
  Check(reused == beforeReuseFailure);
  growing.push_back(0x17);
  Check(!BuildUpdatedRomImage(installed, header, 16, growing, config, bank, reused, error));
  Check(reused == beforeReuseFailure);
  Check(!ReadOwnedSong(policyMismatch, header, 16, bank, reopened, error));
  Check(reopened.sequence == beforeReopenFailure.sequence && reopened.blobPc == beforeReopenFailure.blobPc &&
        CompatibilityPolicy::Serialize(reopened.policy) == CompatibilityPolicy::Serialize(beforeReopenFailure.policy));
  Check(!ReadOwnedSong(installed, header, 16, bankMismatch, reopened, error));
  Check(reopened.sequence == beforeReopenFailure.sequence);
  if (header == 0) {
    auto withHeader = installed;
    withHeader.insert(withHeader.begin(), 512, 0xa5);
    Check(BuildUpdatedRomImage(withHeader, 512, 16, playbackSong, config, bank, reused, error));
    Check(reused == withHeader);
  }
  std::cout << "ROM reuse: exact no-op, policy-preserving edits, stock restore, grow/shrink and rejection passed\n";
  // Optional private CPU fixture export; never overwrite an existing artifact.
  if (const auto* path = std::getenv("GTB_TEST_ROM_IMAGE")) {
    Check(!std::filesystem::exists(path) && std::filesystem::is_directory(std::filesystem::path(path).parent_path()));
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(installed.data()), installed.size());
    output.flush();
    Check(output.good());
    output.close();
    Check(!output.fail());
  }
  if (const auto* path = std::getenv("GTB_TEST_ROM_REUSED_IMAGE")) {
    Check(BuildUpdatedRomImage(installed, header, 26, playbackSong, secondPolicy, bank, reused, error));
    Check(!std::filesystem::exists(path) && std::filesystem::is_directory(std::filesystem::path(path).parent_path()));
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(reused.data()), reused.size());
    output.flush();
    Check(output.good());
    output.close();
    Check(!output.fail());
  }
  std::cout << "ROM storage: append-only allocation, ownership validation, preservation and rejection passed\n";
}
}

int main(int argc, char** argv) {
  try {
    TestRomUploads();
    if (const auto* rom = std::getenv("GTB_TEST_ROM")) {
      TestRomFixture(rom);
    }
    if (argc < 2) {
      throw std::runtime_error("at least one local stock SPC fixture is required");
    }
    using CompatibilityPolicy::Config;
    using CompatibilityPolicy::Mode;
    using CompatibilityPolicy::Source;
    using EarlyDriverPatch::InstallFresh;
    using EarlyDriverPatch::Reservation;
    const Reservation owned{0x3900, 0x3e00};
    const Config config{Mode::EarlyCapcomV1, Source::FinalFight, 88, false};
    std::vector<uint8_t> stock;
    std::string error;
    for (int fixture = 1; fixture < argc; ++fixture) {
      std::ifstream input(argv[fixture], std::ios::binary);
      const std::vector<uint8_t> spc{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
      Check(spc.size() >= 0x10180);
      stock.assign(spc.begin() + 256, spc.begin() + 256 + 65536);
      std::array<uint8_t, 128> dsp{};
      std::copy_n(spc.begin() + 0x10100, 128, dsp.begin());
      Reservation checked{};
      Check(EarlyDriverPatch::ValidateSnapshotReservation(stock, dsp, 0x3900, checked, error));
      Check(checked.begin == owned.begin && checked.end == owned.end);
      auto patched = stock;
      Check(InstallFresh(patched, owned, config, 0x80, error));
      Check(error.empty());
      auto expected = stock;
      const auto code = EarlyDriverPatch::Decode(EarlyDriverPatch::CODE_HEX);
      std::copy(code.begin(), code.end(), expected.begin() + 0x3900);
      for (const auto& hook : EarlyDriverPatch::HOOKS) {
        const auto bytes = EarlyDriverPatch::Decode(hook.replacement);
        std::copy(bytes.begin(), bytes.end(), expected.begin() + hook.address);
      }
      std::fill(expected.begin() + 0x3d00, expected.begin() + 0x3e00, 0);
      expected[0x3d17] = 255;
      expected[0x3df0] = 255;
      expected[0x3df3] = 88;
      expected[0x3df4] = 176;
      Check(patched == expected);
      std::vector<uint8_t> song(17, 0x17);
      for (unsigned track = 0; track < 8; ++track) {
        song[track * 2] = 0x0d;
        song[track * 2 + 1] = track == 0 ? 0x31 : 0x30;
      }
      song.insert(song.end(), {8, 0, 0x81, 0x17});
      if (fixture == 1) {
        if (const auto* rom = std::getenv("GTB_TEST_ROM")) {
          TestRomPlan(rom, spc, song);
        }
      }
      std::vector<uint8_t> preview{0x55};
      Check(EarlyDriverPatch::BuildSpc(spc, song, config, preview, error));
      auto expectedSpc = spc;
      std::copy(expected.begin(), expected.end(), expectedSpc.begin() + 256);
      std::copy(song.begin(), song.end(), expectedSpc.begin() + 256 + 0x0d20);
      Check(preview == expectedSpc);
      auto badSong = song;
      badSong.insert(badSong.end() - 1, {0x1a, 4, 1});
      Check(!EarlyDriverPatch::BuildSpc(spc, badSong, config, preview, error));
      Check(preview == expectedSpc);
      Check(!EarlyDriverPatch::BuildSpc(spc, song, Config{}, preview, error));
      Check(preview == expectedSpc);
      Check(!EarlyDriverPatch::BuildSpc(preview, song, config, preview, error));
      Check(preview == expectedSpc);
      Check(!EarlyDriverPatch::BuildSpc({}, song, config, preview, error));
      Check(preview == expectedSpc);
      Check(!InstallFresh(patched, owned, config, 0x80, error));
      Check(patched == expected);
    }
    auto reject = [&](std::vector<uint8_t> image, Reservation reservation, Config policy) {
      const auto before = image;
      Check(!InstallFresh(image, reservation, policy, 255, error));
      Check(!error.empty());
      Check(image == before);
    };
    // Any single-byte change in the complete fingerprint region must reject,
    // not just changes at the 21 overwritten hook sites.
    for (size_t address = EarlyDriverPatch::DRIVER_BEGIN; address < EarlyDriverPatch::DRIVER_END; ++address) {
      auto changed = stock;
      changed[address] ^= 1;
      reject(changed, owned, config);
    }
    for (size_t address = 0x3900; address < 0x3e00; ++address) {
      auto changed = stock;
      changed[address] = 0x42;
      reject(changed, owned, config);
    }
    reject({}, owned, config);
    reject(std::vector<uint8_t>(65535), owned, config);
    reject(std::vector<uint8_t>(65537), owned, config);
    reject(stock, {0x3901, 0x3e00}, config);
    reject(stock, {0x3900, 0x3dff}, config);
    reject(stock, {0, 65536}, config);
    reject(stock, owned, Config{});
    reject(stock, owned, {Mode::EarlyCapcomV1, Source::None, 88, false});
    // Synthetic shared sample keeps memory tests independent of song content.
    auto bank = stock;
    for (unsigned sample = 0; sample < 23; ++sample) {
      bank[0x5000 + sample * 4] = bank[0x5002 + sample * 4] = 0;
      bank[0x5001 + sample * 4] = bank[0x5003 + sample * 4] = 0x60;
    }
    bank[0x6000] = 3;
    std::array<uint8_t, 128> dsp{};
    dsp[0x5d] = 0x50;
    auto memoryCheck = [&](const std::vector<uint8_t>& image, const std::array<uint8_t, 128>& registers,
                           uint32_t end, bool expected) {
      Reservation reservation{1, 2};
      Check(EarlyDriverPatch::ValidateSnapshotReservation(image, registers, end, reservation, error) == expected);
      if (expected) {
        Check(reservation.begin == 0x3900 && reservation.end == 0x3e00 && error.empty());
      } else {
        Check(reservation.begin == 1 && reservation.end == 2 && !error.empty());
      }
    };
    for (uint32_t page = 0; page < 256; ++page) {
      for (uint32_t delay = 0; delay < 16; ++delay) {
        auto registers = dsp;
        registers[0x6d] = static_cast<uint8_t>(page);
        registers[0x7d] = static_cast<uint8_t>(delay | 0xf0);
        const uint32_t length = delay ? delay * 2048 : 4;
        bool collision = false;
        // Independent membership oracle: modular distance from buffer start.
        for (uint32_t address = 0x3900; address < 0x3e00; ++address) {
          collision |= ((address + 65536 - page * 256) % 65536) < length;
        }
        memoryCheck(bank, registers, 0x3900, !collision);
      }
    }
    for (unsigned sample = 0; sample < 23; ++sample) {
      auto changed = bank;
      changed[0x5001 + sample * 4] = 0x39;
      memoryCheck(changed, dsp, 0x3900, false);
      changed = bank;
      changed[0x5002 + sample * 4] = 1;
      memoryCheck(changed, dsp, 0x3900, false);
      changed = bank;
      changed[0x5000 + sample * 4] = 0xfa;
      changed[0x5001 + sample * 4] = 0xff;
      memoryCheck(changed, dsp, 0x3900, false);
    }
    auto unterminated = bank;
    std::fill(unterminated.begin() + 0x6000, unterminated.end(), 0);
    memoryCheck(unterminated, dsp, 0x3900, false);
    memoryCheck(bank, dsp, 0x3901, false);
    memoryCheck(bank, dsp, 0x0d2f, false);
    memoryCheck({}, dsp, 0x3900, false);
    auto wrongDirectory = dsp;
    wrongDirectory[0x5d] = 0x39;
    memoryCheck(bank, wrongDirectory, 0x3900, false);
    auto oneShot = bank;
    oneShot[0x6000] = 1;
    oneShot[0x5002] = 1;  // No loop flag: unused loop pointer is not dereferenced.
    memoryCheck(oneShot, dsp, 0x3900, true);
    auto echoBank = bank;
    for (unsigned index = 0; index < 32; ++index) {
      echoBank[0xd14 + index * 8] = 0x80;
      echoBank[0xd15 + index * 8] = 1;
    }
    for (unsigned preset = 0; preset < 256; ++preset) {
      const std::vector<uint8_t> selection{static_cast<uint8_t>(preset)};
      Check(EarlyDriverPatch::ValidateEchoPresets(echoBank, dsp, selection, error));
      auto collision = echoBank;
      collision[0xd14 + (preset % 32) * 8] = 0x39;
      Check(!EarlyDriverPatch::ValidateEchoPresets(collision, dsp, selection, error));
    }
    auto transitionDsp = dsp;
    transitionDsp[0x6d] = 0xf8;
    transitionDsp[0x7d] = 1;
    auto transitionBank = echoBank;
    transitionBank[0xd14] = 0x38;
    transitionBank[0xd15] = 0;
    Check(EarlyDriverPatch::EchoRangeFree(0xf8, 1));
    Check(EarlyDriverPatch::EchoRangeFree(0x38, 0));
    Check(!EarlyDriverPatch::ValidateEchoPresets(transitionBank, transitionDsp, {0}, error));
    Check(!EarlyDriverPatch::ValidateEchoPresets({}, dsp, {}, error));
    auto sequence = [](const std::vector<uint8_t>& commands) {
      std::vector<uint8_t> image(17, 0x17);
      for (unsigned track = 0; track < 8; ++track) {
        image[track * 2] = 0x0d;
        image[track * 2 + 1] = track == 0 ? 0x31 : 0x30;
      }
      image.insert(image.end(), commands.begin(), commands.end());
      return image;
    };
    auto inspect = [&](const std::vector<uint8_t>& image, bool expected) {
      EarlyDriverPatch::SequenceEffects effects{0x55, {99}};
      Check(EarlyDriverPatch::InspectSequenceEffects(image, effects, error) == expected);
      if (!expected) {
        Check(effects.activeMask == 0x55 && effects.echoPresets == std::vector<uint8_t>{99});
      } else {
        Check(error.empty() && effects.activeMask == 0x80);
      }
      return effects;
    };
    for (unsigned subtype = 0; subtype < 256; ++subtype) {
      inspect(sequence({8, 0, 0x1a, static_cast<uint8_t>(subtype), 0xff, 0x81, 0x17}), subtype < 4);
    }
    const auto effects = inspect(sequence({8, 0, 0x1b, 0x1a, 7, 0x81, 0x17}), true);
    Check(effects.echoPresets == std::vector<uint8_t>{7});
    inspect(sequence({8, 0, 0x81, 0x16, 0x0d, 0x31}), true);
    inspect(sequence({8, 0, 0x81, 0x16, 0x0d, 0x34}), false);
    inspect(sequence({0x16, 0x0d, 0x31}), false);
    inspect(sequence({0x20, 0x16, 0x0d, 0x31}), true);
    inspect(sequence({8, 0, 0x81, 0x16, 0x39, 0}), false);
    inspect(sequence({8, 0, 0x1a, 0}), false);
    inspect(sequence({8, 24, 0x81, 0x17}), false);
    inspect(sequence({0x81, 0x17}), false);
    inspect({}, false);
    auto badPointer = sequence({8, 0, 0x81, 0x17});
    badPointer[1] = 0x20;
    inspect(badPointer, false);
    // Initialization arithmetic and per-voice enable state across all inputs.
    for (const auto source : {Source::FinalFight, Source::UnSquadron}) {
      for (int volume = 0; volume < 256; ++volume) {
        for (int mask = 0; mask < 256; ++mask) {
          for (bool mono : {false, true}) {
            const Config policy{Mode::EarlyCapcomV1, source, static_cast<uint8_t>(volume), mono};
            const auto state = EarlyDriverPatch::InitialState(policy, static_cast<uint8_t>(mask));
            std::array<uint8_t, 256> expected{};
            for (int voice = 0; voice < 8; ++voice) {
              expected[0x10 + voice] = (mask & (1 << voice)) ? 255 : 0;
            }
            expected[0xf0] = 255;
            expected[0xf3] = static_cast<uint8_t>(volume);
            expected[0xf4] = static_cast<uint8_t>(volume * 2);
            expected[0xff] = mono ? 1 : 0;
            Check(state == expected);
          }
        }
      }
    }
    std::cout << s_checks << " early driver patch checks passed across " << argc - 1 << " fixtures\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
