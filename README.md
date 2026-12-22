# Chordsmith (MPC VST Plugin)

> **MPC OS.** From 1.0.2, this works on **MPC OS 2.x and 3.x**: its skin is written in the MPC OS 2.x format, which 3.x reads
> too. The skin is checked against MPC OS 2.15.1's own skins; it has not been tried on a 2.x unit yet. The
> [catalog](https://open-mpc.github.io/) shows which MPC OS each release works on. Earlier releases are 3.x only.
> See [MPC OS 2.x vs 3.x](https://github.com/open-mpc/mpc-vst-plugins#mpc-os-2x-vs-3x) in the main repo.

A chord tool for Akai MPC OS standalone devices (MPC Live/One/X/Key, Force), built as a native VST2
instrument for MPC's own plugin host, with its own screen skin and Q-Links. Pick a key and scale (or a
chord set, or eight chords of your own), and pads or keys play full chords; or build chords from a root and
held type and extension buttons, and play them strummed, arpeggiated or in a rhythm in time with the project.
It all runs on the device.

**Status:** passes the offline tests (x86, ASan/UBSan), builds for armhf, and every function has been run
on an MPC Key 37 (firmware 3.9.1.2) from the screen, pads and keys.

![Chordsmith on the device: pads, keys, chord sets, the chord builder, voicings, chord buttons, arpeggios and patterns, MIDI out](docs/chordsmith.gif)

The same tour as a video, recorded from the device screen while the pads, keys and touchscreen were driven
from a script: [docs/chordsmith.mp4](docs/chordsmith.mp4) (two minutes, with captions).

## What it does

- **PLAY**: **PLAY FROM** picks what plays the chords (PADS, KEYS, the chord BUTTONS, or PADS+KEYS, the
  default: notes from PAD 1 NOTE to 15 above it play the pads' chords and every other note plays as a key,
  so pads and a keybed both work without changing anything), and the
  **PREVIEW SYNTH** switch and the output line at the bottom say where they go ("PREVIEW SYNTH + MIDI OUT
  CH 2"). **ALL OFF**, next to the PLAYED line, is ALL NOTES OFF. KEY + SCALE (major, minor, harmonic/melodic minor, the modes) gives eight chords: the seven
  diatonic chords and the tonic an octave up, as triads, 7ths, 9ths, sus2, sus4 or **POWER** chords (a sus is
  built on each degree's root, so every pad is a real sus chord). A power chord is root, 5th and octave, the
  guitar's "5" chord: always a perfect 5th (B5 in C is B F# B), played in that shape whatever VOICING and
  INVERSION say (voice leading only picks its octave, BASS NOTE still adds the root below), and a black key
  leaves it as it is. CHORDS FROM = SET swaps
  them for one of 20 progression sets (Pop Axis, Neo Soul, Jazz ii-V-I, Lo-Fi, Trap Minor, Andalusian, …),
  transposed to the key. Each set has its own mode (Minor Pop is in minor, Dorian Groove in Dorian), which
  spells its names (Ab, Eb, Bb in C minor, not G#, D#, A#; Db7 for Jazz's tritone sub; Ebm, not D#m, with KEY
  = Eb) and colours its black keys. CHORDS FROM = **CUSTOM** is a chord builder: eight chords of your own, one per pad
  (and per white key with PLAY FROM = KEYS), saved with the project. Tap a tile (or step EDIT) to pick the
  pad, then step ROOT and CHORD (44 qualities, from a major triad to m11 and 13, and 5 for a power chord); **COPY** takes the chords
  SCALE or SET last showed (remembered with the project), as a starting point to change a chord or two. The tiles sit like the pad bank
  (pads 1-4 along the bottom, 5-8 above), numbered, or lettered C-B on the keys; a chord's tile lights while
  it sounds, whether a pad, a key or a tap played it, and tapping a lit tile plays it again. Under them, the
  PLAYED line lists the last chords, newest first, and the bottom line names what just played, note by
  note, spelled from the chord (Cdim is C Eb Gb). Note names use MPC's octave numbers, as its pads and
  keybed do: 36 = C1 (pad 1 by default), 60 = C3. A note that isn't a pad (PLAY FROM = PADS) plays nothing and the bottom line says so: `NOTE 72 IS
  NOT A PAD 36-51: SET PAD 1 NOTE`. Once Chordsmith's own notes come back into its track, the output line
  adds `PORT ON`: MPC has the port enabled. With PREVIEW SYNTH's AUTO OFF switched on (it is off by default), the preview synth
  then goes quiet, and the line reads `MIDI OUT CH 2, PORT ON (PREVIEW AUTO OFF)`.
- **VOICE**: close, drop 2, drop 3 or spread voicings, inversions, octave, a bass note, and **voice
  leading** (each chord takes the inversion nearest the last one; pad 8, the tonic an octave up, stays an
  octave above pad 1). Voice leading keeps the chord's root as the lowest note and moves only the notes above
  it (the root goes to the nearest root below them, between E1 and B2 at OCTAVE 0), so Am7 after C is A C E G,
  not C E G A, which sounds as C6. With BASS NOTE on, the added bass is the root, as before. Strum (0-100 ms between notes, up or
  down) and played or fixed velocity.
- **BUTTONS**: with PLAY FROM = BUTTONS, build each chord from a root and buttons, the way a chord keyboard
  works: hold a chord type (DIM, MIN, MAJ, SUS4) and any extensions (6, m7, maj7, 9) and play a root. With no
  type held the screen's CHORD TYPE applies (it also has POWER, which has no pad: every root then plays its
  power chord, C5, until a type pad is held; an extension adds to it, C5(7), and a 9 brings no 7th); AUTO is the chord KEY/SCALE gives that root, so plain roots
  play in key, at the PLAY tab's EXTENSION (triad, 7th, 9th, sus2, sus4, power) unless an extension is held or
  switched on, which then adds to the triad. The screen's ADD switches add to whatever is held. The chord
  tiles don't light in this mode, since they show CHORDS FROM, not the root pads' chords. The hint line
  maps the pads: `1-4 ADD 6 m7 M7 9, 5-8 DIM m MAJ SUS4, 9+ ROOTS`. Changing buttons, CHORD TYPE or an ADD
  switch while you hold a root re-chords it, sending only the notes that change, and an arp or pattern
  carries on in time (a latched chord stays as it was). Combinations add up: MAJ + 9 is maj9, MIN + 6 + 9 is m6/9, a 9 alone brings the key's 7th
  with it. With **PAD BUTTONS** on, pads 1-4 are the extensions, pads 5-8 the chord types and pads 9-16 the
  roots I-vii and I an octave up; keys play the chord on their own note. **LATCH** keeps a chord sounding
  after you let go, until the next one; pressing the key or pad that holds it again stops it (the bottom line
  says `STOPPED`), unless other buttons are held, so that it would play another chord: then it plays that one. **ONE CHORD** (on by default, here and on PERFORM) plays one chord at a time: a new chord
  ends the one held, and letting it go brings back the newest chord still held, as a mono synth does with
  notes. Off, every key held sounds its own chord.
- **PERFORM**: how a chord is played, in time with the project tempo: all at once (CHORD), loosely
  (SLOP), arpeggiated up, down or up/down, run across four octaves (HARP), or as one of three rhythms
  (PATTERN 1-3), at 1/4 to 1/32 notes. While MPC plays, the arp, harp and patterns run on the song
  position: steps land on the project's grid and a pattern sits on the bar, whenever the chord comes in.
  A chord played just before a grid line waits for it (up to a 1/32); one played further off sounds at
  once and the next steps follow the grid. Stopped, they run on their own clock from the first chord.
  RATE and tempo changes take effect on the next step. One arp, harp or pattern plays at a time: a new
  chord takes it over in the same rhythm. Stopping MPC ends a latched arp, harp or pattern (a latched
  CHORD or SLOP chord keeps sounding). PERFORM itself applies from the next chord played. The **VOICING** dial walks the chord through its inversions: each
  step up moves the lowest note up an octave, each step down the top note down, and a bass note stays put.
  BASS CHANNEL sends the bass note on its own MIDI channel, for a separate bass sound. Keep it off the
  channel your keys use: the stepper shows `= KEYS' CH` if it is on it (the same echo trap as MIDI CHANNEL,
  below).
- **SETUP**: PAD 1 NOTE (shown with its name, `36 C1`; pads 1-8 play the chords from it, pads 9-16 the same chords an octave up; press
  **LEARN** and hit pad 1 to set it from the pad itself), the
  MIDI channel (2 by default; see below), ALL NOTES OFF, the port status, and the **preview synth** level:
  with PREVIEW SYNTH on (the default) Chordsmith plays its chords itself on a simple electric-piano-ish
  synth, so you can try it without routing anything. **AUTO OFF** (off by default) turns it quiet by itself
  once Chordsmith's notes come back into its track, which means the MIDI port is on in MPC; ALL NOTES OFF
  doesn't bring it back. Turn AUTO OFF off to keep hearing it, or PREVIEW SYNTH off to never hear it. The SETUP Q-Links are the preview synth, its level, KEY MAP and SPLIT POINT; PAD 1 NOTE and
  the MIDI channel are only on their steppers, so a brushed knob can't move them. PLAY FROM = KEYS plays chords from the MPC's keybed (MPC Key 37/61) or any MIDI keyboard on
  the track; MPCs without keys just leave it on PADS. Two key maps:
  - **WHITE 1-8**: as WHITE KEYS, except C4 (note 72, the C above the C3 octave) plays chord 8.
  - **WHITE KEYS**: C-B play chords 1-7 of whatever is loaded (scale or set), in any octave. Chord 8 has no
    key here (every C is chord 1); it is on pad 8 with PLAY FROM = PADS+KEYS.
    Each black key plays the chord to its left with more colour: a triad gets its 7th, a 7th or 6th chord
    its 9th, an add9 its 7th (picked from the scale, or the set's mode, where they fit: Cm7 in Minor Pop,
    not CmMaj7; a maj7 always takes the natural 9th). A 9th goes back to the triad, except an altered one
    (7b9, 7#9), which stays. CUSTOM chords are coloured from their quality: b7 for minor, dominant, dim and
    sus chords, maj7 for major ones.
  - **SCALE NOTES**: every key plays the chord built on that note in KEY/SCALE, where you play it. Keys off
    the scale play borrowed chords: in a minor-3rd scale natural minor's chord first, then the parallel
    major's (Ab and Bb in C harmonic or melodic minor); in a major-3rd scale the other way round (Eb, Ab, Bb in
    C major). A diminished chord is borrowed only when there is nothing else. Then the Neapolitan bII,
    otherwise a dim7. Borrowed roots are spelled as the degree they are (bVI is Ab, #iv is F#).
  - **SPLIT**: keys below SPLIT POINT play chords, keys from it up pass straight through as single notes,
    so you can play a melody over the chords.

## How the chords reach a sound

MPC OS ignores a plugin's VST MIDI output, so Chordsmith sends its notes through its own ALSA sequencer port,
**Chordsmith MIDI Out**, as other MIDI-generating plugins for MPC OS do. To set it up:

1. Put Chordsmith on a track. Play that track's pads or keys.
2. Preferences → MIDI: enable **Track** on "Chordsmith MIDI Out" (MPC finds the port by itself, without a restart).
3. On the track with the instrument you want to hear, set its MIDI input to that port and turn monitoring on.

With AUTO OFF switched on, the preview synth goes quiet by itself once step 2 is done and a chord's
notes come back into Chordsmith's track. Otherwise turn PREVIEW SYNTH off (PLAY or SETUP tab), or you'll hear
the preview synth on Chordsmith's track as well.

MPC enables new MIDI ports for track input by default, so Chordsmith's own notes can come back into its
track. It ignores them, but MPC merges an echoed note with a key you're holding on the same note and
channel, and then that key's release never arrives and its chord hangs. That's why Chordsmith sends on
channel 2 by default (your keys play on channel 1). If you set the MIDI channel to the one your keys use, the
output line on PLAY says `MIDI CH 1 IS THE KEYS' CHANNEL: CHANGE IT` when that happens (`BASS CH 1 …` when
it is the bass channel that clashes). Changing either channel clears it.

The mod wheel (CC1), sustain pedal (CC64), pitch bend and channel pressure from your keys go on through the
port on MIDI CH (and on BASS CH when it is set), so the instrument feels them; the preview synth ignores them.
Their echoes are ignored the same way as the notes'.

**ALL OFF** ends every chord, then sends sustain off (CC64 = 0), all notes off (CC123) and all sound off
(CC120) on all 16 channels of the port, so it also clears notes Chordsmith no longer knows about (a note-off
that got lost, a channel changed while notes sounded). An all notes off that comes in from MPC sends the same
three only on the channels this instance used, and only if anything went out since the last time. If MPC
falls behind reading the port and refuses a note-off or a pedal up, Chordsmith sends it again at the next audio
block. A note-on it refuses is lost; the status line then reads `MIDI OUT: n LOST, PRESS ALL OFF`.

PAD 1 NOTE has to match the notes your pads send. MPC's pad modes (a scale layout, for example) send other
notes, so set the track's pads to plain chromatic notes from PAD 1 NOTE (36 = C1 by default) for PADS and
the pad buttons, or press LEARN on SETUP and hit the pads in order, 1, 2, 3 and on. If pad 2 is one note above pad 1 the pads
are chromatic and LEARN stops there. Otherwise (a scale pad layout) it learns every pad you hit, up to 16, and stops
3 seconds after the last one or when you press LEARN again. A key whose note is a learned pad plays the pad.

If Chordsmith's own notes ever come back into it as keys faster than anyone plays, it stops everything for a
second and the bottom line reads `MIDI LOOP STOPPED: CHECK THE TRACK'S MIDI INPUT`.

### Changes in behaviour for projects saved by earlier releases

- New instances start with PLAY FROM = PADS+KEYS, ONE CHORD on and AUTO OFF off. A project saved before
  ONE CHORD and AUTO OFF existed loads with both off, so it plays as it did; its PLAY FROM is its own.
- VOICE LEAD now keeps the root as the lowest note in every project that has it on (the default), so a
  voice-led progression sounds different from before: the root is in the bass instead of whichever chord note
  was nearest.
- Pressing the key or pad of a latched chord again stops it instead of playing it again (with PLAY FROM =
  BUTTONS only when it would play the same chord).
- KEY Eb or Ab in a minor scale (and a few other flat keys in modes whose key signature could go either way)
  now spells its chords with flats, as the KEY option reads: Ebm Fdim Gb, where it read D#m Fdim F#.
- The mod wheel, sustain pedal, pitch bend and channel pressure now reach the instrument on the port. A sustain
  pedal held on the keys now holds the instrument's notes after a chord is let go.
- ALL OFF and an incoming all notes off now also send CC64 = 0, CC123 and CC120 on the port. Switching the
  preview synth off fades it out over one audio block instead of cutting it.
- Note names on screen (the bottom line, SPLIT POINT) use MPC's octave numbers: 60 reads C3, where it read C4.
- EXTENSION and CHORD TYPE have a new last option, POWER, and PLAY FROM a new last option, PADS+KEYS. The
  CUSTOM chord editor's CHORD has one more quality (its range is now 0-43, was 0-42). Saved projects keep their
  settings exactly. Automation recorded on any of these four (a host value from 0 to 1) does not: the same value
  now falls on a different option, or between two, where it may move to the next one or be ignored, depending on
  the value before it. For example, old PLAY FROM automation for KEYS can now select BUTTONS, and for BUTTONS
  select PADS+KEYS; an old CHORD of 21 or more selects the quality after it. Record those lanes again.

## Building

Needs Docker (with QEMU for arm32v7) and a checkout of
[mpc-vst-plugins](https://github.com/open-mpc/mpc-vst-plugins) next to this repo (or `MPC_VST=/path`).

```sh
vst/test.sh    # offline: theory and engine tests, then mpc-vst-plugins' host test (x86, ASan/UBSan)
vst/build.sh   # vst/build/chordsmith.so, the skin (with the INSTRUMENTS browser tile and a Default preset) and pluginlist-entry.xml (armhf, glibc <= 2.36)
```

### Releasing

`.github/workflows/release.yml` builds a draft release with mpc-vst-plugins' reusable workflow
(`workflow_dispatch`, pass a version). To release by hand instead, as mpc-vst-plugins' `docs/RELEASING.md`
describes:

```sh
B=vst/build; python3 $MPC_VST/tools/release.py --so $B/chordsmith.so --skin "$B/skin/jacob-sabella - VST - Chordsmith" \
  --entry $B/pluginlist-entry.xml --version 1.0.0 --repo jacob-sabella/mpc-vst-chordsmith --license MIT \
  --bench vst/bench.txt -o dist
python3 $MPC_VST/tools/catalog_check.py dist/Chordsmith-1.0.0-mpc-armv7.zip --catalog
```

`tested.json` lists the devices and firmwares a version has been tested on (the catalog shows it as "Tested on").

The engine is plain C on mpc-vst-plugins' generic wrapper (`wrapper/engine.h`, `vst2_wrap.c`):

- `src/theory.c`: scales, chord qualities, chord sets, names and voicings.
- `src/chordsmith.c`: the engine (input mapping, button chords, strum/arp/pattern scheduling, latch, held
  notes, the echo filter, state). It takes the host tempo through the wrapper's `lfo_bpm` (`HAS_LFO_BPM`),
  the song position through `song_pos()` (`HAS_SONG_POS`) and the transport's play/stop through
  `transport` (`HAS_TRANSPORT`); the step clock follows docs/MIDI_TIMING.md in open-mpc.
- `src/synth.c`: the preview synth (24 voices, sine table, no allocation on the audio thread).
- `src/seq_out.c`: the ALSA port. It loads `libasound.so.2` at runtime, so building needs no ALSA headers.
  The hand-written event struct is checked against the real header in the tests.

Parameters are append-only (projects and Q-Links store them by index): add new ones at the end of
`vst/params.json`.

## License

MIT, see [LICENSE](LICENSE).
