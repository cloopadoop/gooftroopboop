#include "CompatibilityPolicy.h"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

using nlohmann::json;
using CompatibilityPolicy::Config;
using CompatibilityPolicy::Parse;
using CompatibilityPolicy::ReadNewDocumentPolicy;
using CompatibilityPolicy::Serialize;

namespace {
size_t s_checks = 0;
void Check(bool value) {
  ++s_checks;
  if (!value) {
    throw std::runtime_error("compatibility policy regression failed");
  }
}
}

int main() {
  try {
    Config config;
    std::string error;
    Check(Serialize(config) == json{{"mode", "stock"}});
    for (const auto* profile : {"final-fight", "un-squadron"}) {
      for (const auto* channel : {"stereo", "mono"}) {
        for (int volume = 0; volume <= 255; ++volume) {
          const json input = {{"mode", "early-capcom-v1"}, {"sourceProfile", profile},
                              {"headerVolume", volume}, {"channelMode", channel}};
          Check(Parse(input, config, error));
          Check(error.empty() && Serialize(config) == input);
          Config restored;
          Check(ReadNewDocumentPolicy(json{{"compatibility", Serialize(config)}}, restored, error));
          Check(Serialize(restored) == input);
        }
      }
    }
    const json valid = Serialize(config);
    std::vector<json> invalid = {nullptr, false, 1, "stock", json::array(), json::object(),
        json{{"mode", false}}, json{{"mode", "automatic"}}, json{{"mode", "stock"}, {"extra", 1}}};
    for (const auto* field : {"sourceProfile", "headerVolume", "channelMode"}) {
      auto value = valid;
      value.erase(field);
      invalid.push_back(value);
      value = valid;
      value[field] = nullptr;
      invalid.push_back(value);
    }
    for (const json& volume : {json(-1), json(256), json(1.0), json(true), json("58"),
                              json(std::numeric_limits<uint64_t>::max())}) {
      auto value = valid;
      value["headerVolume"] = volume;
      invalid.push_back(value);
    }
    for (const auto* field : {"mode", "sourceProfile", "channelMode"}) {
      auto value = valid;
      value[field] = "unrecognized-test-value";
      invalid.push_back(value);
    }
    auto extra = valid;
    extra["extra"] = 1;
    invalid.push_back(extra);
    for (const auto& input : invalid) {
      const auto before = Serialize(config);
      Check(!Parse(input, config, error));
      Check(!error.empty() && error.find("unrecognized-test-value") == std::string::npos);
      Check(Serialize(config) == before);
    }
    Check(ReadNewDocumentPolicy(json::object(), config, error));
    Check(Serialize(config) == json{{"mode", "stock"}});
    Check(Parse(valid, config, error));
    Check(ReadNewDocumentPolicy(json{{"compatibility", {{"mode", "stock"}}}}, config, error));
    Check(Serialize(config) == json{{"mode", "stock"}});
    Check(!ReadNewDocumentPolicy(json::array(), config, error));
    Check(!ReadNewDocumentPolicy(json{{"compatibility", nullptr}}, config, error));
    Config inconsistent;
    inconsistent.headerVolume = 1;
    bool rejected = false;
    try {
      Serialize(inconsistent);
    } catch (const std::invalid_argument&) {
      rejected = true;
    }
    Check(rejected);
    std::cout << s_checks << " compatibility policy checks passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
