# Goof Troop Boop 0.1.2-beta.2 — Tester Notes

What this is: a piano-roll editor for Goof Troop's (SNES, Capcom) music.
Open a stock song dump (.spc), a saved session (.gtb), or start from
scratch; edit on the roll; export SPC / ROM / ASM / MIDI / WAV / MP3.

## Changes since 0.1.2-beta.1

- First run asks for your own Goof Troop (USA) ROM and builds the instrument
  sounds from it. They are saved in %APPDATA%\Goof Troop Boop, so later versions
  reuse them. File > Sound bank from ROM rebuilds them; opening a Goof Troop ROM
  sets them up automatically.
- Pressing Play again or editing while audio renders no longer stalls playback.
- The piano roll scrolls down to the lowest notes.

## Changes since 0.1.1

- Box-select several notes, then use the Instrument dropdown in the inspector
  to change the whole selection. Right-click a channel for Every note on this
  track. Both actions undo in one step.
- Group moves, resizing, tied-note/rest boundaries, ghost-note reclamation,
  selection tracking and save/reopen history have been hardened.
- ASM imports, relocated ROM songs and safe repeated ROM exports handle more
  supported layouts. Unsupported arrangements report a reason rather than guess.
- Playback, preview and audio export retain the game's DSP output without the
  extra player filter. Preview/render cancellation and crash recovery are safer.
- Generic MIDI conversion preserves held notes across tempo/volume changes,
  avoids cumulative timing drift, and rejects songs outside the sound-memory
  budget before replacing output. MIDI export retains the full tempo map.

Please try changing a selected group, Undo/Redo, save/reopen, then compare editor
playback with a newly exported ROM. Report the input file, steps and status-bar
message for anything that fails. Optional early compatibility still uses manually
mapped Goof Troop instruments; importing other games' samples is not included.

## Things that are intentional (not bugs)

- **Byte budget.** A song must fit the SNES sound memory set aside for
  music: normally 13,024 bytes; early compatibility mode reserves driver
  memory and allows 11,232 song bytes. An already-reserved ROM song keeps
  that smaller limit when restored to stock sound behavior. The meter in
  the top-right shows usage. Edits that don't fit become red dashed
  "ghost notes" instead of being applied. The ✨ button (Legalize)
  reclaims space, retries ghosts, and offers to discard the rest.
  Ctrl+Z restores a discard. Other rejected edits (overlaps, unplayable
  pitches) show the reason in the status bar instead.
- **Songs bigger than their slot.** Export → ROM moves a song that
  outgrew its original slot into newly appended space, expanding the ROM
  when needed within the supported 4 MB limit.
  Re-exporting the same slot reuses that space instead of growing the
  ROM again.
- **Optimize is conservative by proof.** Legalize only keeps byte
  reclaims when a before/after render is *byte-identical*. If it says
  "nothing to reclaim," no verified reduction was found; this does not
  prove that no smaller representation exists.
- **Shared melodies.** Some stock songs make several channels play the
  same data (the driver jumps between tracks). Changing or erasing a note
  in a shared section audibly changes every channel that uses it. Adding
  notes or changing instruments there only works on the track that stores
  the notes; the status bar names that track.
- **Loop points.** Songs loop mid-file (per the game's GOTO commands).
  Playback follows the real loop; the green marker in the loops lane
  shows where. Drawing a note past the loop point asks where it goes:
  - **Inside the loop.** The looped part gets longer and the note plays
    on every repeat. Every other channel's loop is extended by the same
    amount so they stay together.
  - **End the song here.** The song plays through once, then the note,
    then stops. If a loop can't be ended on every channel, nothing
    changes.
- **Saving vs exporting.** Save writes a `.gtb` session (keeps ghost
  notes and working state). Export → SPC writes the bare song.
  Export → ROM asks for *your own* Goof Troop ROM as the template and
  writes a new copy; nothing is bundled.
- **Optional early sound behavior.** File → Sound compatibility is an
  explicit experimental choice; stock is the default. Source profile,
  header volume and mono/stereo settings persist in sessions. This is not
  automatic instrument matching or a guarantee of original-game timbre.
  Unsupported bank/driver/memory layouts reject rather than guessing.

## Known limitations

- Windows only.
- One song open at a time; no tabs.
- The tracker view is read-mostly (click cells to select/add; no
  keyboard entry yet).
- Undo history does not survive closing the app.
- Over remote desktop, audio/playhead sync depends on what the remote
  audio stack reports. Local playback also depends on device latency;
  sample-exact visual synchronization is not guaranteed.

## Reporting bugs

Say what song you had open, what you did, and grab the status-bar text
(bottom-left) — engine errors surface there verbatim.
