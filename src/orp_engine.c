/*
 * Orpheus TTS - engine: open/close, speak, and the 50 ms timer tick that
 * drives text processing and audio output (a3s.dll TTS_* exports).
 */
#include <string.h>
#include "orp_eng.h"
#include "orp_synth.h"

static void emit_mark(OrpEngine *e, orp_u32 a, orp_u32 b, orp_u32 c, orp_u32 d)
{
  orp_u32 m[4];
  m[0] = a; m[1] = b; m[2] = c; m[3] = d;
  if (e->sink) e->sink(e->sink_ctx, NULL, 0, m, 1);
}

/* index mark sent while idle (0x23203c23) */
void orp_audio_mark(OrpEngine *e, orp_u32 type, orp_u32 value, orp_u32 extra)
{
  emit_mark(e, type, value, extra, 0);
}

void orp_sfx_queue(OrpEngine *e, orp_s32 n)
{
  orp_sfx_enqueue(&e->sfx, n);
}

static void reset_all(OrpEngine *e)
{
  orp_params_reset(&e->params);
  orp_stage_reset_full(e->input);
  orp_translator_reset(&e->tr_main);
  orp_translator_reset(&e->tr_aux);
  orp_out_reset(e);
  orp_fg_reset(e);
  orp_synth_reset(e->syn);
  orp_sfx_reset(&e->sfx);
}

OrpEngine *orp_engine_open(const OrpIO *io, const orp_u32 *langs, int nlangs, orp_s32 rate, OrpSink sink, void *sink_ctx)
{
  OrpEngine *e = (OrpEngine *)orp_alloc(sizeof(OrpEngine));
  int i;
  if (!e) return NULL;
  e->io = *io;
  e->sink = sink;
  e->sink_ctx = sink_ctx;
  orp_fpu_set_pc(53);         /* Windows default control word 0x27f */
  for (i = 0; i < nlangs && e->ninstalled < ORP_MAX_INSTALLED; i++)
    if (orp_lang_get(e, langs[i])) e->installed[e->ninstalled++] = langs[i];
  if (!e->ninstalled) { orp_free(e); return NULL; }
  e->rate = rate;
  e->sfx_volume = 100;        /* G1f0b0 */
  e->mixvol = 40;             /* G25ac6: effects volume setting */
  orp_params_init(&e->params);
  e->params.pmax[13] = e->ninstalled - 1;
  e->syn = orp_synth_new(e, rate);
  if (!orp_translator_init(e, &e->tr_main) || !orp_translator_init(e, &e->tr_aux) || !e->syn) {
    orp_engine_close(e); return NULL;
  }
  if (!orp_out_init(e)) { orp_engine_close(e); return NULL; }
  e->input = orp_stage_new(e, ORP_ST_TEXT);
  if (!e->input) { orp_engine_close(e); return NULL; }
  orp_synth_rate(e->syn, rate);
  orp_sfx_load(e, &e->sfx, rate);   /* contains the first finit */
  e->params.pmax[14] = e->sfx.n - 2;
  emit_mark(e, 4, 1, 0, 0);
  reset_all(e);
  return e;
}

void orp_engine_close(OrpEngine *e)
{
  if (!e) return;
  orp_translator_free(&e->tr_main);
  orp_translator_free(&e->tr_aux);
  orp_stage_free(e->input);
  orp_out_free(e);
  orp_synth_free(e->syn);
  orp_sfx_free(&e->sfx);
  orp_params_free(&e->params);
  orp_lang_free_all(e);
  orp_free(e->ttp[0]); orp_free(e->ttp[1]); orp_free(e->ttp[2]);
  orp_free(e->ttpw[0]); orp_free(e->ttpw[1]); orp_free(e->ttpw[2]);
  orp_free(e->pts[0]); orp_free(e->pts[1]);
  orp_free(e);
}

int orp_engine_append(OrpEngine *e, const OrpCommand *cmds, orp_u32 ncmds,
                      const orp_u16 *text, orp_u32 n)
{
  static const orp_u16 zero = 0;
  if (ncmds && !n) { text = &zero; n = 1; }
  orp_params_append(e, cmds, ncmds);
  if (!orp_text_append(e, e->input, text, n, cmds, ncmds)) return 6;
  return 0;
}

