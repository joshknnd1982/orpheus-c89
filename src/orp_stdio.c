/*
 * Orpheus TTS - file access through stdio.
 *
 * The original runs on Windows where file names are case insensitive;
 * the install uses names like "LANGUAGE/00001.TTS" and
 * "sfx/22kHz/Beep06.wav".  On other systems every path component is
 * tried as given, in lower case, in upper case, capitalised, and with
 * "khz" spelled "kHz".
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "orpheus.h"

#define NFORMS 5

static void form(char *d, const char *s, size_t n, int k)
{
  size_t i;
  for (i = 0; i < n; i++) {
    int c = (unsigned char)s[i];
    switch (k) {
    case 1: c = tolower(c); break;
    case 2: c = toupper(c); break;
    case 3: c = i == 0 ? toupper(c) : tolower(c); break;
    case 4: c = tolower(c); if (c == 'h' && i >= 1 && tolower((unsigned char)s[i - 1]) == 'k') c = 'H'; break;
    default: break;
    }
    d[i] = (char)c;
  }
  d[n] = 0;
}

/* try the case variants of the components of rel below the prefix in buf */
static FILE *try_open(char *buf, size_t blen, const char *rel)
{
  const char *slash = strchr(rel, '/');
  size_t n = slash ? (size_t)(slash - rel) : strlen(rel);
  int k, j;
  for (k = 0; k < NFORMS; k++) {
    FILE *f;
    form(buf + blen, rel, n, k);
    for (j = 0; j < k; j++) {              /* skip a form equal to an earlier one */
      char t[256];
      if (n >= sizeof(t)) break;
      form(t, rel, n, j);
      if (strcmp(t, buf + blen) == 0) break;
    }
    if (j < k) continue;
    if (slash) {
      buf[blen + n] = '/';
      f = try_open(buf, blen + n + 1, slash + 1);
    } else f = fopen(buf, "rb");
    if (f) return f;
  }
  return NULL;
}

static int rd(void *ctx, const char *name, unsigned char **data, long *len)
{
  const char *dir = (const char *)ctx;
  char *path, *rel;
  FILE *f;
  long n;
  size_t dl = strlen(dir), nl = strlen(name), pl;
  int tts = nl > 4 && strcmp(name + nl - 4, ".tts") == 0;
  path = (char *)malloc(dl + 2 * nl + 32);
  rel = (char *)malloc(nl + 16);
  if (!path || !rel) { free(path); free(rel); return 0; }
  strcpy(path, dir);
  if (dl && path[dl - 1] != '/' && path[dl - 1] != '\\') strcat(path, "/");
  pl = strlen(path);
  strcpy(rel, tts ? "language/" : "");
  strcat(rel, name);
  f = try_open(path, pl, rel);
  free(path);
  free(rel);
  if (!f) return 0;
  if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
  *data = (unsigned char *)malloc((size_t)n + 1);
  if (!*data) { fclose(f); return 0; }
  if (fread(*data, 1, (size_t)n, f) != (size_t)n) { free(*data); fclose(f); return 0; }
  fclose(f);
  *len = n;
  return 1;
}

static void fr(void *ctx, unsigned char *data)
{
  (void)ctx;
  free(data);
}

void orp_stdio_io(OrpIO *io, const char *dir)
{
  io->ctx = (void *)dir;
  io->read_file = rd;
  io->free_file = fr;
}
