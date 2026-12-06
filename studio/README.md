# Goof Troop Boop Studio

### Track and channel numbers

The channel list shows both the stable editor track number and its ROM/ASM
channel: Track 1 is CH 7, Track 2 is CH 6, through Track 8 being CH 0.
Existing sessions, selections, mute/solo controls and track colors keep their
original track numbering. Use CH when comparing a song with its ASM header.

Group moves keep each note on its existing channel. Single-note placement can
choose another free channel. Group moves and loop resizing each use one Undo operation. If any part of a
group move or loop replacement fails, the entire operation is cancelled.

Releasing a held preview or pressing Stop cancels it even while its audio is
being generated or decoded. A newer preview replaces an older pending one.

Stop, New and Open also cancel pending song playback. If a song changes during
rendering, the stale render is discarded; press Play again for the updated song.

Songs loaded from a ROM or session can contain unlisted instrument numbers.
The channel list warns about these references without silently replacing them.
Session save/reopen preserves them. ASM import separately checks the target
sound bank and may require an explicit mapping. A successful render alone does
not prove that an unlisted instrument matches the original arrangement.

The desktop interface for Goof Troop Boop: a piano-roll music editor with
tracker, instrument inspector, playback controls, and file conversion menus.

## Editing

Open a compatible SPC or saved `.gtb` session. Select a track, then add or
select notes in the piano roll. The inspector changes note and track settings.
Drag a box around several notes to set all of their instruments at once, or
right-click a channel to set the instrument of every note on that track.
Use Ctrl+Z to undo and Ctrl+Shift+Z to redo. Save as `.gtb` to retain editor
extras such as ghost notes; export SPC for the game-compatible sequence.

The budget meter shows the sequence allocation. Ghost notes represent edits
that exceed byte allocation and must be adjusted before becoming part of the song.
Placement conflicts, such as a note longer than its available rest, are separate
errors: freeing bytes does not make an overlapping placement valid.
Use playback, mute, and solo to audition your changes before exporting.

## Sound compatibility

Stock Goof Troop sound behavior is the default. **File → Sound compatibility**
offers an experimental early-Capcom mode for the supported Final Fight and
U.N. Squadron profiles. Select the source profile, original header volume and
mono/stereo mode explicitly; these settings are saved in the `.gtb` session.
This changes sound-driver behavior, not the instrument mapping. Review imported
instruments separately and audition both editor playback and the exported ROM.

Early mode reserves memory for its driver extension and limits song data to
11,232 bytes. A ROM song that already owns this reservation retains that limit
when switched back to stock behavior, including after session save/reopen.
Unsupported drivers, soundbanks, commands or memory layouts are rejected.
Export a new ROM copy and keep your original; do not assume an arbitrary ROM
hack is compatible merely because its songs can be listed.

## Repairing extracted ASM

Import ASM to review its instrument mappings. If the file has damaged command
boundaries or addresses, choose **Compare with source ROM** (or **Choose source
ROM** when structural validation fails). Select the original game's local ROM.
The editor proposes changes only when it can establish source-byte evidence.

Review the displayed byte changes, then review the instruments before importing
the repaired copy. Cancel leaves the open song unchanged. Original ASM and ROM
files are never overwritten or uploaded. A source match does not prove musical
fidelity: audition the imported result and save it under a new filename.

Older Capcom driver variants have different command semantics and are not
eligible for this repair profile. An unknown or ambiguous source remains
rejected rather than being guessed.

## Running from source

Install dependencies with `npm ci`. `npm run dev` opens a read-only browser
preview. The desktop build requires the C++ engine, Qt Core and the VC++
runtime DLLs in `src-tauri/bin/` (`populate-sidecars.cmd` copies exactly that
set). Soundbanks are not staged by that helper; the app builds one from your
ROM on first run (see below), or set `GTB_SOUNDBANK` to a compatible SPC. A separate Studio checkout must set
`GTB_ENGINE_BIN` to the compiled engine directory (including its `Release` CLI).
Run `npm run tauri build -- --no-bundle` to build the desktop executable.

## Portable distribution

Portable packages and installers do not include a game soundbank. On first
run the app asks for your own Goof Troop (USA) ROM and builds the instrument
sounds (driver, samples and instrument tables) from it. Opening a Goof Troop
ROM does the same silently. The result is saved to
`%APPDATA%\Goof Troop Boop\soundbank.spc`, so later versions reuse it without
asking. File → Sound bank from ROM… rebuilds it. A `soundbank.spc` in the
executable's `bin/` directory, or `GTB_SOUNDBANK`, still takes precedence.
Keep ROMs, music packs and saved projects separate from the application package.

If no bank is supplied, startup explains how to provide one. File > Open can
still inspect an SPC; New requires a compatible bank template.

`make-portable.cmd` refuses to overwrite an existing `dist-portable/` directory.
It reads the product license from the parent directory; set `GTB_PRODUCT_LICENSE`
to an existing license file when using a separate Studio checkout.
Preserve or remove that directory explicitly before building another package.
It also requires the product license, bundled font license and
`package-notices/THIRD-PARTY-NOTICES.txt` before copying package contents.
Include applicable dependency license texts and notices with that file;
its presence alone does not establish redistribution rights.

## Tests

`npm test` runs browser and component tests. `npm run test:tauri` exercises the
actual desktop application; `npm run test:release` repeats that suite against
the release executable. Native tests require Python, WebView2, `tauri-driver`,
and a matching `msedgedriver`. Supply a local ROM with `GTB_TEST_ROM`.

Save regularly. Unsaved data cannot be recovered after a sidecar crash.
