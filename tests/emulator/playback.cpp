#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <cwctype>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <sstream>
#include <string>
#include <vector>

#include "SNESSystem.h"
#include "dsp_trace_hook.h"
#include "snes9x/snes9x.h"
#include "snes9x/65c816.h"
#include "snes9x/apu/apu.h"
#include "snes9x/apu/SNES_SPC.h"
#include "snes9x/memmap.h"

extern SNES_SPC* spc_core;

namespace {
std::ofstream g_trace;
std::vector<unsigned> g_watches;
uint64_t g_instructions = 0;
unsigned g_frame = 0;
uint64_t g_rows = 0;
std::ofstream g_dsp_trace;
uint64_t g_dsp_rows = 0;
int64_t g_spc_epoch_clock = 0;
unsigned g_spc_reset_segment = 0;

// Resolve existing parent links too: spelling differences must not allow an
// observer to overwrite the ROM, PCM or another trace. Validate before writes.
std::wstring OutputIdentity(const char* path) {
  if (!path || !*path) {
    throw std::runtime_error("Empty playback path");
  }
  auto result = std::filesystem::weakly_canonical(std::filesystem::absolute(path)).wstring();
#ifdef _WIN32
  for (auto& character : result) {
    character = static_cast<wchar_t>(std::towlower(character));
  }
#endif
  return result;
}

void ValidateOutputPaths(const char* rom, const std::vector<const char*>& outputs) {
  std::vector<std::wstring> identities{OutputIdentity(rom)};
  for (const auto* path : outputs) {
    const auto identity = OutputIdentity(path);
    if (std::filesystem::exists(path)) {
      throw std::runtime_error("Playback output already exists");
    }
    for (const auto& previous : identities) {
      if (identity == previous) {
        throw std::runtime_error("Playback paths alias");
      }
    }
    identities.push_back(identity);
  }
}

struct PadWindow {
  unsigned start;
  unsigned end;
  uint16_t mask;
};

std::vector<PadWindow> ParsePadSchedule(const char* value, unsigned long frames) {
  std::vector<PadWindow> windows;
  if (!value) {
    return windows;
  }
  const std::string text(value);
  if (text.empty() || text.size() > 2048 || text.back() == ',') {
    throw std::runtime_error("Invalid controller schedule");
  }
  std::istringstream entries(text);
  std::string entry;
  while (std::getline(entries, entry, ',')) {
    const auto first = entry.find(':');
    const auto second = entry.find(':', first == std::string::npos ? 0 : first + 1);
    if (first == std::string::npos || second == std::string::npos ||
        entry.find(':', second + 1) != std::string::npos || windows.size() >= 64) {
      throw std::runtime_error("Invalid controller schedule entry");
    }
    const auto start_text = entry.substr(0, first);
    const auto end_text = entry.substr(first + 1, second - first - 1);
    const auto mask_text = entry.substr(second + 1);
    if (start_text.empty() || end_text.empty() || mask_text.empty() ||
        start_text.find_first_not_of("0123456789") != std::string::npos ||
        end_text.find_first_not_of("0123456789") != std::string::npos ||
        mask_text.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
      throw std::runtime_error("Invalid controller schedule values");
    }
    const auto start = std::stoul(start_text);
    const auto end = std::stoul(end_text);
    const auto mask = std::stoul(mask_text, nullptr, 16);
    if (start >= end || end > frames || mask > 65535 || (mask & 15) != 0 ||
        (!windows.empty() && start < windows.back().end)) {
      throw std::runtime_error("Controller schedule outside bounds or overlapping");
    }
    windows.push_back({static_cast<unsigned>(start), static_cast<unsigned>(end), static_cast<uint16_t>(mask)});
  }
  return windows;
}

void Write32(std::ostream& output, uint32_t value) {
  for (unsigned i = 0; i < 4; ++i) {
    output.put(static_cast<char>(value >> (8 * i)));
  }
}

struct Audio : SNESSoundOut {
  std::ofstream stream;
  uint32_t bytes = 0;
  explicit Audio(const char* path) : stream(path, std::ios::binary) {
    if (!stream) {
      throw std::runtime_error("Cannot create WAV");
    }
    stream.write("RIFF", 4);
    Write32(stream, 0);
    stream.write("WAVEfmt ", 8);
    Write32(stream, 16);
    Write32(stream, 0x00020001);
    Write32(stream, 32000);
    Write32(stream, 128000);
    Write32(stream, 0x00100004);
    stream.write("data", 4);
    Write32(stream, 0);
  }
  void write(const void* samples, unsigned long count) override {
    stream.write(static_cast<const char*>(samples), count);
    bytes += count;
  }
  void Finish() {
    stream.seekp(4);
    Write32(stream, bytes + 36);
    stream.seekp(40);
    Write32(stream, bytes);
    stream.flush();
    if (!stream) {
      throw std::runtime_error("WAV write failed");
    }
  }
};
}

