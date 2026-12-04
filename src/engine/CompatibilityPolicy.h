#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>

#include "nlohmann/json.hpp"

// Explicit per-document playback/export policy. Parsing a policy does not
// validate a sound bank, install a driver, or authorize an output write.
namespace CompatibilityPolicy {

enum class Mode { Stock, EarlyCapcomV1 };
enum class Source { None, FinalFight, UnSquadron };

struct Config {
  Mode mode = Mode::Stock;
  Source source = Source::None;
  uint8_t headerVolume = 0;
  bool mono = false;
};

inline bool Parse(const nlohmann::json& input, Config& output, std::string& error) {
  auto fail = [&](const char* message) {
    error = message;
    return false;
  };
  if (!input.is_object() || !input.contains("mode") || !input["mode"].is_string()) {
    return fail("compatibility requires an object with a mode");
  }
  Config candidate;
  const auto mode = input["mode"].get<std::string>();
  if (mode == "stock") {
    if (input.size() != 1) {
      return fail("stock compatibility does not accept source settings");
    }
  } else if (mode == "early-capcom-v1") {
    if (input.size() != 4 || !input.contains("sourceProfile") ||
        !input.contains("headerVolume") || !input.contains("channelMode")) {
      return fail("early compatibility requires sourceProfile, headerVolume and channelMode only");
    }
    if (!input["sourceProfile"].is_string() || !input["channelMode"].is_string() ||
        !input["headerVolume"].is_number_integer()) {
      return fail("invalid compatibility setting type");
    }
    const auto source = input["sourceProfile"].get<std::string>();
    if (source == "final-fight") {
      candidate.source = Source::FinalFight;
    } else if (source == "un-squadron") {
      candidate.source = Source::UnSquadron;
    } else {
      return fail("unsupported compatibility source profile");
    }
    const auto channelMode = input["channelMode"].get<std::string>();
    if (channelMode != "stereo" && channelMode != "mono") {
      return fail("compatibility channelMode must be stereo or mono");
    }
    const auto& volume = input["headerVolume"];
    if (volume.is_number_unsigned()) {
      if (volume.get<uint64_t>() > 255) {
        return fail("compatibility headerVolume must be a byte");
      }
    } else if (volume.get<int64_t>() < 0 || volume.get<int64_t>() > 255) {
      return fail("compatibility headerVolume must be a byte");
    }
    candidate.mode = Mode::EarlyCapcomV1;
    candidate.headerVolume = volume.get<uint8_t>();
    candidate.mono = channelMode == "mono";
  } else {
    return fail("unsupported compatibility mode");
  }
  output = candidate;
  error.clear();
  return true;
}

// Use for a newly loaded document or session. Missing metadata means stock,
// never a remembered setting from another document or a guessed source game.
inline bool ReadNewDocumentPolicy(const nlohmann::json& document, Config& output, std::string& error) {
  if (!document.is_object()) {
    error = "document settings must be an object";
    return false;
  }
  const auto it = document.find("compatibility");
  if (it != document.end()) {
    return Parse(*it, output, error);
  }
  output = Config{};
  error.clear();
  return true;
}

inline nlohmann::json Serialize(const Config& config) {
  if (config.mode == Mode::Stock && config.source == Source::None &&
      config.headerVolume == 0 && !config.mono) {
    return {{"mode", "stock"}};
  }
  if (config.mode != Mode::EarlyCapcomV1 ||
      (config.source != Source::FinalFight && config.source != Source::UnSquadron)) {
    throw std::invalid_argument("invalid compatibility policy");
  }
  return {{"mode", "early-capcom-v1"},
          {"sourceProfile", config.source == Source::FinalFight ? "final-fight" : "un-squadron"},
          {"headerVolume", config.headerVolume}, {"channelMode", config.mono ? "mono" : "stereo"}};
}

}  // namespace CompatibilityPolicy
