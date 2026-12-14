/*
 * Orpheus TTS - portable C89 reimplementation of the Dolphin Orpheus
 * text to speech engine (a3s.dll version 1.06).
 *
 * The library reproduces the original engine exactly: for the same
 * language files, text, commands and sample rate it produces the same
 * 16 bit PCM samples and the same index marks, byte for byte.
 *
 * Usage outline
 *
 *   OrpIO io = ...;                      file access (see orp_stdio_io)
 *   OrpEngine *e = orp_open(&io, langs, nlangs, 22050, output, ctx);
 *   orp_speak(e, cmds, ncmds, text, nchars);
 *   while (orp_tick(e)) ;                each call = one 50 ms timer tick
 *   orp_close(e);
 *
 * The original engine runs from a 50 ms Windows timer.  Each tick moves
 * text through the translator and produces audio until one output buffer
 * (5012 samples) has been delivered.  orp_tick() performs exactly one
 * such tick, so the interleaving of text processing, parameter changes
 * and audio - which affects the output - is the same as in the original.
 */
#ifndef ORPHEUS_H
#define ORPHEUS_H

#ifdef __cplusplus
extern "C" {
#endif

#define ORP_VERSION_MAJOR 1
#define ORP_VERSION_MINOR 6

/* Building a Windows DLL: define ORP_BUILD_DLL.  All functions use the
 * C calling convention and plain C types, so the same declarations work
 * from other languages (e.g. Python ctypes) with 32 and 64 bit DLLs. */
#if defined(_WIN32) && defined(ORP_BUILD_DLL)
#define ORP_API __declspec(dllexport)
#elif defined(ORP_BUILD_DLL) && defined(__GNUC__)
#define ORP_API __attribute__((visibility("default")))
#else
#define ORP_API
#endif

/* ------------------------------------------------------------------ */
/* File access                                                         */
/* ------------------------------------------------------------------ */
/* The engine reads language files ("00001.tts", ...) and sound effect
 * files ("sfx/22khz/beep01.wav", ...) by name through this interface.
 * read_file must return non-zero on success with *data allocated so
 * that free_file can release it. */
typedef struct {
  void *ctx;
  int (*read_file)(void *ctx, const char *name, unsigned char **data, long *len);
  void (*free_file)(void *ctx, unsigned char *data);
} OrpIO;

/* File access with stdio below a directory: language files are read
 * from "<dir>/language/", effects from "<dir>/sfx/".  The directory
 * string must stay valid while the engine is open. */
ORP_API void orp_stdio_io(OrpIO *io, const char *dir);

/* ------------------------------------------------------------------ */
/* Commands (parameter changes at a position in the text)              */
/* ------------------------------------------------------------------ */
typedef struct {
  unsigned long pos;       /* character index in the appended text     */
  unsigned long reserved;  /* 0                                        */
  unsigned long param;     /* parameter number, ORP_P_*                */
  long value;
} OrpCommand;

enum {
  ORP_P_SPEED = 0,         /* 10 .. 700, default 150                    */
  ORP_P_PITCH = 1,         /* 50 .. 500, default 100                    */
  ORP_P_PROSODY = 2,       /* 0 .. 100, default 50                      */
  ORP_P_SPELLING = 3,      /* 0 .. 15                                   */
  ORP_P_SHORT_PAUSE = 4,   /* 0 .. 100 (silence effect)                 */
  ORP_P_WORD_PAUSE = 5,    /* 0 .. 1000 ms                              */
  ORP_P_PHRASE_PAUSE = 6,  /* 0 .. 2000 ms, default 250                 */
  ORP_P_VOICING = 7,
  ORP_P_VOCAL_TRACT = 8,   /* 0 .. 7                                    */
  ORP_P_VOLUME = 9,
  ORP_P_BALANCE = 10,      /* -100 .. 100 (reported as a mark)          */
  ORP_P_BASS = 11,
  ORP_P_TREBLE = 12,
  ORP_P_LANGUAGE = 13,     /* index in the installed language list      */
  ORP_P_SFX = 14,          /* play a sound effect                       */
  ORP_P_HYPERMODE = 15,
  ORP_P_GLOTTAL_MS = 16,
  ORP_P_GLOTTAL_SEL = 17,
  ORP_P_INDEX = 18,        /* index mark                                */
  ORP_P_INTERP = 19,
  ORP_NPARAMS = 20
};

/* ------------------------------------------------------------------ */
/* Output                                                              */
/* ------------------------------------------------------------------ */
/* Marks are 4 words: {type, value, sample position in this buffer, 0}.
 * Types: 1 balance (value = left << 16 | right), 2 index mark (value =
 * ORP_P_INDEX value), 4 start of speech.  A call with no samples carries
 * marks only. */
typedef void (*OrpOutputFn)(void *ctx, const short *pcm, unsigned long nsamples,
                            const unsigned long *marks, unsigned long nmarks);

typedef struct OrpEngine OrpEngine;

/* Open an engine.  langs lists the installed language ids (the numbers
 * of the .tts files) in the order the original finds them (ascending);
 * the language parameter indexes this list.  rate is the sample rate,
 * 22050 or 11025 (the rates of the original's sound effect sets). */
ORP_API OrpEngine *orp_open(const OrpIO *io, const unsigned long *langs, int nlangs,
                    long rate, OrpOutputFn out, void *ctx);
ORP_API void orp_close(OrpEngine *e);

/* Open an engine with stdio file access below dir (as orp_stdio_io) and
 * the installed languages found there (language/00000.tts ..
 * language/00999.tts, ascending).  NULL if no language is found. */
ORP_API OrpEngine *orp_open_dir(const char *dir, long rate, OrpOutputFn out, void *ctx);

/* name of installed language i (as stored in its file, ISO 8859-1),
 * NULL if i is out of range; its id (file number) */
ORP_API const char *orp_language_name(OrpEngine *e, int i);
ORP_API long orp_language_id(OrpEngine *e, int i);
/* the vocal tracts (ORP_P_VOCAL_TRACT values 0..7) of language i that
 * have their own data, as a bit mask (bit k = vocal tract k); vocal
 * tracts not in the mask use the data of vocal tract 0 */
ORP_API int orp_vocal_tracts(OrpEngine *e, int i);

/* TTS_Speak: stop, reset, then append and start speaking. */
ORP_API int orp_speak(OrpEngine *e, const OrpCommand *cmds, unsigned long ncmds,
              const unsigned short *text, unsigned long nchars);
/* TTS_Append: add text (and commands) to the pending input. */
ORP_API int orp_append(OrpEngine *e, const OrpCommand *cmds, unsigned long ncmds,
               const unsigned short *text, unsigned long nchars);
/* TTS_SpeakAppend: speak the pending input after what is playing. */
ORP_API int orp_speak_append(OrpEngine *e);
/* TTS_Mute: stop and discard everything. */
ORP_API int orp_mute(OrpEngine *e);
/* TTS_ReadStatus: non-zero while speaking. */
ORP_API int orp_status(OrpEngine *e);

/* TTS_TTP: translate text to the phoneme strings of the three output
 * streams (0 terminated, valid until the next call).  The reserved field
 * of each command is set to the index of its phoneme in stream 0. */
ORP_API int orp_ttp(OrpEngine *e, OrpCommand *cmds, unsigned long ncmds,
            const unsigned short *text, unsigned long nchars,
            const unsigned short **ph0, const unsigned short **ph1, const unsigned short **ph2);

/* TTS_PTS: speak phoneme strings: ph0 = phonemes (stream 0 of orp_ttp),
 * ph1 = stress marks (stream 2 of orp_ttp), without the terminators.  Commands are attached to the
 * phoneme of stream 0 given by their reserved field. */
ORP_API int orp_pts(OrpEngine *e, const OrpCommand *cmds, unsigned long ncmds,
            const unsigned short *ph0, unsigned long n0, const unsigned short *ph1, unsigned long n1);

/* One tick of the 50 ms timer.  Returns non-zero while there is still
 * work (text or audio) pending. */
ORP_API int orp_tick(OrpEngine *e);

/* Current (user) value of a parameter, and its range. */
ORP_API long orp_get_param(OrpEngine *e, int param);
ORP_API int orp_param_range(OrpEngine *e, int param, long *min, long *max);
ORP_API int orp_language_count(OrpEngine *e);
ORP_API long orp_sample_rate(OrpEngine *e);

/* error codes returned by the functions above (as the original) */
#define ORP_OK 0
#define ORP_ERR_PARAM 5
#define ORP_ERR_MEMORY 6

#ifdef __cplusplus
}
#endif
#endif