int orp_engine_speak_append(OrpEngine *e)
{
  orp_translator_reset(&e->tr_aux);
  orp_translator_take(e, &e->tr_main, e->input);
  orp_stage_reset_full(e->input);
  return 0;
}

int orp_engine_speak(OrpEngine *e, const OrpCommand *cmds, orp_u32 ncmds,
                     const orp_u16 *text, orp_u32 n)
{
  int r;
  orp_engine_mute(e);
  r = orp_engine_append(e, cmds, ncmds, text, n);
  if (r == 0) orp_engine_speak_append(e);
  return r;
}


/* 0x2320fe30: TTS_Mute */
void orp_engine_mute(OrpEngine *e)
{
  emit_mark(e, 4, 1, 0, 0);
  reset_all(e);
}

static int busy_flag(OrpEngine *e)
{
  return e->input->count != 0 || e->tr_main.pending != 0 || e->tr_main.outn[0] != 0 ||
         e->tr_aux.outn[0] != 0 || e->out.pending != 0 || e->out.ofill != 0;
}

/* 0x2320fee0: TTS_ReadStatus (also updates the speaking flag) */
int orp_engine_status(OrpEngine *e)
{
  e->g_index_flag = busy_flag(e);
  return e->g_index_flag;
}

/* nothing left to do: no text, no units, no buffered audio, and the
 * frame generator is at rest */
int orp_engine_idle(OrpEngine *e)
{
  return !busy_flag(e) && e->fg.state == 4;
}

/* 0x232105e0: one tick of the 50 ms timer; returns non-zero while busy */
int orp_engine_tick(OrpEngine *e)
{
  int busy;
  orp_translator_tick(e, &e->tr_main, 0);
  orp_out_receive(e, &e->tr_main);
  orp_out_produce(e);
  busy = busy_flag(e);
  e->g_index_flag = busy;
  if (!busy) {
    orp_params_pop_text(&e->params, 1);
    orp_params_pop_out(e, 1);
  }
  return busy;
}

/* 0x2320ffa0: TTS_TTP - text to phoneme strings (streams 0, 1, 2).
 * The strings are 0 terminated and stay valid until the next call; the
 * reserved field of each command receives the index of its phoneme in
 * stream 0. */
int orp_engine_ttp(OrpEngine *e, OrpCommand *cmds, orp_u32 ncmds, const orp_u16 *text, orp_u32 n,
                   orp_u16 **out, orp_u32 *outn)
{
  OrpTranslator *t = &e->tr_aux;
  int k, ok;
  orp_u32 i, j;
  if (cmds) orp_params_append(e, cmds, ncmds);
  orp_translator_reset(t);
  if (!orp_text_append(e, t->s34, text, n, cmds, ncmds)) return 6;
  t->pending = t->s34->count;
  while (orp_translator_tick(e, t, 0)) ;
  ok = t->have_out == 1;
  for (k = 0; k < 3; k++) {
    orp_u32 m = ok ? t->outn[k] : 0;
    orp_u16 *p = (orp_u16 *)orp_grow(e->ttp[k], e->ttpcap[k] * sizeof(orp_u16), (m + 1) * sizeof(orp_u16));
    if (!p) return 6;
    if (m + 1 > e->ttpcap[k]) e->ttpcap[k] = m + 1;
    e->ttp[k] = p;
    for (i = 0; i < m; i++) p[i] = t->out[k][i].ph;
    p[m] = 0;
    out[k] = p;
    outn[k] = m;
  }
  if (ok) {
    t->have_out = 0;
    for (i = 0, j = 0; i < outn[0]; i++) {
      orp_u32 c;
      for (c = 0; c < t->out[0][i].f10; c++, j++) if (cmds && j < ncmds) cmds[j].reserved = i;
    }
  }
  return 0;
}