// Called immediately before opcode fetch. Observation never reads memory-mapped I/O.
void PlaybackObserve() {
  if (++g_instructions > 500000000ULL) {
    throw std::runtime_error("Instruction limit exceeded");
  }
  for (auto address : g_watches) {
    if ((Registers.PBPC & 0xffffff) == address) {
      if (++g_rows > 1000000) {
        throw std::runtime_error("Trace limit exceeded");
      }
      g_trace << g_frame << ',' << g_instructions << ',' << std::hex << address << ','
              << Registers.A.W << ',' << Registers.X.W << ',' << Registers.Y.W << ','
              << Registers.S.W << ',' << Registers.D.W << ','
              << static_cast<unsigned>(Memory.RAM[0x10]) << ','
              << static_cast<unsigned>(Memory.RAM[0x11]) << ','
              << static_cast<unsigned>(Memory.RAM[0x12]) << std::dec << '\n';
    }
  }
}

void PlaybackSpcEpoch(int elapsedClock) {
  if (g_dsp_trace.is_open()) {
    if (elapsedClock < 0) {
      throw std::runtime_error("Negative SPC observation epoch");
    }
    g_spc_epoch_clock += elapsedClock;
  }
}

void PlaybackSpcReset() {
  if (g_dsp_trace.is_open()) {
    g_spc_epoch_clock = 0;
    ++g_spc_reset_segment;
  }
}

void PlaybackDspWrite(int relativeClock, int address, int value) {
  PlaybackDspEffectiveWrite(address, value);
  if (!g_dsp_trace.is_open()) {
    return;
  }
  if (++g_dsp_rows > 1000000) {
    throw std::runtime_error("DSP write trace limit exceeded");
  }
  g_dsp_trace << g_frame << ',' << CPU.Cycles << ',' << relativeClock << ','
              << address << ',' << value << ',' << g_spc_reset_segment << ','
              << g_spc_epoch_clock + relativeClock << '\n';
}

namespace {
bool g_observe_dsp_clock = false;
uint64_t g_dsp_clock = 0;
unsigned g_dsp_clock_segment = 0;
int g_dsp_phase = 0;
std::ofstream g_dsp_envelope_trace;
std::ofstream g_dsp_effective_trace;
uint64_t g_effective_rows = 0;
int g_previous_envelope = -1;
uint64_t g_envelope_rows = 0;
}

void PlaybackDspReset() {
  if (g_observe_dsp_clock) {
    g_dsp_clock = 0;
    g_dsp_phase = 0;
    g_previous_envelope = -1;
    if (++g_dsp_clock_segment > 10000) {
      throw std::runtime_error("DSP clock reset limit exceeded");
    }
  }
}

void PlaybackDspAdvance(int clocks, int phase) {
  if (!g_observe_dsp_clock) {
    return;
  }
  if (clocks <= 0 || phase != g_dsp_phase || g_dsp_clock + clocks > 100000000) {
    throw std::runtime_error("Invalid DSP clock observation");
  }
  g_dsp_clock += clocks;
  g_dsp_phase = static_cast<int>(g_dsp_clock & 31);
}

