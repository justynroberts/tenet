# Tenet

A three-oscillator wavetable synth with a built-in pattern generator, made for modern electronic music: leads, plucks, basses and pads. VST3, AU, CLAP and a standalone app on macOS; VST3 and CLAP on Windows. A Fintonlabs project.

![Tenet, night theme](docs/tenet-night.png)

## Quick start

1. Install it with [Audio by Fintonlabs](https://github.com/justynroberts/audio-by-fintonlabs/releases/latest) (Mac and Windows), or take the disk image from this repo's releases. Then quit and reopen your music software so it sees the plug-in.
2. Add Tenet to a MIDI or instrument track and open its window.
3. Click the sound name in the header to open the list and pick `Skyline Saws` from Lead. The arrows beside the name step through the sounds one at a time.
4. Play a few notes. Under Filter, Cutoff makes the sound darker or brighter and Resonance adds an edge. Dragging on the filter picture sets both at once.
5. Each oscillator has a Position row that moves through its wavetable, and dragging across the wavetable picture does the same. Unison and Detune make it thicker.
6. For a pattern, switch On in the Pattern half of the header and hold a chord. It plays only while keys are held, unless Latch is on.
7. Open the Pattern page and click a name in the list, `Roller` for one, or choose a Style and press New pattern. With Keep pattern on, choosing another sound leaves the pattern as it is.
8. Master, under Output, sets the level. To keep a sound, press the Save sound icon beside its name; it then appears under User in the list.

The rest of this page covers every control in detail.

## What is in v0.12

| Area | What you get |
|---|---|
| Oscillators | 3 wavetable oscillators, up to 256 frames each, band-limited mipmaps, position morph |
| Unison | 1 to 16 voices per oscillator with detune, blend, width and phase scatter |
| Warp | Bend in and out, Sync, Soft sync (fades each restart, so it aliases far less), Squeeze, Skew, Mirror, Stepped, and FM or ring modulation from either of the other two oscillators |
| Oscillator C | Off by default. Can share the pattern with the rest: every note, accents, not accents, off-beats, every 3rd, 3-3-2, or only in the rests, with A and B playing along or dropping out |
| Extras | Sub oscillator (sine, triangle, square) and coloured noise: White, Crackle, Digital (follows the note) and Wind |
| Filter | TPT state variable: LP, BP, HP at 12 and 24 dB, notch. Also Ladder, Comb and a hollow Comb - (both tuned by the cutoff), Vowel (the cutoff moves through U O A E I), Phaser, Peak, gentle LP 6 and HP 6, Ring (the cutoff is the pitch of a sine that multiplies the sound) and Reduce (the cutoff is a sample rate). Morph 12 and Morph 24 slide from low pass through band pass to high pass on their own Morph row, which the matrix can move. 19 types, with drive and key tracking. A second filter with the same 19 types runs after the first or side by side with it |
| Modulation | 3 envelopes with hold and curve, 4 LFOs (7 shapes, or draw your own on 16 points as steps, lines or curves, placed anywhere in time; tempo sync; once per note), 4 macros, 16-slot matrix. Aftertouch (per key too) and Slide (controller 74) are sources |
| Voices | 16-voice poly, mono and legato with glide, sustain pedal. MPE: each note with its own bend, pressure and slide |
| Effects | Distortion (Soft, Hard, Fold, Sine, Crush), chorus, Squash (three-band compression up and down), delay (sync, ping-pong), reverb, low and high tone. Chorus, Squash, delay and reverb run in any order |
| Wavetables | 86 built-in tables, 9 computed and 77 sampled, grouped in the menu as Drawn, Instruments, Recorded, Digital, Shaped and Analogue, plus WAV import and export (2048 samples per frame), any recording turned into a table on import, and a page for drawing your own: the wave by hand, its first 64 harmonics as bars, and up to 256 frames |
| Pattern | Arp with 7 modes and a 16-step grid: rung of the held chord, accent and tie per step. 223 named patterns, 105 of them fixed sequences of up to 64 steps, and twelve styles that write new grids on demand |
| Patches | 423 level-matched factory patches, user patches saved as files. In every one all four macros, the mod wheel, aftertouch and slide do something: on 284 of them the wheel brings in oscillator C an octave up |
| Two pages | Sound shows all three oscillators and everything that shapes them. Pattern has the full list of patterns, a large grid and its settings. Both can be picked from the header at any time |
| UI | Every parameter as a labelled value row, wavetables as ribbon maps, Night and Day themes, resizable from 70% to 200%, and full screen |

## Build on a Mac

You need Xcode (with its command line tools) and CMake 3.22 or newer (`brew install cmake`).

```sh
cmake -B build -G Xcode
cmake --build build --config Release
```

The first configure downloads JUCE 8.0.8, so it takes a few minutes. The build copies the plugins to:

- `~/Library/Audio/Plug-Ins/VST3/Tenet.vst3`
- `~/Library/Audio/Plug-Ins/Components/Tenet.component`

A standalone app lands in `build/Tenet_artefacts/Release/Standalone/`. Rescan plugins in your DAW afterwards. If Logic does not list the AU, run `killall -9 AudioComponentRegistrar` and `auval -v aumu Ftrn Fntl`.

For a universal binary add `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` to the first command.

## Tests

```sh
ctest --test-dir build -C Release --output-on-failure
```

| Test | Covers |
|---|---|
| `engine` | Every macro, the mod wheel, aftertouch and slide change the sound of every factory patch. Pattern playback in every mode, the pattern writer, aliasing, tuning, mip boundaries, filter stability, envelope timing, voice handling, WAV import, every matrix routing |
| `patch_levels` | Every factory patch is audible, under 0 dBFS and inside a 6 dB loudness window |
| `plugin` | State save and reload is bit-identical for every patch, imported tables travel with the state, the editor builds in both themes |

The engine tests and tools have no JUCE dependency, so they also build on their own:

```sh
g++ -O2 -std=c++17 -I core tests/engine_tests.cpp -o engine_tests && ./engine_tests   # or a share of it: ./engine_tests 0 4
g++ -O3 -std=c++17 -I core tools/bench.cpp -o bench && ./bench
```

## Layout

| Folder | Holds |
|---|---|
| `core/` | The engine. Plain C++17, header-only, no JUCE |
| `plugin/` | JUCE processor and editor |
| `tests/` | Engine and plugin tests |
| `tools/` | CPU benchmark, patch level calibration and audio tour renderer |
| `assets/` | Typeface and icons, compiled into the binary |

Every parameter is defined once in `core/Params.h`. The JUCE parameter list, the matrix destinations and the factory patches all come from that table. Factory patches live in `core/Presets.h` and `core/MorePresets.h`, patterns in `core/Patterns.h` and `core/Phrases.h`, and the sampled waves in `core/Waves.inc` and `core/MoreWaves.inc` (rebuilt by `tools/build_waves.cpp` and `tools/build_more_waves.py`); after editing one, run `tenet_patch_levels --calibrate core/PresetLevels.inc` to re-match levels.

Tenet was called FinTrance up to v0.2. It keeps the same plugin codes, so projects made with FinTrance open in Tenet.

## The pattern generator

![The pattern page](docs/tenet-pattern.png)

The pattern has its own page and its own browser, apart from the sound. Switch it on in the header and hold a chord. The grid has 16 steps and eight rungs: rung 1 is the lowest held note, rung 2 the next, and past the top of the chord the rungs carry on an octave up. So one grid follows whatever chord you play.

| Control | What it does |
|---|---|
| Mode | Pattern plays the grid's rungs. Up, Down, Up-down, Played and Random walk the chord and use the grid for rhythm only. Chord plays every held note on each step |
| Rate | Step length, from 1/4 to 1/32, with triplets |
| Style and New pattern | Writes a fresh grid: Rolling, Anthem, Pluck, Offbeat, Gated, Random, Triplet, Psy bass, Stabs, Call, Climb or Euclid. Press again for the next one |
| Pattern list and arrows | Pick a named pattern from the list, or step through them in the header. The sound does not change |
| Keep pattern | On (the default): once you have a pattern, choosing a sound never changes it or switches it on or off. In a new Tenet the first sound with a pattern brings it along. Off: every sound brings its own |
| Gate | Note length. At 100% notes overlap, which glides in the Legato voice mode |
| Swing | Delays every second step |
| Octaves | Range for the classic modes |
| Length | Steps before the grid repeats |
| Rise | Lifts the whole figure one chord tone per bar, starting again after this many bars |
| Key | For patterns written in a key. Your chord (the default): their fixed notes and scale steps follow the chord you hold, major or minor. A note name keeps them in that key, and As written leaves them alone. The notes you hold are never moved |
| Range | How far above your lowest note a pattern may climb, 1.5 octaves unless you change it. Higher notes drop by octaves, so they stay in the chord, and nothing goes above C6 unless you hold it. A sound that plays an octave up gets an octave less. No limit is how it worked before 0.8, and projects saved with a pattern then keep it |
| Latch | Keeps playing after you let go, until the next chord |
| acc and tie lanes | Accent a step, or hold the previous note through it |

Click a cell to place a note and click it again for a rest. With the grid focused, the arrow keys move and change the step, `a` toggles accent and `t` toggles tie.

### Fixed sequences

![A fixed sequence of 32 steps](docs/tenet-sequence.png)

Some patterns need more than the grid holds: up to 64 steps, octaves, several keys at once, slides, scale steps, notes in a fixed key, and a velocity for every step. These are drawn as notes, for an A minor chord, and their steps cannot be edited. Rate, gate, swing, rise and latch still work, and your own grid is kept: pick a grid pattern or press New pattern to go back to one. With fewer keys held than a sequence asks for, the missing ones are the held keys an octave away. They are written in `core/Phrases.h`, one short token per step.

With the host transport running the steps lock to song position; stopped, the pattern starts on the first key.

## Importing wavetables, and making them from recordings

Click the folder icon next to an oscillator's table name and pick a file.

- **A ready-made table** is a WAV with 2048 samples per frame and up to 256 frames, at 16, 24 or 32 bit (or one that names its own frame size). It is loaded as it is. So is a single cycle of up to 8192 samples.
- **Anything else is treated as a recording**, in WAV, AIFF, FLAC, MP3 or Ogg: a note, a voice, a drum. Tenet finds its pitch and follows it through the file, measuring every harmonic at up to 64 places, and each place becomes a frame. Moving Position then plays through the recording's changes in tone, at any pitch. A sound with no clear pitch is cut into equal stretches the same way. Only the first channel of a stereo file is read, and only the first two minutes.

A single held note works best. Chords and whole phrases give a table, but not one that sounds like them. Imported tables are stored inside the plugin state and inside saved patches, so projects open on another machine without the original file.

## Exporting wavetables

Click a table's name and choose Export this wavetable as WAV. The file is mono, 32-bit float, 2048 samples per frame, with the `clm ` marker that other wavetable synths look for, so they can open it.

## Modulating by dragging

Drag the name of an envelope, LFO or macro onto a row. The rows that can take it light up, and the routing appears in the matrix. Hold Option (Alt on Windows) and drag the row to set how far its newest routing goes. Right-click a row to add any other source or to remove a routing. The effects are shared by all the notes, so they take LFOs, macros and the controllers but not envelopes or velocity.

## Effect order

Drag the names on the Order row, under Reverb, to change which effect comes first. With the row focused, left and right choose a name, and holding Shift moves it. Distortion always comes before them, and tone after.

## Drawing an LFO

Set Shape to Draw step, Draw line or Draw curve, then drag across the LFO's picture. Double-click a point to put it back in the middle. With the picture focused, left and right choose a point and up and down move it. Once plays the shape a single time per note and stays on the last point; it needs Retrigger.

## Drawing a wavetable

Click the pencil beside an oscillator's table name. The page shows that oscillator's table three ways: every frame as a strip
along the top, the chosen frame as a wave, and the same frame as its first 64 harmonics.

- Drag across the wave to draw it. Drag a bar to set a harmonic, and double-click a bar to silence it. With the bars focused,
  left and right choose one, up and down set it and Delete silences it.
- Sine, Triangle, Saw and Square replace the frame. Smooth, Invert, Reverse and Full level change it.
- Click a frame to work on it, and double-click it (or press Return) to move the oscillator's Position there. Add a copy puts
  a new frame after this one, Blend first to last fills everything between the two ends, and Spread to 16 turns one frame
  into sixteen.
- Undo steps back through the last 16 changes (4 on a table of more than 64 frames). Esc, or Back to sound, leaves the page.

The table plays as you change it. An edited table is saved with the project and inside saved patches, like an imported one,
and Export writes it as a WAV.

## Moving LFO points in time

On a Draw shape, hold Shift and drag a point to move it sideways as well as up and down. It cannot pass its neighbours. With
the picture focused, Shift with left and right nudges the chosen point. Double-click a point to put it back on the grid, in
the middle. A swung gate is sixteen steps with every second one moved late.

## Two filters

The filter panel has two tabs. Filter 2 is off until you switch it on, and has every type the first has, its own cutoff,
resonance, morph and key tracking, and no drive. Normally filter 1 feeds filter 2. Tick Side by side with filter 1 and both
hear the oscillators, and their outputs are added: a low pass and a high pass side by side leave a gap between them that
you can move from either end. The picture shows the filter whose tab is open, with the other one faint behind it, and a tab
is underlined while its filter is on. Filter 2 cutoff and Filter 2 resonance are destinations in the matrix.

## MPE, pressure and slide

Tick MPE beside the voice mode for a keyboard that sends each note on its own channel. Each note then has its own bend
(48 semitones each way, which is what such keyboards send unless told otherwise), its own pressure (the Aftertouch source)
and its own slide (controller 74, the Slide source). Channel 1 still moves everything. With the pattern running, its notes
follow the hardest press and the furthest slide. The setting is saved with the project and is not changed by choosing a sound.

With MPE off, pressure on a single key (polyphonic aftertouch) still reaches that note alone, and controller 74 is Slide for
every note.

## What the wheel, aftertouch, slide and macros do in the factory patches

Every factory patch answers to all seven. Slide moves Position, or Warp. Macros 1 to 4 are set per patch: mostly the filter, reverb, wavetable position and
delay, and where one of those could not be heard, something that can. The mod wheel brings in oscillator C an octave above
A on the 284 patches that kept C free, and moves the filter or Warp on the rest. Aftertouch opens the filter, or bends the
wave where the filter is already open. None of this changes how a patch sounds until you move one of them.

## Processor use

Measured in the engine alone at 48 kHz on an Apple M-series Mac, as a share of one core at 3.2 GHz.

| Playing | 0.10 before | Now |
|---|---|---|
| A typical factory patch, 4 notes | 0.4% to 3.1% | 0.3% to 1.3% |
| 16 notes, 3 oscillators, no unison | 8.6% | 4.7% |
| Heaviest: 16 notes, 3 oscillators, 8 unison voices each | 25% | 11% |
| Heaviest with a Ladder or Phaser filter | 31% to 34% | 15% to 18% |
| New in 0.11: 16 notes, 3 oscillators, 16 unison voices each | | 15% |
| The same with a Ladder or Phaser filter | | 18% to 20% |
| New in 0.12: the same with two plain filters | | 16% |
| The same with the two heaviest filters (Ladder, Phaser) | | 25% to 27% |
| Nothing playing | 0.14% | 0.07% |

The sound did not change to get there. Every one of the 405 patches of 0.10, and 420 random settings across five sample rates and six
block sizes, renders the same samples bit for bit as before, on Apple silicon and on Intel. The work is all in how the sums are
arranged:

- A slow sum (a tangent, a power, an exponential) is kept until the number that went into it changes.
- Running values such as filter memory are held in registers for a block, not read from and written to memory every sample.
- Sums that have to wait for the one before (phase, gain ramps, filters) run several side by side: the unison voices of all
  three oscillators together, left and right of a filter together, and up to four notes through the main filter together.
- The table lookup and its interpolation run four samples at a time.

If you change the engine, write `mulAdd(a, b, c)` where a multiply feeds an add in these loops. A compiler may or may not merge
the two into one step, and the two give answers that differ in the last bit.

## Known limits

- The macOS build passes `auval` and pluginval, but it has not been played in Ableton Live or Logic yet.
- Sync, Mirror, Stepped and FM warp alias at extreme settings. The whole voice runs at 2x, which helps, but hard sync is not band-limited.
- A synced LFO follows the host tempo but not the song position, so it does not restart on the bar. The pattern generator does follow song position.
- Pattern steps land on a 16-sample grid, about a third of a millisecond at 48 kHz, not on the exact sample.
- Rise assumes 4/4.
- MPE has been tested by sending it MIDI, not with an MPE keyboard or a host's MPE mode. The bend range is fixed at 48 semitones.
- With two filters, notes are filtered one at a time, so the saving from filtering four notes together is lost (about a tenth more processor use at 16 notes).
- The wavetable page edits the first 64 harmonics as bars. Higher ones are kept, and can be drawn on the wave, but have no bar.
- Sounds that are driven hard through the filter or the distortion, or bent with Bend or Sync, can sit off centre (a steady
  offset of up to a fifth of the level in 16 factory patches, more in Bent Metal). There is no offset filter on the output.

## Licences

- Tenet's own code is under the MIT licence (`LICENSE`).
- JUCE is used under its AGPLv3 or commercial terms. Check which applies before distributing binaries.
- Sometype Mono is under the SIL Open Font Licence (`assets/OFL-SometypeMono.txt`).
- 41 sampled wavetables are built from [Adventure Kid Waveforms](https://github.com/KristofferKarlAxelEkstrand/AKWF-FREE) by Kristoffer Ekstrand, CC0 1.0 (public domain).
- 24 are built from recordings in the [Versilian Community Sample Library](https://github.com/sgossner/VCSL), CC0 1.0.
- 12 are built from tables shared on [WaveEdit Online](https://waveeditonline.com), CC0 1.0.
- Icons are from Remix Icon, Apache 2.0 licence.
