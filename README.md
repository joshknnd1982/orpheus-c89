# Orpheus TTS — portable C89 reimplementation

A reimplementation of the Dolphin Orpheus 1.06 text-to-speech engine
(`a3s.dll`) as a portable ISO C89 library. For the same language files,
text, commands and sample rate it produces the same 16-bit PCM samples
and index marks as the original DLL, byte for byte.

## Building

```
make            # liborpheus.a and the orpheus command line tool
```

Any C89 compiler works (`-std=c89 -pedantic -Wall -Wextra` is clean with
gcc and clang). The code uses no floating point hardware, no platform
headers and no integer types wider than 32 bits; it does not depend on
endianness or on the size of `int`/`long`.

## Command line

```
orpheus -d ORPHEUS_DIR -f text.txt -o speech.wav [-r 22050|11025] [-m marks.txt] [pos:param=value ...]
```

`ORPHEUS_DIR` is the Orpheus install directory containing `LANGUAGE/`
(the `NNNNN.TTS` files) and `sfx/22kHz`, `sfx/11kHz`; names are matched
case-insensitively. Without `-l`, the installed languages are the files
`00000.tts` .. `00999.tts` that exist, in ascending order (the original
lists `?????.tts`; language ids are telephone country codes). Text files
are read as ISO 8859-1. Commands are those of `TTS_Append`, e.g.
`13=2` (language index 2 from the start), `40:0=250` (speed 250 from
character 40). Output is WAV for `*.wav`, raw PCM otherwise.

## Library

See `include/orpheus.h`. In short:

```c
OrpIO io;
OrpEngine *e;
orp_stdio_io(&io, "/path/to/orpheus");
e = orp_open(&io, lang_ids, nlangs, 22050, my_output, my_ctx);
orp_speak(e, cmds, ncmds, text, nchars);   /* text: unsigned short code points */
while (orp_tick(e)) ;                      /* one call = one 50 ms timer tick */
orp_close(e);
```

`my_output` receives the PCM blocks (up to 5012 samples) and the marks
(index marks, balance, start of speech) exactly as the original passed
them to its audio driver. `orp_append`, `orp_speak_append`, `orp_mute`,
`orp_status`, `orp_ttp` and `orp_pts` correspond to `TTS_Append`,
`TTS_SpeakAppend`, `TTS_Mute`, `TTS_ReadStatus`, `TTS_TTP` (text to
phoneme strings) and `TTS_PTS` (speak phoneme strings).

The engine is driven by ticks because the original is driven by a 50 ms
Windows timer: on each tick it runs the translator for a while, hands the
phonemes to the output stage and produces audio until one buffer has been
sent. Parameter changes and phrase boundaries depend on this interleaving,
so it is reproduced exactly; call `orp_tick` in a loop to render as fast
as possible, or from a timer for real-time playback.

For use from other languages (e.g. Python `ctypes`), build the library as a
DLL with `ORP_BUILD_DLL` defined: every function is exported with the C
calling convention and plain C types. `orp_open_dir` opens an engine on an
Orpheus data folder (`LANGUAGE`, `SFX`) without any callbacks for file access,
and `orp_language_name`, `orp_language_id` and `orp_vocal_tracts` describe
the installed languages.

## NVDA add-on

The `NVDA` folder contains a synthesizer driver for the NVDA screen reader
(32- and 64-bit) and `build_addon.bat`, which builds the DLLs with MinGW-w64
and packages the add-on; see `NVDA/README.md`.

## How exactness is achieved

* **Text processing** (character tables, the ten rule stages, the three
  output streams) is a direct translation of the original code paths,
  including its 16-bit wrap-around arithmetic.
* **Floating point.** The original computes with the x87 FPU. `orp_fp.c`
  is a software model of it: 80-bit values, results rounded to the current
  precision control (53 bits until the first `finit` during start-up, 64
  bits afterwards, as on Windows), double rounding where the original
  stores to memory, `_ftol` truncation, `fistp` rounding. Every
  floating-point operation of the original is reproduced in order.
* **Transcendentals.** `fcos`, `f2xm1` and `fyl2x` on real x87 hardware
  are not always correctly rounded. They are only used while building
  tables at start-up and at each reset; the inputs depend only on the
  sample rate. `orp_trans_tab.h` lists the hardware results for the 103
  inputs (of 6363 reached at 22050 and 11025 Hz) where the hardware
  differs from the correctly rounded value. The level table built with the
  C runtime's `pow` is included as data (`orp_synth_tab.h`), together with
  the constant part of the synthesiser's configuration block.
* **Out-of-range reads.** In a few situations the original reads past the
  end of a buffer: the records just before the first phoneme of a phrase
  (they are the heap block header, which holds the block size), and the
  cosine table when a vocal tract whose formants are already on the Bark
  scale is mixed with Hz data. These reads are reproduced with a model of
  the heap layout the original runs with: blocks follow each other with a
  16-byte header holding the block size, blocks never shrink, and buffer
  capacities follow the growth steps of the original's vector class.
  (On a real Windows heap these bytes are whatever the heap left there.)

## Verification

The reference is the original `a3s.dll` run by a small PE loader with
stubbed Win32 and audio functions, with every audio buffer and mark
written to files (`verify/harness`, x86 Linux, `gcc -m32`).

```
cd verify/harness && sh build.sh && cd ..
./mkroot.sh /path/to/ORPHEUS root          # lower-case copy of the install = C:\
./compare.sh root text.txt [-R 11025] [pos:param=value ...]
./fuzz.py root SEED N [RATE]               # random texts and commands
```

The library was compared against it on:

* the phoneme units of 6700 random texts and command lists (all
  languages, all text-processing parameters);
* the PCM and marks of 540 random texts with random parameter changes at
  random positions (speed, pitch, prosody, pauses, voicing, vocal tract,
  volume, balance, bass, treble, language, effects, glottal settings,
  index marks), at 22050 Hz and 11025 Hz;
* a corpus in all eleven languages at both rates (28 runs), including a
  3600-character text (290 s of audio);
* `TTS_Append` / `TTS_SpeakAppend` / `TTS_Mute` sequences while speaking,
  `TTS_TTP` and `TTS_PTS`.

All outputs are identical.

`tools/mktrans.c` regenerates `src/orp_trans_tab.h` from a log of the
hardware's transcendental results (one line per evaluation:
`site input0 input1 result controlword`).

## Limitations

* Sample rates other than 22050 and 11025 Hz work but are not guaranteed
  to match the original bit for bit (the transcendental table covers the
  inputs of these two rates; the original only ships effects for them).
* The Windows-specific configuration, registry, mixer and dialog
  functions (`TTS_Config`, settings dialogs) are not part of the library;
  settings normally stored in the registry have the original's defaults
  (22050 Hz, effects volume 40).
* Exactness assumes the default start-up sequence of the original (engine
  opened once in the process).
* Speed: the soft FPU makes synthesis roughly 3-5 times faster than real
  time on a current PC (the original used the hardware FPU).
