/*
 * Orpheus TTS - public interface (the TTS_* exports of a3s.dll).
 */
#include <stdio.h>
#include <string.h>
#include "orp_eng.h"
#include "orp_synth.h"

typedef struct {
  OrpOutputFn fn;
  void *ctx;
  unsigned long *marks;
  orp_u32 cap;
  char *dir;                  /* owned copy (orp_open_dir) */
} Adapter;

static void adapt(void *ctx, const orp_s16 *pcm, orp_u32 n, const orp_u32 *m, orp_u32 nm)
{
  Adapter *a = (Adapter *)ctx;
  orp_u32 i;
  if (!a->fn) return;
  if (nm * 4 > a->cap) {
    unsigned long *p = (unsigned long *)orp_grow(a->marks, a->cap * sizeof(unsigned long), nm * 4 * sizeof(unsigned long));
    if (!p) nm = a->cap / 4;
    else { a->marks = p; a->cap = nm * 4; }
  }
  for (i = 0; i < nm * 4; i++) a->marks[i] = (unsigned long)m[i];
  a->fn(a->ctx, pcm, (unsigned long)n, nm ? a->marks : NULL, (unsigned long)nm);
}

OrpEngine *orp_open(const OrpIO *io, const unsigned long *langs, int nlangs,
                    long rate, OrpOutputFn out, void *ctx)
{
  Adapter *a = (Adapter *)orp_alloc(sizeof(Adapter));
  orp_u32 *ids = (orp_u32 *)orp_alloc((nlangs > 0 ? (orp_u32)nlangs : 1) * sizeof(orp_u32));
  OrpEngine *e = NULL;
  int i;
  if (a && ids) {
    a->fn = out; a->ctx = ctx;
    for (i = 0; i < nlangs; i++) ids[i] = (orp_u32)langs[i];
    e = orp_engine_open(io, ids, nlangs, (orp_s32)rate, adapt, a);
  }
  orp_free(ids);
  if (!e) orp_free(a);
  return e;
}

void orp_close(OrpEngine *e)
{
  Adapter *a;
  if (!e) return;
  a = (Adapter *)e->sink_ctx;
  orp_engine_close(e);
  if (a) { orp_free(a->marks); orp_free(a->dir); orp_free(a); }
}

OrpEngine *orp_open_dir(const char *dir, long rate, OrpOutputFn out, void *ctx)
{
  OrpIO io;
  char *d;
  unsigned long *ids;
  unsigned long id;
  int n = 0;
  OrpEngine *e;
  size_t len;
  if (!dir) return NULL;
  len = strlen(dir);
  d = (char *)orp_alloc(len + 1);
  ids = (unsigned long *)orp_alloc(1000 * sizeof(unsigned long));
  if (!d || !ids) { orp_free(d); orp_free(ids); return NULL; }
  memcpy(d, dir, len + 1);
  orp_stdio_io(&io, d);
  for (id = 0; id <= 999UL; id++) {
    char name[16];
    unsigned char *data;
    long dl;
    sprintf(name, "%05lu.tts", id);
    if (io.read_file(io.ctx, name, &data, &dl)) { io.free_file(io.ctx, data); ids[n++] = id; }
  }
  e = n ? orp_open(&io, ids, n, rate, out, ctx) : NULL;
  orp_free(ids);
  if (!e) { orp_free(d); return NULL; }
  ((Adapter *)e->sink_ctx)->dir = d;
  return e;
}

const char *orp_language_name(OrpEngine *e, int i)
{
  OrpLang *L;
  if (!e || i < 0 || i >= e->ninstalled) return NULL;
  L = orp_lang_get(e, e->installed[i]);
  return L ? L->name : NULL;
}

long orp_language_id(OrpEngine *e, int i)
{
  if (!e || i < 0 || i >= e->ninstalled) return -1;
  return (long)e->installed[i];
}

int orp_vocal_tracts(OrpEngine *e, int i)
{
  OrpLang *L;
  int k, j, m = 0;
  if (!e || i < 0 || i >= e->ninstalled) return 0;
  L = orp_lang_get(e, e->installed[i]);
  if (!L) return 0;
  for (k = 0; k < 8; k++) {
    for (j = 0; j < k; j++) if (L->lists[j].p == L->lists[k].p) break;
    if (j == k && L->lists[k].p) m |= 1 << k;
  }
  return m;
}

static int check(const OrpCommand *cmds, unsigned long ncmds, const unsigned short *text, unsigned long n)
{
  if (ncmds && !cmds) return ORP_ERR_PARAM;
  if (n && !text) return ORP_ERR_PARAM;
  return 0;
}

/* the commands and text use the engine's fixed width types */
static int conv(const OrpCommand *cmds, unsigned long ncmds, const unsigned short *text,
                unsigned long n, OrpCommand **pc, orp_u16 **pt)
{
  *pc = NULL; *pt = NULL;
  if (ncmds) {
    *pc = (OrpCommand *)orp_alloc(ncmds * sizeof(OrpCommand));
    if (!*pc) return 0;
    memcpy(*pc, cmds, ncmds * sizeof(OrpCommand));
  }
  if (n) {
    unsigned long i;
    *pt = (orp_u16 *)orp_alloc(n * sizeof(orp_u16));
    if (!*pt) { orp_free(*pc); return 0; }
    for (i = 0; i < n; i++) (*pt)[i] = (orp_u16)(text[i] & 0xffffU);
  }
  return 1;
}

