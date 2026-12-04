#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <QByteArray>
#include <QCryptographicHash>

#include "CompatibilityPolicy.h"

// Authored SPC700 extension, fixed at $3900. This is not the game's driver.
// Payload SHA-256: 014aea42d9e4bd4545ae6c81b9878d722993d5254eca0496ac38ba2b641510cf
namespace EarlyDriverPatch {
constexpr uint32_t CODE_BEGIN = 0x3900;
constexpr uint32_t STATE_BEGIN = 0x3d00;
constexpr uint32_t RESERVATION_END = 0x3e00;
constexpr uint32_t DRIVER_BEGIN = 0x2c0;
constexpr uint32_t DRIVER_END = 0xcf7;
constexpr char DRIVER_SHA256[] = "43927a1f538f7da2801eb9fce117c8900545a39d02622c66eec1fc9723b9f1a7";
constexpr char CODE_HEX[] =
    "f5103d6095203dd5103d9029f5003d80a8102830c4a4e5ff3d2880f00ee4a42810d008e800d5103dd5203df5003d28cf"
    "04a4d5003d6ff5403d3025f5003d2804f01ef5303d1cd0019cd5103db004e8002f02e820c4a4f5003d28cf04a4d5003d"
    "6f0800300548ffbc287fd5303d2fd3d5203d6f1c1cc4a4f5003d28fb04a4d5003d6ff5003d2820f002e801c4a5e5ff3d"
    "2801d018f5003d2810f007f5103d48ff2f03f5103dfde4a3cfdd2f02e4a3eba53fcb0ce4a54801fde4a33fcb0c6ff580"
    "3df01f1cfdf5003d2840f007f5903d48ff2f03f5903dcfdd48fffdf5703dcfdd2f03f5703dc4a3e5ff3d2880d016e5f1"
    "3d3005e5f03d2f05e5f03d48fffde4a3cfddc4a35f8239f5903d6095a03dd5903d9009f5003d608840d5003d5f0039f5"
    "403d3017f5003d2808f00df5003d283fd5003de800d5903d5f36396fd5803d6fd5a03d6f9f5cc4a4f5003d28f704a4d5"
    "003d6f2de5ff3d3016aefde5f33d1ccfdd1cc5f43dfdf5b03dcfddd5703d6fae6fd5b03de5ff3d3005e5f43d2f02e8fe"
    "fdf5b03dcfddd5703d6f2de4b03008c808b004ae5f713aae5fb6082de4b03008c808b004ae5f533aae5fd9092de4b030"
    "08c808b004ae5f6139ae5fd2092de4b03008c808b004ae5f6f39ae5f41082de4b03008c808b004ae5f7339ae5f41080d"
    "2d6d20e4a42de4b03007c808b0033f073aaec4a4eeae8e40f4185fe10a0d2d6d20e4a42de4b0300bc808b007f4103003"
    "3f1f3aaec4a4eeae8e2df4105f35070d2d20e4b0300ac808b006ae8e205fbe39ae8efb10f4005f360b2de4b0302dc808"
    "b029ae2d3f3108eead00f012ad01f012ad02f011ad03f010e801c5fe3d6fd5c03d6f5f3c3a5f403a5f443aae5fe3092d"
    "e4b0300ac808b006ae287f5f2609ae5f26093f993bf40028015ff50b3f993bf408d0035f080c5f0e0c0d2d20e4b03029"
    "c808b0256de4a42df5c03dd50801f5903dd52001f50001283fc4a4f5003d28c004a4d50001aec4a4eeae8e6f0d2de4b0"
    "3016c808b012ae8e281f08a0d54002e3b9058d075fcb0c6fae8e5fd80a2de4b0300ac808b006ae80a8182f01ae609510"
    "025f4707e3b00cc808b008ad55900a8d542f06ad6190028d605f5c070d20e3b0172d4d9df504016808ceaeb00b8ec806"
    "f0114ba17c3d2ff68ec808f0064ba17c3d2ff65f990ce3b0212d4d9df503016808ceaeb015ad03f0035ff208ce8d043f"
    "0109f540028d075fcb0cad04f0035ff2085f00090de3b008c808b0048e5fc4078e09b3ba09b3bb5fc1070de3b02fc808"
    "b02be3b928f4103024e4b324bbf00fe4b348ff24bbc4bbe8008d5c3fd60cf538028d053fcb0ce4b38d4c3fd60c8ef410"
    "fd5fd1070de3b006c808b002e8008edb28d4206fe3b015c808b011dd80a4a8f0089006fde8005fe4065fdb06f4209aa9"
    "5fd706";

struct Hook {
  uint16_t address;
  const char* original;
  const char* replacement;
};
inline constexpr std::array<Hook, 21> HOOKS = {{
    {0x6d3, "f4209aa9", "5fd43c00"},
    {0x732, "2df410", "5ffd3a"},
    {0x743, "60951002", "5fed3b00"},
    {0x756, "ad6190028d60", "5f043c000000"},
    {0x7bb, "09b3ba09b3bb", "5f743c000000"},
    {0x7ce, "f410fd", "5f8a3c"},
    {0x7ea, "db28d420", "5fc43c00"},
    {0x850, "b608", "8a3a"},
    {0x85c, "2609", "6f3b"},
    {0x872, "d209", "ac3a"},
    {0x874, "d909", "9b3a"},
    {0x876, "e309", "393b"},
    {0x87c, "d80a", "cc3b"},
    {0x87e, "4108", "bd3a"},
    {0x880, "4108", "ce3a"},
    {0x8fc, "ad04d0f2", "5f463c00"},
    {0xade, "40f418", "5fdf3a"},
    {0xb32, "fb10f400", "5f1f3b00"},
    {0xbf1, "f4002801", "5f823b00"},
    {0xc04, "f408d006", "5f8c3b00"},
    {0xc8f, "c808f006", "5f1c3c00"},
}};

// The caller must prove ownership from the song/upload/sample memory map;
// fill bytes alone do not establish ownership. This primitive does not inspect
// ROM uploads, sequence operands, DSP sample/echo ranges or source instruments.
struct Reservation {
  uint32_t begin;
  uint32_t end;
};

inline QByteArray Decode(const char* hex) {
  return QByteArray::fromHex(QByteArray(hex));
}

inline std::array<uint8_t, 256> InitialState(const CompatibilityPolicy::Config& config, uint8_t activeMask) {
  std::array<uint8_t, 256> state{};
  for (unsigned voice = 0; voice < 8; ++voice) {
    if (activeMask & (1u << voice)) {
      state[0x10 + voice] = 255;
    }
  }
  state[0xf0] = 255;
  state[0xf3] = config.headerVolume;
  state[0xf4] = static_cast<uint8_t>(config.headerVolume * 2);
  state[0xff] = config.mono ? 1 : 0;
  return state;
}

// Fresh stock ARAM only: never guess how to restore or repatch a live session.
// All checks precede writes; any failure preserves the entire input image.
inline bool InstallFresh(std::vector<uint8_t>& aram, const Reservation& reservation,
                         const CompatibilityPolicy::Config& config, uint8_t activeMask, std::string& error) {
  auto fail = [&](const char* message) {
    error = message;
    return false;
  };
  if (aram.size() != 65536) {
    return fail("compatibility installation requires a complete ARAM image");
  }
  try {
    CompatibilityPolicy::Serialize(config);
  } catch (const std::invalid_argument&) {
    return fail("invalid compatibility policy");
  }
  if (config.mode != CompatibilityPolicy::Mode::EarlyCapcomV1) {
    return fail("compatibility installation requires explicit early-driver mode");
  }
  if (reservation.begin != CODE_BEGIN || reservation.end != RESERVATION_END) {
    return fail("compatibility code and state reservation is not exact");
  }
  const QByteArray driver(reinterpret_cast<const char*>(aram.data() + DRIVER_BEGIN), DRIVER_END - DRIVER_BEGIN);
  if (QCryptographicHash::hash(driver, QCryptographicHash::Sha256).toHex() != DRIVER_SHA256) {
    return fail("unsupported or already modified target sound driver");
  }
  for (uint32_t address = CODE_BEGIN; address < RESERVATION_END; ++address) {
    if (aram[address] != 0xff && aram[address] != 0) {
      return fail("compatibility reservation contains existing data");
    }
  }
  const auto code = Decode(CODE_HEX);
  if (code.size() != 1011 || CODE_BEGIN + code.size() > STATE_BEGIN ||
      QCryptographicHash::hash(code, QCryptographicHash::Sha256).toHex() !=
          "014aea42d9e4bd4545ae6c81b9878d722993d5254eca0496ac38ba2b641510cf") {
    return fail("invalid compatibility payload");
  }
  for (const auto& hook : HOOKS) {
    const auto original = Decode(hook.original);
    const auto replacement = Decode(hook.replacement);
    if (original.size() != replacement.size() || hook.address < DRIVER_BEGIN ||
        hook.address + original.size() > DRIVER_END ||
        QByteArray(reinterpret_cast<const char*>(aram.data() + hook.address), original.size()) != original) {
      return fail("target sound driver hook mismatch");
    }
  }
  auto candidate = aram;
  std::copy(code.begin(), code.end(), candidate.begin() + CODE_BEGIN);
  for (const auto& hook : HOOKS) {
    const auto replacement = Decode(hook.replacement);
    std::copy(replacement.begin(), replacement.end(), candidate.begin() + hook.address);
  }
  const auto state = InitialState(config, activeMask);
  std::copy(state.begin(), state.end(), candidate.begin() + STATE_BEGIN);
  aram.swap(candidate);
  error.clear();
  return true;
}
}  // namespace EarlyDriverPatch
