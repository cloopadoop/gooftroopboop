#pragma once

// Native SPC timestamp is relative to its current synchronization epoch.
// Track elapsed epochs and resets without reading or modifying APU/DSP state.
void PlaybackDspWrite(int relativeClock, int address, int value);
void PlaybackSpcEpoch(int elapsedClock);
void PlaybackSpcReset();
void PlaybackDspAdvance(int clocks, int phase);
void PlaybackDspReset();
void PlaybackDspEnvelope(int remainingClocks, int envelope);
void PlaybackDspEffectiveWrite(int address, int value);
#define SPC_DSP_WRITE_HOOK PlaybackDspWrite