/* 0x2320a800: phoneme codes to unit records using a character table */
static void pts_records(const OrpCharTab *tab, OrpRec *r, const orp_u16 *str, orp_u32 n)
{
  orp_u32 i;
  if (!r) return;
  for (i = 0; i < n; i++, r++) {
    orp_u16 c = str[i];
    orp_s16 k = orp_bsearch16(tab->data, 6, tab->n, c);
    r->ch = c;
    if ((orp_u16)k == tab->n) { r->ph = c; r->flags = 0; }
    else { r->ph = RD16(tab->data + 6 * (orp_s32)k + 2); r->flags = RD16(tab->data + 6 * (orp_s32)k + 4); }
    r->c = 0; r->e = 0; r->f10 = 0; r->lang = 0;
  }
}

/* 0x2320a1a0: stress marks of stream 2 attached to the words of
 * stream 0.  (The original runs off the end of stream 2 when it has too
 * few marks; here records past its end read as empty.) */
static void pts_merge(OrpRec *r0, const OrpRec *r1, orp_u32 n0, orp_u32 n1)
{
  static const OrpRec zero = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
  orp_u16 dx = 0x20;
  int si = 1;
  orp_u32 i, j = 0;
  orp_s32 left = (orp_s32)n1;
#define R1 (j < n1 ? &r1[j] : &zero)
  for (i = 0; i < n0; i++) {
    orp_u16 fl;
    if (r0[i].ph == 0xff) break;
    fl = r0[i].flags;
    if (fl == 0x1000) {
      if (R1->flags == 0) {
        for (;;) {
          orp_s32 d = left--;
          if (d == 0 || j > n1) break;
          j++;
          if (R1->flags != 0) break;
        }
      }
      dx = R1->ph; j++;
      si = 0;
    } else if (fl == 0x8000) {
      if (!si) {
        if (R1->flags == 0) { dx = R1->ph; j++; left--; }
        else dx = 0x20;
        si = 1;
      }
    } else si = 0;
    r0[i].f12 = dx;
  }
#undef R1
}

/* 0x23210180 TTS_PTS / 0x232047d0: speak phoneme strings */
int orp_engine_pts(OrpEngine *e, const OrpCommand *cmds, orp_u32 ncmds,
                   const orp_u16 *s0, orp_u32 n0, const orp_u16 *s1, orp_u32 n1)
{
  OrpOut *o = &e->out;
  OrpLang *L;
  orp_u32 i;
  OrpRec *r;
  if (!n0 || !n1) return 0;
  if (o->busy) return 6;
  o->busy = 1;
  L = orp_lang_get(e, orp_lang_id_for_index(e, e->snap[e->snapcur ^ 1][13]));
  if (!L) { o->busy = 0; return 6; }
  if (n0 + 1 > e->ptscap[0]) {
    r = (OrpRec *)orp_grow(e->pts[0], e->ptscap[0] * sizeof(OrpRec), (n0 + 1) * sizeof(OrpRec));
    if (!r) { o->busy = 0; return 6; }
    e->pts[0] = r; e->ptscap[0] = n0 + 1;
  }
  if (n1 + 1 > e->ptscap[1]) {
    r = (OrpRec *)orp_grow(e->pts[1], e->ptscap[1] * sizeof(OrpRec), (n1 + 1) * sizeof(OrpRec));
    if (!r) { o->busy = 0; return 6; }
    e->pts[1] = r; e->ptscap[1] = n1 + 1;
  }
  pts_records(&L->ct[1], e->pts[0], s0, n0);
  pts_records(&L->ct[2], e->pts[1], s1, n1);
  pts_merge(e->pts[0], e->pts[1], n0, n1);
  for (i = 0; i < ncmds; i++) {
    orp_u32 k = (orp_u32)cmds[i].reserved;
    if (k >= n0) k = n0 ? n0 - 1 : 0;
    e->pts[0][k].e |= orp_param_cmdflag((orp_u32)cmds[i].param);
    e->pts[0][k].f10++;
  }
  orp_out_queue(e, e->pts[0], n0);
  o->busy = 0;
  orp_translator_reset(&e->tr_aux);
  orp_out_produce(e);
  return 0;
}