void PlaybackDspEnvelope(int remainingClocks, int envelope) {
  if (!g_dsp_envelope_trace.is_open()) {
    return;
  }
  if (remainingClocks <= 0 || static_cast<uint64_t>(remainingClocks) > g_dsp_clock ||
      envelope < 0 || envelope > 127) {
    throw std::runtime_error("Invalid DSP envelope observation");
  }
  const auto clock = g_dsp_clock - remainingClocks + 1;
  if ((clock & 31) != 17) {
    throw std::runtime_error("Unexpected DSP envelope observation phase");
  }
  if (envelope != g_previous_envelope) {
    if (++g_envelope_rows > 2000000) {
      throw std::runtime_error("DSP envelope observation limit exceeded");
    }
    g_dsp_envelope_trace << g_frame << ',' << g_dsp_clock_segment << ',' << clock << ',' << envelope << '\n';
    g_previous_envelope = envelope;
  }
}

void PlaybackDspEffectiveWrite(int address, int value) {
  if (!g_dsp_effective_trace.is_open()) {
    return;
  }
  if (!((address >= 0x40 && address <= 0x49) || address == 0x2d || address == 0x3d ||
      address == 0x4c || address == 0x5c || address == 0x6c)) {
    return;
  }
  if (++g_effective_rows > 1000000 || value < 0 || value > 255) {
    throw std::runtime_error("Invalid or unbounded effective DSP observation");
  }
  g_dsp_effective_trace << g_frame << ',' << g_dsp_clock_segment << ',' << g_dsp_clock << ','
                        << g_dsp_phase << ',' << address << ',' << value << '\n';
}

