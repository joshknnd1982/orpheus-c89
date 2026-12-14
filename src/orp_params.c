/*
 * Orpheus TTS - parameter manager (a3s.dll object at 0x2322c55c,
 * class methods 0x232034a0 .. 0x23203d80).
 *
 * Three copies of the 20 parameters are kept:
 *   user - values as requested through commands (immediately updated)
 *   cur  - values as seen by text processing (updated from FIFO qtext)
 *   out  - values as seen by audio output (updated from FIFO qout)
 */
#include <string.h>
#include "orp_eng.h"

static const orp_s32 k_defaults[ORP_NPARAMS] = {
  150, 100, 50, 0, 10, 0, 250, 100, 0, 100, 0, 0, 0, 0, 0, 0, 75, 0, 0, 100
};
static const orp_s32 k_desc[ORP_NPARAMS][3] = {
  {1, 10, 700}, {1, 50, 500}, {1, 0, 100}, {1, 0, 15}, {1, 0, 100},
  {1, 0, 1000}, {1, 0, 2000}, {1, 0, 100}, {1, 0, 7}, {1, 0, 100},
  {1, -100, 100}, {1, -100, 100}, {1, -100, 100}, {0, 0, 0}, {0, 0, 0},
  {1, 0, 1}, {1, 0, 100}, {0, 0, 1}, {2, 0, 65535}, {1, 10, 700}
};
/* flag bits merged into text records when a command is attached (0x2321f730) */
static const orp_u16 k_cmdflags[ORP_NPARAMS] = {
  0x10, 0x10, 0x10, 0x04, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
  0x40, 0x10, 0x10, 0x1f, 0x80, 0x04, 0x10, 0x10, 0x20, 0x10
};

orp_u16 orp_param_cmdflag(orp_u32 id)
{
  /* 0x23203bb0 indexes the table without a bound check */
  return id < ORP_NPARAMS ? k_cmdflags[id] : 0;
}

static void fifo_clear(OrpFifo *f) { f->n = 0; f->head = 0; }
static int fifo_push(OrpFifo *f, orp_u32 id, orp_s32 v)
{
  if (f->head + f->n >= f->cap) {
    if (f->head) {
      memmove(f->q, f->q + f->head, f->n * sizeof(OrpParamCmd));
      f->head = 0;
    }
    if (f->n >= f->cap) {
      size_t nc = f->cap ? f->cap * 2 : 64;
      OrpParamCmd *nq = (OrpParamCmd *)orp_grow(f->q, f->cap * sizeof(OrpParamCmd), nc * sizeof(OrpParamCmd));
      if (!nq) return 0;
      f->q = nq; f->cap = nc;
    }
  }
  f->q[f->head + f->n].id = id;
  f->q[f->head + f->n].value = v;
  f->n++;
  return 1;
}
static int fifo_pop(OrpFifo *f, OrpParamCmd *c)
{
  if (!f->n) { f->head = 0; return 0; }
  *c = f->q[f->head++];
  f->n--;
  if (!f->n) f->head = 0;
  return 1;
}

void orp_params_init(OrpParams *p)
{
  int i;
  memset(p, 0, sizeof(*p));
  for (i = 0; i < ORP_NPARAMS; i++) {
    p->type[i] = k_desc[i][0];
    p->pmin[i] = k_desc[i][1];
    p->pmax[i] = k_desc[i][2];
    p->user[i] = p->cur[i] = p->out[i] = k_defaults[i];
  }
}

void orp_params_free(OrpParams *p)
{
  orp_free(p->qtext.q); orp_free(p->qout.q);
  p->qtext.q = p->qout.q = NULL;
  p->qtext.cap = p->qout.cap = 0;
}

orp_s32 orp_param_clamp(const OrpParams *p, orp_u32 id, orp_s32 v)
{
  if (p->type[id] == 2) return v;
  if (v > p->pmax[id]) return p->pmax[id];
  if (v < p->pmin[id]) return p->pmin[id];
  return v;
}

/* 0x23203cd0 / 0x23203cf0 */
orp_s32 orp_param_cur(const OrpParams *p, orp_u32 id) { return p->cur[id < ORP_NPARAMS ? id : ORP_NPARAMS - 1]; }
orp_s32 orp_param_out(const OrpParams *p, orp_u32 id) { return p->out[id < ORP_NPARAMS ? id : ORP_NPARAMS - 1]; }

/* 0x23203d80: TTS_Speak resets the derived copies */
void orp_params_reset(OrpParams *p)
{
  memcpy(p->cur, p->user, sizeof(p->cur));
  memcpy(p->out, p->user, sizeof(p->out));
  fifo_clear(&p->qtext);
  fifo_clear(&p->qout);
  p->index_sent = 0; /* +0xc9c */
}

/* 0x23203bc0: commands from TTS_Append */
void orp_params_append(OrpEngine *e, const OrpCommand *cmds, orp_u32 n)
{
  OrpParams *p = &e->params;
  orp_u32 i;
  for (i = 0; i < n; i++) {
    orp_u32 id = cmds[i].param;
    orp_s32 v = cmds[i].value;
    if (id < ORP_NPARAMS) p->user[id] = orp_param_clamp(p, id, v);
    if (id == 18 && !e->g_index_flag) {
      /* the first index mark is reported to the audio layer at once */
      e->g_index_flag = 1;
      orp_audio_mark(e, 2, (orp_u32)v, 0);
    }
  }
  for (i = 0; i < n; i++) {
    fifo_push(&p->qtext, cmds[i].param, cmds[i].value);
    fifo_push(&p->qout, cmds[i].param, cmds[i].value);
  }
}

/* 0x232038d0: apply queued commands to the text processing copy */
void orp_params_pop_text(OrpParams *p, int all)
{
  OrpParamCmd c;
  while (fifo_pop(&p->qtext, &c)) {
    if (c.id < ORP_NPARAMS) p->cur[c.id] = orp_param_clamp(p, c.id, c.value);
    if (!all) break;
  }
}

/* 0x232039f0: apply queued commands to the output copy */
void orp_params_pop_out(OrpEngine *e, int all)
{
  OrpParams *p = &e->params;
  OrpParamCmd c;
  while (fifo_pop(&p->qout, &c)) {
    orp_s32 v = c.value;
    if (c.id < ORP_NPARAMS) p->out[c.id] = orp_param_clamp(p, c.id, v);
    if (c.id == 14) orp_sfx_queue(e, v + 1);
    if (c.id == 4 && v != 0) {
      orp_s32 t, k;
      if (all) t = (v > 40) ? v - 40 : 1;
      else t = v;
      k = orp_div(t - 1, 100) + 1;
      while (k-- > 0) orp_sfx_queue(e, 0);
    }
    if (!all) break;
  }
}
