# CPU playback qualification

The separate `../reference_snes9x_apu.cpp` SPC renderer accepts
`reference-apu input.spc output.pcm seconds [start-command]`. The optional command
is a decimal byte written to CPU-to-APU port 0; the default remains 251 for the
Goof Troop driver. Select another value only with a verified driver command map.
Invalid command arguments fail before output creation. This does not emulate a
game's full command sequence. Run `../reference_command_regression.py --exe EXE
--spc PRIVATE_SPC --out EXISTING_EMPTY_DIRECTORY` for argument and default-equivalence
controls. Source files and recordings must be supplied separately.

Independent of the application engine: boot a user-supplied unheadered ROM from reset in an
external local snsf9x/Snes9x-derived CPU/APU core, collect signed 16-bit stereo 32 kHz WAV,
and observe actual CPU loader entry, block acceptance, and return. No ROM, emulator source,
PCM, or game payload is included here. No SPC state is injected and no ROM code is patched.

## Build

Set `SNSF9X_SOURCE` to the external folder containing `SNESSystem.cpp` and `snes9x/`.
The supported source is [snsf9x](https://github.com/loveemu/snsf9x) at commit
`128cb0d500c98caa815da117eb0339873cf157ae`; the directory is its `snsf9x/` subfolder.
The emulator is not vendored here; obtain it separately and retain its license notices.
Qualification fingerprints the actual local sources rather than assuming a clean checkout.
Use local Visual Studio with C++ and CMake installed. Set `CMAKE_EXE` if CMake is not on PATH,
then run `build.cmd`. Build products and logs are under ignored `build/`.
The normal build generates one CPU translation unit in that directory; an exact source anchor
must exist before CMake adds a read-only pre-opcode observation callback. Other source files
compile directly from the external path. The external source is never edited.

For private register-write diagnosis only, configure a **separate** build with
`-DGTB_ENABLE_DSP_TRACE=ON` and set `GTB_PLAYBACK_DSP_TRACE_PATH` to a fresh CSV
path. The default build rejects that variable. The observer records frame,
host CPU cycle, native relative SPC clock, register address and value using the
external core's existing write hook. Diagnostic-only copies of two SPC translation
units observe elapsed synchronization epochs and reset segments; both exact
anchors must occur once. The trace adds an absolute SPC write clock within each
reset segment. That is not a DSP output-phase observation; dividing it into
32-clock bins alone does not prove which output sample received a register write.
Output aliases and
existing files reject before primary outputs; the trace is capped at one million
writes. Treat ROM-derived traces as private and do not publish them.
Run `dsp_trace_regression.py --exe DIAGNOSTIC_EXE --baseline-exe ORIGINAL_EXE
--rom PRIVATE_ROM --out EXISTING_EMPTY_DIRECTORY` to check exact PCM invariance,
trace shape, input preservation and output rejection. This diagnostic does not
change the editor's qualified binaries or approve sound fidelity.

Compare retained epoch-aware traces without generating another recording:

```text
python tests/emulator/dsp_trace_analysis.py --actual PRIVATE_ACTUAL.csv --control PRIVATE_CONTROL.csv --voice 4 --start 640 --stop 757
```

The stop frame is exclusive. The checker bounds input size and row count, checks
clock/frame ordering, and excludes global DSP registers from per-voice writes.
Unequal write counts remain visible; unequal key-on counts, frames or reset
segments prevent paired timing calculations. It prints only summary counts,
timing deltas and input hashes, never register values or source paths. Timing
bins are not DSP output-phase measurements and cannot approve audio fidelity.
`tests/test_dsp_trace_analysis.py` supplies synthetic rejection controls and is
automatically included by the normal engine test runner.

Diagnostic builds also accept `GTB_PLAYBACK_DSP_CLOCK_PATH` for a separate
`frame,reset_segment,dsp_clock,dsp_phase` CSV. It observes actual DSP run lengths
and phase resets without advancing the DSP or changing the existing state CSV.
The DSP clock counts processed clocks since its own reset, not SPC write-clock
epochs. Compare clocks only within corresponding DSP reset segments. This makes
the sampling time of frame-end state observations visible; an SPC snapshot
copies current registers rather than synchronizing them to a requested time.
The diagnostic build requires each DSP source observation anchor exactly once.
The regression above checks phase/count consistency, exact PCM invariance and
rejection of empty, existing or aliased clock outputs. Neither differing sample
times nor matching clocks alone establish an audible or causal explanation.

`GTB_PLAYBACK_DSP_ENVELOPE_PATH` additionally records sparse voice4 ENVX changes
observed after DSP phase16, with columns `frame,reset_segment,dsp_clock,envx`.
The recorded processed-clock count is consequently17 modulo32. A first value
is emitted after every DSP reset; unchanged sampled values need no extra row.
This is a read-only register observation, not an internal-envelope or PCM trace.
The observer caps output at two million events and checks the sampling phase.
The regression checks its schema/order, output rejection and PCM invariance.

`compare_envelope_events` in `dsp_trace_analysis.py` compares the sparse streams
at equal DSP times without shifting or aligning away differences. The caller
must establish corresponding reset origins and complete capture coverage for
the requested interval using the clock traces. The analyzer requires an initial
value, rejects malformed/nonmonotonic events and reports differing samples and
runs. Equal results still do not approve other voices, PCM or audible fidelity.

`GTB_PLAYBACK_DSP_EFFECTIVE_PATH` records relevant voice4/global register writes
at actual processed DSP clocks,with columns
`frame,reset_segment,dsp_clock,dsp_phase,address,value`. It preserves global
KON/KOFF values for other voices;those writes can affect pending note-on latches.
This observer runs after the core catches the DSP up and before the register
write. It neither advances the DSP nor changes the original write-trace schema.
Empty,existing and aliased outputs reject;the regression checks its schema,
phase/order and PCM invariance. All these traces are private game-derived data.
Frame-clock rows describe the END of each frame. A loader entry at frameN means
end-of-frameN observations may already belong to another song;use the previous
frame's clock to bound a same-song comparison and retain the original failure.

This target supports Windows x64. The legacy core misses MSVC `_M_X64` in its endian detection;
the target defines the recognized `__x86_64__` spelling. Defining `LSB_FIRST` alone leaves a
conflicting `MSB_FIRST` definition for the APU. Channel mask zero is applied explicitly because
the external wrapper initializes its cached mask to zero and would otherwise skip it.

## Run

Create a private manifest, then run:

```text
python qualify.py PRIVATE_MANIFEST.json --out PRIVATE_EMPTY_OUTPUT_DIRECTORY
```

ROM paths are relative to the current working directory, or absolute, with environment
variable expansion. The output directory must be empty. Example schema (supply your own
verified addresses, song slot, and fixtures):

```json
{
  "frames": 600,
  "watches": {"entry": "HEX_PC", "block": "HEX_PC", "return": "HEX_PC"},
  "cases": [
    {"name": "baseline", "rom": "PRIVATE_BASELINE", "slot": 16, "expect": "audible"},
    {"name": "relocated", "rom": "PRIVATE_RELOCATED", "slot": 16,
     "source_bank": 148, "expect": "audible", "pcm_equal": "baseline"},
    {"name": "larger", "rom": "PRIVATE_LARGER", "slot": 16,
     "expect": "audible", "pcm_different": "baseline"},
    {"name": "broken", "rom": "PRIVATE_MISSING_TERMINATOR", "slot": 16,
     "expect": "loader-rejected"},
    {"name": "muted", "rom": "PRIVATE_BASELINE", "slot": 16,
     "expect": "silent", "channel_mask": 0}
  ]
}
```

The configured entry must expose song ID in A.low. The block observation must occur after
header decode, with X=length and DP source pointer in WRAM `$10..$12`, Y=offset. These are
game-loader-specific conventions, not a generic SNES API. CSV values other than frame and
instruction are hexadecimal. Addresses and fixture provenance must be independently verified.

`report.json` separates PCM audibility, exact PCM equality, and loader success. Success requires
the selected song to reach the loader, accept a nonempty block, accept a zero-length final
block, and return. Defect-control success requires reaching the selected loader and failing
its completion checks; process crashes and timeouts fail the suite. A muted control must still
complete the loader and emit exactly zero-valued PCM. Each process has a 90-second timeout,
500-million-instruction limit, and one-million-trace-row limit; frame count is bounded to 3600.

`provenance.json` records external git commit and dirty status, hashes of local dependency
sources/headers, harness sources, CMake cache, generated CPU hook, executable, and generator
details. Reports use anonymous case labels; external stdout/stderr is not copied because it
may contain ROM metadata. Build logs and provenance can contain private local paths: keep all
generated evidence private. There is no automatic download or publication.

## Evidence limits

For bounded per-frame APU observations, set `GTB_PLAYBACK_APU_STATE_PATH` to a
new private CSV path. Existing files, empty paths and output aliases are rejected.
The trace has one row per frame (at most 3,600), raw RAM fields $B8/$BC,
extension fault/initialization fields, eight music/SFX stream pointers and each
voice's DSP sample/ADSR/gain/envelope registers (62 numeric columns total).
It uses read-only SPC snapshots, not destructive I/O reads, command injection
or game RAM edits. Interpret fields only against a verified driver fingerprint;
nonzero ownership alone does not prove audible SFX or takeover of a music voice.
`snapshot_regression.py` checks exact WAV invariance, frame/schema bounds,
invalid arguments, no-overwrite and unchanged source ROM for both observers.
Generated CSVs contain private game state and remain outside the public export.

All output paths (WAV, CPU trace, optional SPC and APU trace) must be new and
distinct from each other and the input ROM. Validation resolves existing parent
links, normalizes path spelling and treats Windows case variants as aliases.
Rejection happens before outputs are opened; existing evidence is never replaced.
The harness requires a C++17 compiler for filesystem path validation.

For opt-in controller input, `GTB_PLAYBACK_PAD1_FRAMES` accepts up to 64 ordered,
non-overlapping `start:end:mask` windows separated by commas. Frame bounds are
decimal, start-inclusive/end-exclusive; mask is hexadecimal (for example `1000`
for Start). Windows must lie within FRAMES; reserved low four mask bits must be
zero. Pad 1 is released outside windows. The stripped core has no controller
polling, so this supplies sampled `$4218/$4219` results before each frame, not
serial-controller or hardware timing emulation. It never changes game RAM or
injects APU commands. With the variable absent, no input registers are written.
Invalid schedules are rejected before output creation. Run
`python controller_regression.py --rom PRIVATE_ROM --out PRIVATE_EMPTY_DIRECTORY`
after creating the private empty directory to test validation and exact PCM
preservation for no-op schedules. Actual transition evidence must additionally
show the game's loader receiving and completing the subsequent song.
Controller acceptance uses explicit exceptions, not removable Python `assert`
statements; the checks remain active under `python -O`.

For an opt-in state capture, set both `GTB_PLAYBACK_SPC_PATH` (a new private
output file) and `GTB_PLAYBACK_SPC_FRAME` (zero-based frame less than FRAMES)
when invoking the executable. It captures the APU after that frame without
restarting the song. An existing capture or invalid/partial configuration is
rejected. SPC captures contain game data and must remain private. Unset both
variables for normal qualification. SPC does not preserve every internal DSP
phase, so this is a state-inspection artifact, not a complete emulator savestate.

Run `python snapshot_regression.py --rom PRIVATE_ROM --out PRIVATE_EMPTY_DIRECTORY`
to verify capture structure, unchanged PCM with capture enabled, overwrite
refusal, invalid configuration rejection and unchanged source-ROM hash.

This is actual game CPU execution in a locally modified, stripped emulator core. It is not
hardware qualification, a certified emulator build, a full graphical gameplay test, or proof
for any ROM/hack not supplied and exercised. A larger song producing different non-silent PCM
proves playback changed; it does not prove musical fidelity to an external reference. Exact
PCM equality is strict and can fail for valid relocations that alter cycle timing. The
channel-mask control tests audio detection, not the game's ability to handle a silent song.