int main(int argc, char** argv) {
  try {
    if (argc < 6) {
      throw std::runtime_error("Usage: cpu_playback ROM WAV TRACE FRAMES CHANNEL_MASK [PC_HEX ...]");
    }
    const auto frames = std::stoul(argv[4]);
    const auto mask = std::stoul(argv[5], nullptr, 0);
    if (frames == 0 || frames > 3600 || mask > 255) {
      throw std::runtime_error("Invalid bounds");
    }
    const char* pad_schedule_text = std::getenv("GTB_PLAYBACK_PAD1_FRAMES");
    const auto pad_windows = ParsePadSchedule(pad_schedule_text, frames);
    const char* snapshotPath = std::getenv("GTB_PLAYBACK_SPC_PATH");
    const char* snapshotFrameText = std::getenv("GTB_PLAYBACK_SPC_FRAME");
    const char* statePath = std::getenv("GTB_PLAYBACK_APU_STATE_PATH");
    const char* dspTracePath = std::getenv("GTB_PLAYBACK_DSP_TRACE_PATH");
    const char* dspClockPath = std::getenv("GTB_PLAYBACK_DSP_CLOCK_PATH");
    const char* dspEnvelopePath = std::getenv("GTB_PLAYBACK_DSP_ENVELOPE_PATH");
    const char* dspEffectivePath = std::getenv("GTB_PLAYBACK_DSP_EFFECTIVE_PATH");
#ifndef GTB_ENABLE_DSP_TRACE
    if (dspTracePath || dspClockPath || dspEnvelopePath || dspEffectivePath) {
      throw std::runtime_error("DSP trace requires an explicitly enabled diagnostic build");
    }
#endif
    std::vector<const char*> outputPaths{argv[2], argv[3]};
    if (snapshotPath) {
      outputPaths.push_back(snapshotPath);
    }
    if (statePath) {
      outputPaths.push_back(statePath);
    }
    if (dspTracePath) {
      outputPaths.push_back(dspTracePath);
    }
    if (dspClockPath) {
      if (!*dspClockPath) {
        throw std::runtime_error("Empty DSP clock output");
      }
      outputPaths.push_back(dspClockPath);
    }
    if (dspEnvelopePath) {
      if (!*dspEnvelopePath) {
        throw std::runtime_error("Empty DSP envelope output");
      }
      outputPaths.push_back(dspEnvelopePath);
    }
    if (dspEffectivePath) {
      if (!*dspEffectivePath) {
        throw std::runtime_error("Empty effective DSP output");
      }
      outputPaths.push_back(dspEffectivePath);
    }
    ValidateOutputPaths(argv[1], outputPaths);
    if (statePath) {
      if (!*statePath || std::ifstream(statePath).good() ||
          std::string(statePath) == argv[1] || std::string(statePath) == argv[2] ||
          std::string(statePath) == argv[3] || (snapshotPath && std::string(statePath) == snapshotPath)) {
        throw std::runtime_error("Invalid or existing APU state output");
      }
    }
    unsigned long snapshotFrame = 0;
    if ((snapshotPath != nullptr) != (snapshotFrameText != nullptr)) {
      throw std::runtime_error("Snapshot path and frame must both be supplied");
    }
    if (snapshotPath) {
      const std::string text(snapshotFrameText);
      if (!*snapshotPath || text.empty() || text.find_first_not_of("0123456789") != std::string::npos) {
        throw std::runtime_error("Invalid snapshot configuration");
      }
      snapshotFrame = std::stoul(text);
      if (snapshotFrame >= frames || std::ifstream(snapshotPath).good()) {
        throw std::runtime_error("Snapshot frame out of bounds or output already exists");
      }
    }
    for (int i = 6; i < argc; ++i) {
      g_watches.push_back(std::stoul(argv[i], nullptr, 16));
    }
    std::ifstream input(argv[1], std::ios::binary);
    if (!input) {
      throw std::runtime_error("Cannot open ROM");
    }
    std::vector<uint8_t> rom((std::istreambuf_iterator<char>(input)), {});
    if (rom.size() < 0x8000 || rom.size() > 0x400000 || rom.size() % 0x8000 != 0) {
      throw std::runtime_error("Expected unheadered ROM, 32 KiB aligned, at most 4 MiB");
    }
    std::ofstream stateTrace;
    std::ofstream dspClockTrace;
    if (dspEffectivePath) {
      g_dsp_effective_trace.open(dspEffectivePath);
      if (!g_dsp_effective_trace) {
        throw std::runtime_error("Cannot create effective DSP trace");
      }
      g_dsp_effective_trace << "frame,reset_segment,dsp_clock,dsp_phase,address,value\n";
      g_observe_dsp_clock = true;
    }
    if (dspEnvelopePath) {
      g_dsp_envelope_trace.open(dspEnvelopePath);
      if (!g_dsp_envelope_trace) {
        throw std::runtime_error("Cannot create DSP envelope trace");
      }
      g_dsp_envelope_trace << "frame,reset_segment,dsp_clock,envx\n";
      g_observe_dsp_clock = true;
    }
    if (dspClockPath) {
      dspClockTrace.open(dspClockPath);
      if (!dspClockTrace) {
        throw std::runtime_error("Cannot create DSP clock trace");
      }
      dspClockTrace << "frame,reset_segment,dsp_clock,dsp_phase\n";
      g_observe_dsp_clock = true;
    }
    if (dspTracePath) {
      g_dsp_trace.open(dspTracePath);
      if (!g_dsp_trace) {
        throw std::runtime_error("Cannot create DSP write trace");
      }
      g_dsp_trace << "frame,host_cpu_cycle,relative_spc_clock,address,value,reset_segment,absolute_spc_clock\n";
    }
    if (statePath) {
      stateTrace.open(statePath);
      if (!stateTrace) {
        throw std::runtime_error("Cannot create APU state trace");
      }
      stateTrace << "frame,ram_b8,ram_bc,extension_fault,ram_3df0,ram_3df3";
      for (unsigned voice = 0; voice < 8; ++voice) {
        stateTrace << ",music_ptr" << voice << ",sfx_ptr" << voice;
        stateTrace << ",srcn" << voice << ",adsr1_" << voice << ",adsr2_" << voice
                   << ",gain" << voice << ",envx" << voice;
      }
      stateTrace << '\n';
    }
    g_trace.open(argv[3]);
    if (!g_trace) {
      throw std::runtime_error("Cannot create trace");
    }
    g_trace << "frame,instruction,pc,a,x,y,s,d,ram10,ram11,ram12\n";
    Audio audio(argv[2]);
    SNESSystem system;
    system.SoundInit(&audio);
    if (!system.Load(rom.data(), static_cast<uint32>(rom.size()), nullptr, 0)) {
      throw std::runtime_error("ROM load rejected");
    }
    system.soundEnableFlag = static_cast<uint8>(mask);
    // The wrapper's cached mask starts at zero; explicitly apply zero as well.
    S9xSetSoundControl(static_cast<uint8>(mask));
    for (g_frame = 0; g_frame < frames; ++g_frame) {
      if (pad_schedule_text) {
        uint16_t pad = 0;
        for (const auto& window : pad_windows) {
          if (window.start <= g_frame && g_frame < window.end) {
            pad = window.mask;
            break;
          }
        }
        // This stripped core lacks auto-joypad polling. Supply only the sampled
        // pad-1 result registers; do not mutate game RAM or inject an APU command.
        Memory.FillRAM[0x4218] = static_cast<uint8>(pad);
        Memory.FillRAM[0x4219] = static_cast<uint8>(pad >> 8);
      }
      system.CPULoop();
      if (dspClockPath) {
        dspClockTrace << g_frame << ',' << g_dsp_clock_segment << ',' << g_dsp_clock << ','
                      << g_dsp_phase << '\n';
      }
      if (statePath) {
        // Save a read-only snapshot instead of reading destructive APU I/O.
        // Raw driver fields are observations, not generic SFX semantics.
        std::vector<uint8_t> image(SNES_SPC::spc_file_size, 0);
        SNES_SPC::init_header(image.data());
        spc_core->save_spc(image.data());
        stateTrace << g_frame << ',' << static_cast<unsigned>(image[0x1b8]) << ','
                   << static_cast<unsigned>(image[0x1bc]) << ',' << static_cast<unsigned>(image[0x3efe]) << ','
                   << static_cast<unsigned>(image[0x3ef0]) << ',' << static_cast<unsigned>(image[0x3ef3]);
        for (unsigned voice = 0; voice < 8; ++voice) {
          const unsigned music = image[0x100 + voice] | (image[0x108 + voice] << 8);
          const unsigned sfx = image[0x150 + voice] | (image[0x158 + voice] << 8);
          stateTrace << ',' << music << ',' << sfx;
          for (unsigned reg = 4; reg <= 8; ++reg) {
            stateTrace << ',' << static_cast<unsigned>(image[0x10100 + voice * 16 + reg]);
          }
        }
        stateTrace << '\n';
      }
      if (snapshotPath && g_frame == snapshotFrame) {
        std::vector<uint8_t> image(SNES_SPC::spc_file_size, 0);
        SNES_SPC::init_header(image.data());
        spc_core->save_spc(image.data());
        std::ofstream snapshot(snapshotPath, std::ios::binary);
        snapshot.write(reinterpret_cast<const char*>(image.data()), image.size());
        snapshot.flush();
        if (!snapshot) {
          throw std::runtime_error("Snapshot write failed");
        }
      }
    }
    audio.Finish();
    if (dspEffectivePath) {
      g_dsp_effective_trace.flush();
      if (!g_dsp_effective_trace) {
        throw std::runtime_error("Effective DSP trace write failed");
      }
    }
    if (dspEnvelopePath) {
      g_dsp_envelope_trace.flush();
      if (!g_dsp_envelope_trace) {
        throw std::runtime_error("DSP envelope trace write failed");
      }
    }
    if (dspClockPath) {
      dspClockTrace.flush();
      if (!dspClockTrace) {
        throw std::runtime_error("DSP clock trace write failed");
      }
    }
    if (dspTracePath) {
      g_dsp_trace.flush();
      if (!g_dsp_trace) {
        throw std::runtime_error("DSP write trace failed");
      }
    }
    if (statePath) {
      stateTrace.flush();
      if (!stateTrace) {
        throw std::runtime_error("APU state trace write failed");
      }
    }
    g_trace.flush();
    if (!g_trace) {
      throw std::runtime_error("Trace write failed");
    }
    std::cout << "frames=" << frames << " instructions=" << g_instructions
              << " pcm_bytes=" << audio.bytes << " watched_hits=" << g_rows
              << " final_pc=" << std::hex << Registers.PBPC << std::dec << '\n';
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
