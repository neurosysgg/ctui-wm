# ctui-audio: a small audio recorder and editor

`ctui-audio` records from a microphone or from what your computer plays,
or opens a sound file (mono or stereo), in the terminal: you see it as a
waveform coloured by its sound, zoom and scroll through it, select a
stretch, play it or all of it, and save it as WAV or FLAC. It is growing
into a minimal Audacity: editing comes next (see "Not yet" below). Open
it from the launcher (Meta, type `audio`), or run it in any terminal:

```sh
ctui-audio             # empty: r records, ctrl+o opens a file
ctui-audio song.flac   # that file
```

It reads what libsndfile reads: WAV, FLAC, mp3, Ogg Vorbis, Opus, AIFF
and more. A file with more than two channels opens as its first two.

## What you see

- The header: ● while recording, ◉ while armed, ▶ while playing (■
  stopped); what's being recorded from; the file's name ("untitled" for
  a recording, with a `*` until it's saved), its rate, mono or stereo,
  its length and format; on the right the level meter while recording
  or armed, "reading 45%" while a file comes in, "saving 80%" while one
  is saved.
- The time ruler.
- The lanes: one per channel. Each column shows the loudest the sound
  gets there (the outer shape) and its average loudness (the brighter
  part inside). The colour tells what kind of sound it is: blue is low
  (bass, below 250 Hz), green the middle (voices, most instruments, up to
  4 kHz), red high (cymbals, hiss, sibilance); mixes blend. The
  selection is tinted, the cursor is a thin white line, the playhead an
  amber one.
- The status line: the cursor's time (the playhead's while playing) or
  the selection's start, end and length; messages; how much time one
  column shows.

In kitty the lanes are pictures, drawn at the terminal's pixel size.
In other terminals they're drawn in block characters.

## Keys and mouse

| Key | Does |
|---|---|
| Space | play / stop: the selection if there is one, else from the cursor to the end |
| `r` | record / stop: the take goes in at the cursor |
| `R` | arm / disarm: the level of what would be recorded, nothing kept |
| `S` | pick what to record from |
| ←, → | move the cursor a column (ctrl: ten) |
| shift+←, shift+→ | select from the cursor |
| Home, End | the cursor to the start / end (shift: select to there) |
| PgUp, PgDn | scroll a screen |
| `+` (`=`), `-` | zoom in / out around the cursor |
| `f` | fit the whole take |
| `z` | zoom to the selection |
| Esc | clear the selection |
| ctrl+o | open a file |
| ctrl+s | save as |
| `q`, ctrl+q, ctrl+c | quit (asks first if a recording isn't saved) |
| `?`, F1 | these keys, in a box (the status line hints at the main ones while it has nothing else to say) |

With the mouse: click in the lanes (or the ruler) to put the cursor
there, drag to select, shift+click to select from the cursor. The wheel
scrolls; ctrl+wheel zooms around the pointer.

## Opening and saving

ctrl+o and ctrl+s open [ctui-files](files.md) in its chooser mode, right
in ctui-audio's terminal (showing sound files first; `f` switches to all
files); ctui-audio comes back when you pick or cancel.

After you pick a name to save under, choose the format: WAV (32-bit
float, 24-bit or 16-bit) or FLAC (24-bit or 16-bit). The name gets the
format's extension (`.wav`, `.flac`: a FLAC named `song.wav` would
confuse other programs); if that name is taken by another file,
ctui-audio doesn't replace it and asks you to save under another name.
The file is written next to its final name (`NAME.part`) and only
renamed into place once it's whole, so a failed save leaves the old file
alone. What's louder than full scale is clipped in the 24- and 16-bit
formats (32-bit float keeps it).

## Recording

`r` records from the default input (your microphone, as set in the
sound settings) until you press `r` again. The take goes into the
document at the cursor: into an empty window it starts a new recording
(at the sound system's rate, mono or stereo as the input is), into an
open file or an earlier take it's inserted where the cursor is, at that
document's rate and channels. You see it grow as it comes in.

`S` picks something else to record from: any input (a microphone, a
line in, a loopback), or **what an output plays** (its monitor: record
what's playing through your speakers or headphones, like Audacity with a
loopback). "The default source" follows whatever the sound settings
call the default. The pick holds until you quit; it doesn't change your
system's defaults. A source that goes away while recording ends the take
(it's kept up to there) instead of switching to another one.

`R` arms the input: the meter shows its level, nothing is kept. Use it
to set the level before recording. The meter shows each channel's
loudest point in dBFS (-60 to 0, green, then amber from -18 dB, red from
-3 dB), a held peak, and **CLIP** once anything reached full scale
(until the next take).

Recording runs on the sound system's realtime thread, straight into the
spool file below; ctui-audio keeps ten seconds ahead of it ready on
disk. If the screen stalls longer than that, or the disk is full, the
frames that didn't fit are dropped and the status line says so ("2
dropouts, 0:00.043 lost"): never silently.

A recording isn't a file until you save it (ctrl+s): quitting or opening
another file first asks. If ctui-audio ends without asking (its terminal
closed, a crash, the machine went down), the recording stays in the
spool, and the next ctui-audio offers it back: **Recover** opens it
(then save it), **Discard** deletes it, **Later** keeps it for next
time.

## Where the audio lives

Opening a file decodes it once into a spool file under
`~/.local/state/ctui-audio/` (`$XDG_STATE_HOME`; on disk, not in /tmp,
which is RAM on most systems): raw 32-bit float samples, 23 MB per
minute of 48 kHz stereo. A recording is written there as it comes in.
That's what ctui-audio plays and draws from, so nothing is decoded
again, and the edits to come never rewrite audio. The spool files are
removed when you open another file or quit; a recording not saved stays
until it's recovered or discarded (above).

## Playing

Playback goes to your default output through PipeWire, at the file's own
rate (PipeWire converts it to the output's). It runs on PipeWire's
realtime thread, so drawing or saving doesn't make it stutter.

## Not yet

Editing (cut, copy, paste, delete, gain, fades, normalize, silence,
undo) and the spectrogram view are the next steps.

## Options

- `--config=PATH`: another ctui-wm config (for its `"apps"` colours).

The log goes to `~/.local/state/ctui-wm/apps/audio.log`.