int orp_append(OrpEngine *e, const OrpCommand *cmds, unsigned long ncmds,
               const unsigned short *text, unsigned long n)
{
  OrpCommand *c; orp_u16 *t; int r;
  if (!e || check(cmds, ncmds, text, n)) return ORP_ERR_PARAM;
  if (!conv(cmds, ncmds, text, n, &c, &t)) return ORP_ERR_MEMORY;
  r = orp_engine_append(e, c, (orp_u32)ncmds, t, (orp_u32)n);
  orp_free(c); orp_free(t);
  return r;
}

int orp_speak_append(OrpEngine *e)
{
  if (!e) return ORP_ERR_PARAM;
  return orp_engine_speak_append(e);
}

int orp_speak(OrpEngine *e, const OrpCommand *cmds, unsigned long ncmds,
              const unsigned short *text, unsigned long n)
{
  OrpCommand *c; orp_u16 *t; int r;
  if (!e || check(cmds, ncmds, text, n)) return ORP_ERR_PARAM;
  if (!conv(cmds, ncmds, text, n, &c, &t)) return ORP_ERR_MEMORY;
  r = orp_engine_speak(e, c, (orp_u32)ncmds, t, (orp_u32)n);
  orp_free(c); orp_free(t);
  return r;
}

int orp_mute(OrpEngine *e)
{
  if (!e) return ORP_ERR_PARAM;
  orp_engine_mute(e);
  return 0;
}

int orp_status(OrpEngine *e)
{
  if (!e) return 0;
  return orp_engine_status(e);
}

int orp_tick(OrpEngine *e)
{
  if (!e) return 0;
  orp_engine_tick(e);
  return !orp_engine_idle(e);
}

long orp_get_param(OrpEngine *e, int param)
{
  if (!e || param < 0 || param >= ORP_NPARAMS) return 0;
  return (long)e->params.user[param];
}

int orp_param_range(OrpEngine *e, int param, long *min, long *max)
{
  if (!e || param < 0 || param >= ORP_NPARAMS) return 0;
  if (min) *min = (long)e->params.pmin[param];
  if (max) *max = (long)e->params.pmax[param];
  return 1;
}

int orp_language_count(OrpEngine *e) { return e ? e->ninstalled : 0; }
long orp_sample_rate(OrpEngine *e) { return e ? (long)e->rate : 0; }

int orp_ttp(OrpEngine *e, OrpCommand *cmds, unsigned long ncmds,
            const unsigned short *text, unsigned long nchars,
            const unsigned short **ph0, const unsigned short **ph1, const unsigned short **ph2)
{
  orp_u16 *t, *o[3];
  OrpCommand *c;
  orp_u32 on[3];
  unsigned long i;
  int r;
  if (!e || check(cmds, ncmds, text, nchars)) return ORP_ERR_PARAM;
  if (!conv(cmds, ncmds, text, nchars, &c, &t)) return ORP_ERR_MEMORY;
  r = orp_engine_ttp(e, cmds ? c : NULL, (orp_u32)ncmds, t, (orp_u32)nchars, o, on);
  if (cmds) for (i = 0; i < ncmds; i++) cmds[i].reserved = c[i].reserved;
  orp_free(c); orp_free(t);
  if (r) return r;
  /* unsigned short is at least 16 bits; copy when it is wider */
  if (sizeof(unsigned short) == sizeof(orp_u16)) {
    if (ph0) *ph0 = (const unsigned short *)o[0];
    if (ph1) *ph1 = (const unsigned short *)o[1];
    if (ph2) *ph2 = (const unsigned short *)o[2];
  } else {
    int k;
    for (k = 0; k < 3; k++) {
      unsigned short *w = (unsigned short *)orp_grow(e->ttpw[k], e->ttpwn[k] * sizeof(unsigned short), (on[k] + 1) * sizeof(unsigned short));
      if (!w) return ORP_ERR_MEMORY;
      if (on[k] + 1 > e->ttpwn[k]) e->ttpwn[k] = on[k] + 1;
      e->ttpw[k] = w;
      for (i = 0; i <= on[k]; i++) w[i] = o[k][i];
    }
    if (ph0) *ph0 = e->ttpw[0];
    if (ph1) *ph1 = e->ttpw[1];
    if (ph2) *ph2 = e->ttpw[2];
  }
  return 0;
}

int orp_pts(OrpEngine *e, const OrpCommand *cmds, unsigned long ncmds,
            const unsigned short *ph0, unsigned long n0, const unsigned short *ph1, unsigned long n1)
{
  OrpCommand *c;
  orp_u16 *a, *b;
  int r;
  unsigned long i;
  if (!e || (ncmds && !cmds) || !ph0 || !ph1 || !n0 || !n1) return ORP_ERR_PARAM;
  if (!conv(cmds, ncmds, ph0, n0, &c, &a)) return ORP_ERR_MEMORY;
  b = (orp_u16 *)orp_alloc(n1 * sizeof(orp_u16));
  if (!b) { orp_free(c); orp_free(a); return ORP_ERR_MEMORY; }
  for (i = 0; i < n1; i++) b[i] = (orp_u16)(ph1[i] & 0xffffU);
  r = orp_engine_pts(e, c, (orp_u32)ncmds, a, (orp_u32)n0, b, (orp_u32)n1);
  orp_free(c); orp_free(a); orp_free(b);
  return r;
}
