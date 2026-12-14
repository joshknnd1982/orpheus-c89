/*
 * orpheus - command line front end of the Orpheus TTS library.
 *
 *   orpheus [options] [pos:param=value ...]
 *     -d DIR     Orpheus data directory (with language/ and sfx/), default "."
 *     -r RATE    sample rate, 22050 (default) or 11025
 *     -l IDS     installed language ids, comma separated, ascending
 *                (default: the language/NNNNN.tts files found in DIR
 *                for NNNNN = 0 .. 999)
 *     -f FILE    read the text from FILE (bytes are ISO 8859-1)
 *     -t TEXT    text given on the command line
 *     -o FILE    output: .wav (16 bit mono) or anything else for raw PCM
 *     -m FILE    write the index marks, one per line:
 *                "sample type value position extra"
 *
 *   Commands are TTS_Append commands: "param=value" applies at the start,
 *   "pos:param=value" at character pos.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "orpheus.h"

static FILE *g_out, *g_marks;
static unsigned long g_samples;
static int g_wav;

static void put16(FILE *f, unsigned v) { fputc((int)(v & 0xff), f); fputc((int)((v >> 8) & 0xff), f); }
static void put32(FILE *f, unsigned long v) { put16(f, (unsigned)(v & 0xffff)); put16(f, (unsigned)((v >> 16) & 0xffff)); }

static void wav_header(FILE *f, unsigned long rate, unsigned long n)
{
  fputs("RIFF", f); put32(f, 36 + 2 * n); fputs("WAVEfmt ", f);
  put32(f, 16); put16(f, 1); put16(f, 1); put32(f, rate); put32(f, rate * 2); put16(f, 2); put16(f, 16);
  fputs("data", f); put32(f, 2 * n);
}

static void output(void *ctx, const short *pcm, unsigned long n, const unsigned long *m, unsigned long nm)
{
  unsigned long i;
  (void)ctx;
  if (g_marks)
    for (i = 0; i < nm; i++)
      fprintf(g_marks, "%lu %lu %lu %lu %lu\n", g_samples, m[4 * i], m[4 * i + 1], m[4 * i + 2], m[4 * i + 3]);
  for (i = 0; i < n; i++) put16(g_out, (unsigned)(pcm[i] & 0xffff));
  g_samples += n;
}

static int read_all(const char *name, unsigned char **buf, long *len)
{
  FILE *f = fopen(name, "rb");
  long n = 0, cap = 4096;
  int c;
  unsigned char *b = (unsigned char *)malloc((size_t)cap);
  if (!f || !b) { if (f) fclose(f); free(b); return 0; }
  while ((c = fgetc(f)) != EOF) {
    if (n == cap) { unsigned char *q = (unsigned char *)realloc(b, (size_t)(cap *= 2)); if (!q) { free(b); fclose(f); return 0; } b = q; }
    b[n++] = (unsigned char)c;
  }
  fclose(f);
  *buf = b; *len = n;
  return 1;
}

int main(int argc, char **argv)
{
  const char *dir = ".", *textfile = NULL, *text = NULL, *outname = "out.wav", *marksname = NULL, *langlist = NULL;
  long rate = 22050, nchars = 0, i;
  unsigned long *langs = NULL; int nlangs = 0;
  OrpCommand *cmds; unsigned long ncmds = 0;
  unsigned char *tb = NULL; unsigned short *tw;
  OrpIO io; OrpEngine *e;
  int ai = 1, r;
  cmds = (OrpCommand *)malloc(sizeof(OrpCommand) * (size_t)(argc + 1));
  while (ai < argc && argv[ai][0] == '-' && argv[ai][1] && ai + 1 < argc) {
    char o = argv[ai][1];
    const char *v = argv[ai + 1];
    if (o == 'd') dir = v; else if (o == 'r') rate = atol(v); else if (o == 'l') langlist = v;
    else if (o == 'f') textfile = v; else if (o == 't') text = v; else if (o == 'o') outname = v;
    else if (o == 'm') marksname = v;
    else { fprintf(stderr, "unknown option %s\n", argv[ai]); return 2; }
    ai += 2;
  }
  for (; ai < argc; ai++) {
    const char *a = argv[ai], *c = strchr(a, ':'), *eq;
    cmds[ncmds].pos = c ? strtoul(a, NULL, 10) : 0;
    if (c) a = c + 1;
    eq = strchr(a, '=');
    if (!eq) { fprintf(stderr, "bad command %s\n", argv[ai]); return 2; }
    cmds[ncmds].reserved = 0;
    cmds[ncmds].param = strtoul(a, NULL, 10);
    cmds[ncmds].value = strtol(eq + 1, NULL, 10);
    ncmds++;
  }
  if (textfile) { if (!read_all(textfile, &tb, &nchars)) { fprintf(stderr, "cannot read %s\n", textfile); return 1; } }
  else if (text) { nchars = (long)strlen(text); tb = (unsigned char *)malloc((size_t)nchars + 1); memcpy(tb, text, (size_t)nchars); }
  else { fprintf(stderr, "usage: orpheus [-d dir] [-r rate] [-l ids] [-o out.wav] [-m marks] -f file|-t text [pos:param=value ...]\n"); return 2; }
  tw = (unsigned short *)malloc(sizeof(unsigned short) * (size_t)(nchars + 1));
  for (i = 0; i < nchars; i++) tw[i] = tb[i];
  orp_stdio_io(&io, dir);
  langs = (unsigned long *)malloc(sizeof(unsigned long) * 1024);
  if (langlist) {
    const char *p = langlist;
    while (*p && nlangs < 1024) { langs[nlangs++] = strtoul(p, NULL, 10); while (*p && *p != ',') p++; if (*p) p++; }
  } else {
    /* the original lists language/?????.tts in name order; C89 cannot
     * list a directory, so probe the names (language ids are telephone
     * country codes) */
    unsigned long id;
    for (id = 0; id <= 999UL && nlangs < 1024; id++) {
      char name[16]; unsigned char *d; long len;
      sprintf(name, "%05lu.tts", id);
      if (io.read_file(io.ctx, name, &d, &len)) { io.free_file(io.ctx, d); langs[nlangs++] = id; }
    }
  }
  g_wav = (long)strlen(outname) > 4 && strcmp(outname + strlen(outname) - 4, ".wav") == 0;
  g_out = fopen(outname, "wb");
  if (!g_out) { fprintf(stderr, "cannot write %s\n", outname); return 1; }
  if (g_wav) wav_header(g_out, (unsigned long)rate, 0);
  if (marksname) g_marks = fopen(marksname, "w");
  e = orp_open(&io, langs, nlangs, rate, output, NULL);
  if (!e) { fprintf(stderr, "cannot open the engine (no language files in %s?)\n", dir); return 1; }
  r = orp_speak(e, ncmds ? cmds : NULL, ncmds, tw, (unsigned long)nchars);
  if (r) { fprintf(stderr, "speak failed (%d)\n", r); return 1; }
  while (orp_tick(e)) ;
  orp_close(e);
  if (g_wav) { fseek(g_out, 0, SEEK_SET); wav_header(g_out, (unsigned long)rate, g_samples); }
  fclose(g_out);
  if (g_marks) fclose(g_marks);
  free(cmds); free(tb); free(tw); free(langs);
  return 0;
}
