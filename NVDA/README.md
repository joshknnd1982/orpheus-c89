# Orpheus add-on for NVDA

An NVDA synthesizer driver for the reimplemented Orpheus engine. The driver
talks to the engine DLL directly through `ctypes`, using the library's own
exported C interface (`include/orpheus.h`); there is no extra C code in this
folder.

```
NVDA/
  build_addon.bat            builds both DLLs and orpheus-<version>.nvda-addon
  addon/manifest.ini
  addon/doc/en/readme.html   user documentation shown by the add-on store/manager
  addon/synthDrivers/orpheus/__init__.py     the driver
  addon/synthDrivers/orpheus/lib/            created by the build:
      orpheus32.dll, orpheus64.dll           the engine for 32- and 64-bit NVDA
      LANGUAGE\*.TTS, SFX\...                the Orpheus data, next to the DLLs
  test/                      Linux test harness with stand-in NVDA modules
```

## Building

Install both MinGW-w64 toolchains. With MSYS2, open the MSYS2 shell and run
`pacman -S mingw-w64-i686-gcc mingw-w64-x86_64-gcc`. Then, from a normal
command prompt:

```bat
cd NVDA
set ORPHEUS_DIR=C:\Orpheus
build_addon.bat
```

`ORPHEUS_DIR` is the Orpheus installation whose `LANGUAGE` and `SFX` folders
are copied into the add-on (default `C:\Orpheus`). If your toolchains are not
in `C:\msys64\mingw32\bin` and `C:\msys64\mingw64\bin`, set `MINGW32` /
`MINGW64` first. The DLLs are linked statically, so they don't need any MinGW
runtime DLLs. Packaging uses the `tar.exe` that comes with Windows 10 and later.

## Compatibility

* 32-bit NVDA 2023.1 – 2025.3 (Python 3.7/3.11) loads `lib\orpheus32.dll`.
* 64-bit NVDA 2026.1 and later (Python 3.13) loads `lib\orpheus64.dll`.

The driver picks the DLL by pointer size, is written for Python 3.7 syntax and
uses only long-standing NVDA APIs (`nvwave.WavePlayer`, `synthDriverHandler`
notifications, `autoSettingsUtils` settings).

## Behaviour

* **Audio** goes through `nvwave.WavePlayer` (16-bit mono, at the selected
  sample rate) to the output device NVDA is configured for. The engine runs on a worker thread,
  one 50 ms engine tick at a time; each tick delivers up to one 5012-sample
  block, and cancel is checked between ticks.
* **Utterances**: all text of one `speak()` call is one engine utterance
  (separate strings are joined with a space), so "Start" + "button" get one
  intonation contour. Pitch, rate, volume, character-mode and language changes
  inside the sequence become engine commands at their position in the text,
  exactly as `TTS_Append` commands, so they don't split the utterance. Only a
  break starts a new one. Changes after the last text of an utterance (such as
  the pitch reset after a capital letter) are not sent with it: the engine
  would attach them to the last character. They take effect for the text
  that follows.
* **Indexing / say all**: each `IndexCommand` becomes the engine's index mark
  parameter at the position of the following text. The engine reports the mark
  with the audio block, at the sample where that word starts; the driver splits
  the block there and attaches `synthIndexReached` (`onDone`) to the audio
  before the mark, so the notification fires when playback reaches it. Index
  marks do not change the audio (the tests check this). When two indexes fall
  on the same word the engine reports the last one; the driver then reports
  all indexes up to it, in order. Indexes the engine never reported, and
  indexes after the last text, fire after the utterance's last sample.
  `synthDoneSpeaking` follows `player.idle()`.
* **Commands**: Index, CharacterMode (the engine's letter-spelling mode), Break
  (silence), Pitch, Rate, Volume (capital-letter pitch and similar) and
  LangChange (automatic language switching between the installed languages).
* **Cancel** stops the player, drops queued speech and resets the engine
  (`orp_mute`). **Pause** pauses the player.
* **Text**: the engine reads 16-bit character codes (Latin-1 range). Curly
  quotes, dashes and ellipses become ASCII; other letters lose their accents;
  anything else becomes a space.
* **Paths**: the engine opens its files with the C runtime's ANSI `fopen`; for
  an add-on path the ANSI code page cannot represent, the driver passes the
  short (8.3) form of the path.

## Settings

| NVDA setting | Engine parameter | Mapping |
|---|---|---|
| Voice | language (13) | index in the installed language list |
| Variant | vocal tract (8) | the vocal tracts with their own data in that language |
| Rate | speed (0) | 0 → 10, 50 → 150 (default), 100 → 700 (the whole engine range) |
| Pitch | pitch (1) | 0 → 50, 50 → 100 (default), 100 → 500 (the whole engine range) |
| Inflection | prosody (2) | value |
| Volume | volume (9) | value |
| Word pause | word pause (5) | 0 – 1000 ms, engine units |
| Phrase pause | phrase pause (6) | 0 – 2000 ms, engine units (default 250) |
| Voicing | voicing (7) | 0 – 100 (default 100) |
| Glottal pulse shape | glottal M/S (16) | 0 – 100 (default 75) |
| Read numbers as digits | spelling (3) bit 2 | checkbox |
| Speak spaces and all punctuation | spelling (3) bit 4 | checkbox |
| Speak symbols | spelling (3) bit 8 | checkbox |
| Spell all words | spelling (3) bit 1 | checkbox |
| Hyper mode | hyper mode (15) | checkbox |
| Alternative glottal source | glottal selector (17) | checkbox |
| Sample rate | engine and player rate | 11025, 16000, 22050 (default), 32000 Hz |

Every parameter covers the engine's whole range. Rate and pitch are NVDA's
standard percentage sliders, mapped piecewise so that 50 % is the engine
default; the other numeric settings are in engine units (NVDA shows them with
their own minimum and maximum). Inflection and volume are 0 – 100 in both.

**Sample rate**: 11025 and 22050 Hz are the original's rates; at these the
audio is identical to the original engine. 16000 and 32000 Hz also work (the
sound effects, which exist only for 11 and 22 kHz, are then silent). The
engine keeps the rate in 16 bits, so it cannot run at 44100 Hz, and below
11025 Hz its filters become unstable. Higher rates cost more processing time
(32000 Hz is about 1.5 times the work of 22050 Hz). Changing the rate stops
speech and reopens the engine and the audio player on the speech thread.

The engine's balance (10), bass (11), treble (12) and interpolation speed
(19) parameters have no effect on the engine's audio (in the original they
were passed to Dolphin's audio mixer), so they are not offered. All settings
appear in the Voice settings panel and the synth settings ring.

## Testing without Windows

`test/run.sh` builds the engine as a shared library and runs the driver
against minimal stand-ins for NVDA's modules (set `ORPHEUS_DIR` to the
Orpheus data). It checks that a say-all sequence is one utterance with audio
identical to the engine speaking the joined text without marks, that indexes
arrive in order and only after their audio (at word level too), "Start" +
"button", cancel, the commands including language switching, every voice and
variant, settings round trips and the extremes of each range, every sample rate, and 300 random speak/cancel/voice changes. It
cannot check the real NVDA GUI or audio stack.
