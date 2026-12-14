/*
 * Orpheus TTS - output manager (a3s.dll object 0x2322c568, class
 * 0x232042c0 .. 0x23206460) and frame generator (object 0x2322bb30,
 * class 0x23206460 .. 0x232074d0).
 *
 * Units (phonemes) from the translator are queued here, split into
 * phrases, converted into timed segment targets, and turned into 10 ms
 * parameter frames that drive the synthesiser.
 */
#include <string.h>
#include "orp_eng.h"
#include "orp_synth.h"

#define K(hi, lo) fx_from_dbits(hi, lo)
#define C_001   K(0x3f847ae1UL, 0x47ae147bUL)   /* 0.01 */
#define C_002   K(0x3f947ae1UL, 0x47ae147bUL)   /* 0.02 */
#define C_100   K(0x40590000UL, 0)
#define C_KSPD  K(0xbf1ed729UL, 0x1499b871UL)   /* -0.000117647 */
#define C_10    K(0x40240000UL, 0)
#define C_0     K(0, 0)
#define C_1     K(0x3ff00000UL, 0)
#define C_1200  K(0x4092c000UL, 0)
#define C_8000  K(0x40bf4000UL, 0)
#define C_80    K(0x40540000UL, 0)
#define C_05    K(0x3fe00000UL, 0)
#define C_M05   K(0xbfe00000UL, 0)

static const orp_s16 k_fr_b08[16] = { 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
static const orp_s16 k_fr_b30[16] = { 250, 500, 1500, 2500, 0, 0, 0, 0, 0, 0, 0, 0, 0, 100, 133, 0 };
static orp_u8 k_seg_default[0x84];  /* G20b50, built on first use */

static const orp_u8 *seg_default(void)
{
  static int done = 0;
  static const orp_s16 v[66] = {
    100, 250, 500, 1500, 2500, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 50, 50, 50, 50, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
  if (!done) {
    int i;
    for (i = 0; i < 66; i++) { k_seg_default[2 * i] = (orp_u8)(v[i] & 0xff); k_seg_default[2 * i + 1] = (orp_u8)((v[i] >> 8) & 0xff); }
    done = 1;
  }
  return k_seg_default;
}
#define SEGW(p, off) ((orp_s16)S16(RD16((p) + (off))))

static orp_s32 tdiv(orp_s32 a, orp_s32 b) { return orp_div(a, b); }
#define SNAP(e) ((e)->snap[(e)->snapcur])     /* G20b28 */
#define SNAP2(e) ((e)->snap[(e)->snapcur ^ 1]) /* G20b2c */
#define PH(e) (&(e)->ph[(e)->phcur])           /* G20b04 */
#define PH0(e) (&(e)->ph[(e)->phb00])          /* G20b00 */

/* ------------------------------------------------------------------ */
/* small vector helpers                                                 */
/* ------------------------------------------------------------------ */
static int mk_reserve(OrpOut *o, int k, orp_u32 n)
{
  if (n + 1 > o->mkcap[k]) {
    orp_u32 nc = o->mkcap[k] ? o->mkcap[k] : 100;
    orp_u32 *p;
    while (nc < n + 1) nc *= 2;
    p = (orp_u32 *)orp_grow(o->mk[k], o->mkcap[k] * 16, nc * 16);
    if (!p) return 0;
    o->mk[k] = p; o->mkcap[k] = nc;
  }
  return 1;
}

static int tg_reserve(OrpPhrase *p, orp_u32 n)
{
  if (n + 1 > p->tcap) {
    orp_u32 nc = p->tcap ? p->tcap : 64;
    OrpTarget *t;
    while (nc < n + 1) nc *= 2;
    t = (OrpTarget *)orp_grow(p->t, p->tcap * sizeof(OrpTarget), nc * sizeof(OrpTarget));
    if (!t) return 0;
    p->t = t; p->tcap = nc;
  }
  return 1;
}

/* The unit buffer.  The original reads the records just before the
 * first one (unit[-1], unit[-2]) when it looks at the neighbours of the
 * first unit of a phrase.  That memory is the heap block header; in the
 * reference environment it holds the block size in bytes, which is the
 * largest size ever requested (blocks never shrink), rounded up to the
 * buffer's growth step of 1024 records.  Four guard records are kept in
 * front of the buffer and unit[-1].flags carries that size. */
#define U_GUARD 4
static int u_reserve(OrpOut *o, orp_u32 n)
{
  orp_u32 req = ((n * 20 + 0x4fff) / 0x5000) * 0x5000;
  if (req > o->uheap) o->uheap = req;
  n += 8;
  if (n > o->ucap) {
    orp_u32 nc = o->ucap ? o->ucap : 1024;
    OrpRec *u;
    while (nc < n) nc *= 2;
    u = (OrpRec *)orp_grow(o->ubase, (o->ucap ? o->ucap + U_GUARD : 0) * sizeof(OrpRec), (nc + U_GUARD) * sizeof(OrpRec));
    if (!u) return 0;
    o->ubase = u; o->u = u + U_GUARD; o->ucap = nc;
  }
  o->u[-1].flags = (orp_u16)(o->uheap & 0xffff);
  return 1;
}

/* 0x23205520 */
static void phrase_init(OrpPhrase *p)
{
  p->n = 2; p->total = 0; p->nacc = 0; p->acc = 0;
  p->x30 = 0; p->x34 = 0; p->x2c = 0;
  tg_reserve(p, 2);
  p->t[0].seg = 0xffff; p->t[0].dur = 10; p->t[0].x4 = 0; p->t[0].type = 0;
  p->t[1].seg = 0xffff; p->t[1].dur = 10; p->t[1].x4 = 0; p->t[1].type = 0;
}

/* ------------------------------------------------------------------ */
/* construction                                                        */
/* ------------------------------------------------------------------ */
static void pitch_init(OrpEngine *e, orp_f80 x);

/* 0x23204690 */
void orp_out_reset(OrpEngine *e)
{
  OrpOut *o = &e->out;
  o->qn = 0; o->qhead = 0;
  u_reserve(o, 0x401);
  mk_reserve(o, 0, 100); mk_reserve(o, 1, 100); mk_reserve(o, 2, 100);
  o->mkn[0] = o->mkn[1] = o->mkn[2] = 0;
  o->index = 0;
  o->cur = 0; o->prv = 0; o->nxt = 1; o->a878 = 0; o->a87c = 0; o->a880 = 1;
  o->synn = 0; o->ofill = 0;
  o->pending = 0; o->nunits = 0; o->nvoiced = 0; o->dur18 = 0;
  o->frames = 0; o->x24 = 0; o->x20 = 0; o->t1c = 0;
  o->ocap = 0x1394;
  o->active = 0; o->p2e68 = 0; o->started = 0; o->ptype = 0; o->pprev = 0;
}

/* 0x232042c0 (runs before the first finit: precision 53 on Windows) */
int orp_out_init(OrpEngine *e)
{
  OrpOut *o = &e->out;
  orp_f80 r, t, x, cur;
  int i, bp, cx;
  o->obuf = (orp_s16 *)orp_alloc(0x1394 * sizeof(orp_s16) + 16);
  if (!o->obuf) return 0;
  orp_out_reset(e);
  /* pitch table 2^(i/1200) */
  x = orp_fyl2x(fx_ldln2(), K(0x40000000UL, 0));
  x = fx_mul(x, K(0x3f4b4e81UL, 0xb4e81b4fUL));
  x = fx_mul(fx_ldl2e(), x);
  r = fx_rndint(x);
  t = fx_sub(x, r);
  t = orp_f2xm1(t);
  t = fx_add(t, fx_one());
  r = fx_scale(t, r);
  cur = C_1;
  for (i = 0; i < 1200; i++) {
    orp_f80 nx = fx_mul(cur, r);
    o->ptab[i] = fx_dbl(cur);
    cur = nx;
  }
  o->sent = 0; o->retry = 0; o->busy = 0; o->first = 1;
  o->p2e68 = 0; o->started = 0; o->ptype = 0; o->pprev = 0;
  memcpy(e->snap[0], e->params.out, sizeof(e->snap[0]));
  memcpy(e->snap[1], e->params.out, sizeof(e->snap[1]));
  e->snapcur = 1;               /* G20b28 = 0x2322bac8, G20b2c = 0x2322ba78 */
  e->phcur = 0; e->phb00 = 1;   /* G20b04 = 0x2322b9f8, G20b00 = 0x2322ba38 */
  tg_reserve(&e->ph[0], 10); tg_reserve(&e->ph[1], 10);
  e->olang = orp_lang_get(e, orp_lang_id_for_index(e, SNAP(e)[13]));
  if (e->olang) {
    for (i = 0; i < 28; i++)
      e->dfac[i] = fx_dbl(fx_mul(fx_from_int((orp_s32)RD16(e->olang->p228 + 2 * i)), C_001));
  }
  pitch_init(e, fx_dbl(fx_mul(fx_from_int(SNAP(e)[2]), C_002)));
  for (bp = 0; bp < 0x45; bp++) {
    orp_f80 v = fx_from_int(10 * (bp + 1));
    for (cx = 0; cx < 24; cx++) {
      orp_f80 d = fx_from_int(10 * (cx + 1)), res;
      if (fx_cmp(v, C_100) < 0) res = fx_div(fx_mul(d, C_100), v);
      else {
        orp_f80 q = fx_mul(fx_mul(fx_sub(v, C_100), d), C_KSPD);
        q = fx_sub(C_1, q);
        res = fx_div(d, q);
        if (fx_cmp(res, C_10) < 0) res = C_10;
      }
      e->spd[bp][cx] = fx_dbl(res);
    }
  }
  return 1;
}

void orp_out_free(OrpEngine *e)
{
  OrpOut *o = &e->out;
  int k;
  orp_free(o->qu); orp_free(o->ubase); orp_free(o->obuf);
  for (k = 0; k < 3; k++) orp_free(o->mk[k]);
  orp_free(e->ph[0].t); orp_free(e->ph[1].t);
}

/* ------------------------------------------------------------------ */
/* unit queue                                                          */
/* ------------------------------------------------------------------ */
static int q_push(OrpOut *o, const OrpRec *r)
{
  if (o->qhead + o->qn + 1 > o->qcap) {
    if (o->qhead) { memmove(o->qu, o->qu + o->qhead, o->qn * sizeof(OrpRec)); o->qhead = 0; }
    if (o->qn + 1 > o->qcap) {
      orp_u32 nc = o->qcap ? o->qcap * 2 : 1024;
      OrpRec *q = (OrpRec *)orp_grow(o->qu, o->qcap * sizeof(OrpRec), nc * sizeof(OrpRec));
      if (!q) return 0;
      o->qu = q; o->qcap = nc;
    }
  }
  o->qu[o->qhead + o->qn] = *r;
  o->qn++;
  return 1;
}
static int q_pop(OrpOut *o, OrpRec *r)
{
  if (!o->qn) { o->qhead = 0; return 0; }
  *r = o->qu[o->qhead++];
  o->qn--;
  if (!o->qn) o->qhead = 0;
  return 1;
}

/* queue units given directly (TTS_PTS) */
void orp_out_queue(OrpEngine *e, const OrpRec *r, orp_u32 n)
{
  orp_u32 i;
  for (i = 0; i < n; i++) q_push(&e->out, &r[i]);
  e->out.pending += n;
}

/* 0x23204900: take the phoneme units produced by the translator */
int orp_out_receive(OrpEngine *e, OrpTranslator *t)
{
  OrpOut *o = &e->out;
  orp_u32 i;
  if (!t->outn[0] && !t->outn[2]) return 1;
  if (o->busy) return 0;
  o->busy = 1;
  o->pending += t->outn[0];
  for (i = 0; i < t->outn[0]; i++) q_push(o, &t->out[0][i]);
  orp_translator_clear_out(t);
  o->busy = 0;
  return 1;
}

static int is_term(orp_u16 c)
{
  return c == 0x0d || c == '!' || c == ',' || c == '.' || c == ':' || c == ';' || c == '?';
}

/* 0x23204b20: start the next phrase */
static int start_phrase(OrpEngine *e, OrpPhrase *ph)
{
  OrpOut *o = &e->out;
  long w;
  o->nvoiced = 0; o->nunits = 0; o->dur18 = 0;
  if (o->started) return 0;
  u_reserve(o, o->pending + 1);
  w = 0;
  for (;;) {
    int got = q_pop(o, &o->u[w]);
    if (!got) break;
    o->nunits++;
    if (!(o->u[w].flags & 0xd000)) o->nvoiced++;
    w++;
    if (is_term(o->u[w - 1].ph)) break;
  }
  o->u[w].ph = 0xff;
  o->u[w].flags = 0;
  if (o->nunits) {
    orp_u16 c = o->u[w - 1].ph;
    o->pprev = o->ptype;
    if (c == '!') o->ptype = 2;
    else if (c == '.' || c == ':') o->ptype = 0;
    else if (c == '?') o->ptype = 1;
    else o->ptype = 3;
  } else o->ptype = 0;
  o->pending -= o->nunits;
  memcpy(SNAP(e), e->params.out, sizeof(SNAP(e)));
  memcpy(SNAP2(e), e->params.out, sizeof(SNAP2(e)));
  o->t1c = 0; o->frames = 0; o->x24 = 0; o->x20 = 0;
  o->dur18 = o->nvoiced * 80;
  o->cur = 0; o->prv = 0; o->a878 = 0; o->a87c = 0;
  o->nxt = 1; o->a880 = 1;
  switch (o->ptype) {
  case 0: o->acc = 1; break;
  case 1: o->acc = 0; break;
  case 2: o->acc = 2; break;
  default: o->acc = 1; break;
  }
  ph->x30 = 0; ph->x34 = 0;
  o->p2e58 = C_0;
  o->p2e68 = 0;
  o->t1c = 0;
  o->p2e6a = 0;
  o->started = 1;
  return o->nunits != 0;
}

/* 0x23205340: commands attached to a unit, applied at output time */
static void unit_cmds(OrpEngine *e, const OrpRec *u, OrpPhrase *ph)
{
  OrpOut *o = &e->out;
  int i;
  (void)ph;
  if (u->e != 0) {
    orp_u32 k = u->f10;
    while (k--) orp_params_pop_out(e, 0);
    if (u->e & 0x20) {
      o->index = orp_param_out(&e->params, 18);
      mk_reserve(o, 1, o->mkn[1] + 1);
      o->mk[1][4 * o->mkn[1] + 0] = 2;
      o->mk[1][4 * o->mkn[1] + 1] = (orp_u32)o->index;
      o->mk[1][4 * o->mkn[1] + 2] = 0xffffffffUL;
      o->mkn[1]++;
    }
    if (u->e & 0x40) {
      orp_s32 b = orp_param_out(&e->params, 10), l = 100, r = 100;
      if (b > 0) l = 100 - b;
      if (b < 0) r = b + 100;
      mk_reserve(o, 1, o->mkn[1] + 1);
      o->mk[1][4 * o->mkn[1] + 0] = 1;
      o->mk[1][4 * o->mkn[1] + 1] = (orp_u32)((orp_u32)l << 16) + (orp_u32)r;
      o->mk[1][4 * o->mkn[1] + 2] = 0xffffffffUL;
      o->mkn[1]++;
    }
    memcpy(SNAP2(e), e->params.out, sizeof(SNAP2(e)));
  }
  e->olang = orp_lang_get_or(e, orp_lang_id_for_index(e, SNAP2(e)[13]), e->olang);
  o->listkind = (orp_u8)(e->olang->lists[SNAP2(e)[8]].n == 1);
  for (i = 0; i < 28; i++)
    e->dfac[i] = fx_dbl(fx_mul(fx_from_int((orp_s32)RD16(e->olang->p228 + 2 * i)), C_001));
}

/* advance the unit pointers by one unit (shared by several functions) */
static int unit_advance(OrpOut *o)
{
  o->prv = o->cur;
  o->cur = o->nxt;
  if (o->u[o->cur].ph == 0xff) return 0;
  o->nxt = o->cur + 1;
  o->x24++;
  return o->u[o->nxt].ph != 0xff;
}

static void a878_advance(OrpOut *o)
{
  o->a87c = o->a878;
  o->a878 = o->a880;
  if (o->u[o->a880].ph == 0xff) return;
  for (;;) {
    o->a880++;
    o->x20++;
    if (o->u[o->a880].ph == 0xff) break;
    if (o->u[o->a880].flags & 0x5000) break;
  }
}

/* 0x232057a0: classify the position of the word in the phrase */
static void unit_class(OrpEngine *e, OrpPhrase *ph)
{
  OrpOut *o = &e->out;
  OrpRec *U = o->u;
  long a;
  orp_u32 c;
  if (ph->x30 == 0 || (U[o->a878 - 1].flags & 0x8000)) {
    if (ph->x30 != 3) {
      a = o->a878; c = 1;
      if (!(U[a].flags & 0xc000)) { while (c < o->nunits) { a++; c++; if (U[a].flags & 0xc000) break; } }
      if (U[a].flags & 0x8000) { while (c < o->nunits) { a++; c++; if (!(U[a].flags & 0x8000)) break; } }
      if (o->nunits == 0 || c == o->nunits || is_term(U[a].ph)) ph->x30 = 3;
    }
    switch (ph->x30) {
    case 0:
      if (o->frames > 0 && (U[o->a878 - 1].flags & 0x8000)) {
        ph->x30 = 1;
        a = o->a878; c = 1;
        if (!(U[a].flags & 0x8000)) { while (c < o->nunits) { a++; c++; if (U[a].flags & 0x8000) break; } }
        if (U[a].f12 == 0x7c) ph->x30 = 2;
      }
      break;
    case 1:
      a = o->a878; c = 1;
      if (!(U[a].flags & 0x8000)) { while (c < o->nunits) { a++; c++; if (U[a].flags & 0x8000) break; } }
      if (U[a].f12 == 0x7c) ph->x30 = 2;
      break;
    case 2:
      ph->x30 = 1;
      break;
    default:
      break;
    }
  }
  a = o->a880;
  if (!(U[a - 1].flags & 0x8000) && !(U[a].flags & 0x4000) && U[a].ph != 0xff) {
    if (U[o->a878 - 1].flags == 0x8000) ph->x34 = 0;
    if (U[o->a878 - 1].flags & 0x1ff) ph->x34 = 1;
  } else if (o->frames != 0 && U[o->a878 - 1].flags != 0x8000) ph->x34 = 2;
  else ph->x34 = 3;
  switch (U[o->a878].f12) {
  case '1': ph->x2c = 1; break;
  case '2': ph->x2c = 2; break;
  case '3': ph->x2c = 3; break;
  case 'A': ph->x2c = 4; break;
  default: ph->x2c = 0; break;
  }
}

/* 0x23207030: duration of one segment in ms */
static orp_s16 seg_duration(OrpEngine *e, OrpPhrase *ph, long ui, const orp_u8 *sd)
{
  OrpRec *U = e->out.u;
  orp_u16 fl = U[ui].flags, nf = U[ui + 1].flags, pf = U[ui - 1].flags, c = U[ui].c;
  int is4 = ph->x2c == 4, b10 = (ph->x2c == 4 || ph->x2c == 1), is0 = ph->x2c == 0;
  int pos23 = (ph->x34 == 2 || ph->x34 == 3), n3 = ph->x34 != 3, l13 = ph->x34 == 1;
  int last = (ph->x30 == 3) ? 1 : (is4 ? 0 : (ph->x30 == 2));
  orp_u16 m;
  orp_f80 fac, x2, x4, r, sp;
  orp_s32 v;
  if (nf & 0x1000) nf = U[ui + 2].flags;
  if (pf & 0x1000) pf = U[ui - 2].flags;
  fac = C_1;
  x2 = fx_from_int(SEGW(sd, 2));
  x4 = fx_from_int(SEGW(sd, 4));
  m = fl & 0x182;
#define FM(k) fac = fx_dbl(fx_mul(fac, e->dfac[k]))
  if (last && pos23) {
    if (m || e->g2bcbc) { fac = e->dfac[2]; e->g2bcbc = 1; }
  } else {
    e->g2bcbc = 0;
    if (m) fac = e->dfac[3];
  }
  if (!pos23 && m) FM(4);
  if (n3) FM(5);
  if ((fl & 0x40) && !(pf & 0xc000)) FM(6);
  if (!b10) {
    if (!m) {
      if ((fl & 0x4) && (nf & 0x80)) FM(9);
      else FM(10);
      goto l721e;
    }
    if (l13) FM(7); else FM(8);
  }
l721e:
  if (is4 && (fl & 0x80)) FM(11);
  if (fl & 0x80) {
    if (last) {
      if ((nf & 0x21) == 0x21) FM(12);
      else if (nf & 0x20) FM(13);
      if ((nf & 0x11) == 0x11) FM(14);
      if ((nf & 0x8) && is0) FM(15);
      if ((nf & 0x8000) && b10) FM(16);
    } else {
      if ((nf & 0x21) == 0x21) FM(17);
      else if (nf & 0x20) FM(18);
      if ((nf & 0x11) == 0x11) FM(19);
      if ((nf & 0x8) && ph->x2c != 0) FM(20);
      if (pos23 && b10) FM(21);
    }
    if (nf & 0x80) FM(22);
    if (pf & 0x80) FM(23);
  }
  if (fl & 0x40) {
    if (nf & 0x40) FM(24);
    if (pf & 0x40) FM(25);
  }
  if (c == 0x66 || c == 0x74) FM(27);
#undef FM
  x2 = fx_dbl(x2); x4 = fx_dbl(x4);
  if (is0) x4 = fx_dbl(fx_mul(x4, C_05));
  sp = fx_from_int(orp_param_out(&e->params, 0));
  r = fx_sub(x2, x4);
  r = fx_mul(r, fac);
  r = fx_add(r, x4);
  if (fx_cmp(sp, C_100) < 0) r = fx_div(fx_mul(r, C_100), sp);
  else {
    orp_f80 q = fx_mul(fx_mul(fx_sub(sp, C_100), r), C_KSPD);
    q = fx_sub(C_1, q);
    r = fx_div(r, q);
    if (fx_cmp(r, C_10) < 0) r = C_10;
  }
  r = fx_sub(r, C_M05);
  v = (orp_s32)S16(fx_ftol(r));
  return S16(tdiv(v + 5, 10) * 10);
}

static void tg_add(OrpPhrase *ph, orp_u16 seg, orp_u16 dur, int settype, orp_u32 type)
{
  tg_reserve(ph, (orp_u32)(orp_s32)ph->n + 1);
  ph->t[ph->n].seg = seg;
  ph->t[ph->n].dur = dur;
  ph->t[ph->n].x4 = 0;
  if (settype) ph->t[ph->n].type = type;
}

/* 0x232059b0: segment targets for the units of a word */
static orp_s16 build_targets(OrpEngine *e, OrpPhrase *ph)
{
  OrpOut *o = &e->out;
  OrpRec *U;
  orp_s16 cnt = 0;
  orp_u32 type = 0;
  if (o->nunits == 0) return 0;
  for (;;) {
    OrpLang *L;
    orp_s16 idx;
    U = o->u;
    if (U[o->cur].flags & 0xd000) break;
    unit_cmds(e, &U[o->cur], ph);
    L = e->olang;
    if (U[o->prv].flags != 0x1000) {
      orp_u16 nf = U[o->nxt].flags;
      if (nf == 0x1000 || nf == 0x4000) type = 2;
      else type = (nf == 0x8000) + 1;
    }
    idx = orp_bsearch16(L->ct[1].data, 6, L->ct[1].n, U[o->cur].ph);
    if ((orp_s32)idx < (orp_s32)L->ct[1].n) {
      const orp_u8 *list = L->p230;
      orp_s16 di = (orp_s16)S16(RD16(list + 2 * idx)), bx;
      orp_s32 k = 1;
      while (RD16(list + 2 * (idx + k)) == 0xffff) k++;
      bx = S16(RD16(list + 2 * (idx + k)) - 1);
      if (di != -1) {
        while (di < (orp_s16)L->w234 && di <= bx) {
          orp_s16 d;
          tg_add(ph, (orp_u16)di, 0, 1, type);
          d = seg_duration(e, ph, o->cur, L->p238 + 6 * (orp_s32)di);
          ph->t[ph->n].dur = (orp_u16)d;
          ph->total = S16(ph->total + d);
          ph->n++;
          di++;
          if (di == -1) break;
        }
      }
    }
    if (unit_advance(o)) cnt++;
    if (o->nunits > 0) o->nunits--;
    if (o->nvoiced > 0) o->nvoiced--;
    if (o->nunits == 0) break;
  }
  U = o->u;
  if (ph->x30 == 3 && (ph->x34 == 2 || ph->x34 == 3)) {
    o->p2e68 = 1;
    if (ph->total != 0)
      o->p2e50 = fx_dbl(fx_div(fx_from_int(SEGW(e->olang->p218, 8 * o->ptype + 6)), fx_from_int(ph->total)));
  }
  if (U[o->cur].flags == 0x8000) {
    orp_s16 w = S16(orp_param_out(&e->params, 5));
    if (w != 0) {
      tg_add(ph, 0xffff, (orp_u16)w, 0, 0);
      ph->n++;
    }
  }
  return cnt;
}

/* 0x23205c80: pause after a phrase */
static void pause_targets(OrpEngine *e, OrpPhrase *ph)
{
  OrpOut *o = &e->out;
  orp_s16 bx;
  if (o->u[o->cur].flags != 0x4000) return;
  unit_cmds(e, &o->u[o->cur], ph);
  if (o->ptype == 3) bx = S16(tdiv(orp_param_out(&e->params, 6) * 50, 100));
  else if (o->ptype == 4) bx = 0;
  else bx = S16(orp_param_out(&e->params, 6));
  if (bx) { tg_add(ph, 0xffff, (orp_u16)bx, 0, 0); ph->n++; }
  o->prv = o->cur;
  o->cur = o->nxt;
  if (o->u[o->cur].ph != 0xff) { o->nxt++; o->x24++; }
  if (o->nunits) o->nunits--;
}

static orp_f80 spd_scale(OrpEngine *e, orp_f80 t)  /* the wpm formula used for durations */
{
  orp_f80 sp = fx_from_int(orp_param_out(&e->params, 0));
  if (fx_cmp(sp, C_100) < 0) return fx_div(fx_mul(t, C_100), sp);
  {
    orp_f80 r = fx_sub(sp, C_100);
    r = fx_mul(r, t);
    r = fx_mul(r, C_KSPD);
    r = fx_sub(C_1, r);
    r = fx_div(t, r);
    if (fx_cmp(r, C_10) < 0) r = C_10;
    return r;
  }
}

static int sign3(orp_f80 v)
{
  int c = fx_cmp(v, C_0);
  if (c == 2) return -1;
  return c;
}

/* 0x23205d80: accent placement for the phrase */
static void accents(OrpEngine *e, OrpPhrase *ph)
{
  OrpOut *o = &e->out;
  orp_s16 bx = o->acc;
  const orp_u8 *tab = e->olang->p21c + 40 * ph->x2c;
  orp_u32 sum = 0;
  orp_s16 bp, cx;
  ph->nacc = 0; ph->acc = 0; ph->accv[0] = C_0; ph->x8 = 0;
  if (!(ph->x30 == 3 && (ph->x34 == 2 || ph->x34 == 3)))
    ph->nacc = SEGW(tab, 12 * o->acc + 4);
  cx = ph->nacc;
  if (cx == 0) { o->acc = bx; return; }
  for (bp = 0; bp < cx; bp++) {
    orp_f80 v = fx_from_int(SEGW(tab, 2 * (6 * o->acc + bp) + 6)), vd, t, r;
    orp_s32 a;
    vd = fx_dbl(v);
    bx = S16(bx + sign3(v));
    if (bx > 2) bx = 2;
    if (bx < 0) bx = 0;
    if (fx_cmp(v, C_0) == 0) t = fx_from_int(tdiv(ph->total, cx));
    else t = fx_div(o->p2e40, fx_abs(v));
    t = fx_dbl(t);
    r = spd_scale(e, t);
    a = fx_ftol(r);
    sum = U32(sum + (orp_u32)a);
    ph->acct[bp] = S16(sum);
    ph->accv[bp] = fx_flt(vd);
  }
  {
    orp_s16 total = ph->total;
    if (sum < (orp_u32)(orp_s32)total) {
      ph->x8 = S16(orp_div(S16(total - (orp_s16)sum), 2));
      o->acc = bx;
      return;
    }
    if (SEGW(tab, 0) != 0) {
      orp_f80 ratio = fx_div(fx_from_i64(0, sum), fx_from_int(total));
      orp_f80 mm = fx_dbl(fx_from_int(SEGW(tab, 2))), scale;
      orp_s16 i, b2 = 0;
      if (fx_cmp(fx_mul(ratio, C_100), mm) > 0) scale = fx_mul(mm, C_001);
      else scale = ratio;
      for (i = 2; i < ph->n; i++) {
        orp_f80 d = fx_mul(fx_from_int((orp_s16)ph->t[i].dur), scale);
        orp_s32 q = fx_ftol(d);
        ph->t[i].dur = (orp_u16)q;
        b2 = S16(b2 + q);
      }
      ph->total = b2;
    }
    bp = ph->nacc;
    bx = o->acc;
    for (cx = 0; cx < bp; cx++) {
      if (!(ph->acct[cx] < ph->total)) break;
      bx = S16(bx + sign3(ph->accv[cx]));
      if (bx > 2) bx = 2;
      if (bx < 0) bx = 0;
    }
    ph->nacc = cx;
  }
  o->acc = bx;
}

/* 0x23206090: start of the pitch contour of a phrase (argument unused) */
static void pitch_init(OrpEngine *e, orp_f80 x)
{
  OrpOut *o = &e->out;
  const orp_u8 *p = e->olang ? e->olang->p218 : NULL;
  orp_s32 d = (orp_s32)o->dur18;
  orp_f80 r, t, v4, a, b;
  (void)x;
  if (!p) return;
  if (d > 0x1388) r = fx_div(fx_from_int(SEGW(p, 8 * o->ptype)), fx_from_int(d));
  else r = fx_div(fx_from_int(SEGW(p, 8 * o->ptype + 2)), fx_from_int(d + 0x5dc));
  o->p2e48 = fx_dbl(r);
  t = fx_mul(fx_from_int(d), o->p2e48);
  v4 = fx_from_int(SEGW(p, 8 * o->ptype + 4));
  t = fx_neg(t);
  a = fx_mul(v4, C_05);
  b = fx_mul(t, C_05);
  o->p2e40 = fx_dbl(a);
  o->p2e20 = fx_dbl(t);
  o->p2e30 = fx_dbl(b);
  if (o->pprev == 3) o->p2e30 = C_0;
  o->p2e28 = fx_dbl(fx_add(o->p2e30, o->p2e40));
  o->p2e38 = fx_dbl(fx_sub(o->p2e30, o->p2e40));
}

/* 0x232061a0: pitch (Hz) of the next frame */
static orp_s32 pitch_next(OrpEngine *e, const orp_s32 *snap)
{
  OrpOut *o = &e->out;
  OrpPhrase *ph0 = PH0(e);
  orp_f80 A, X, M1, M2, y, v;
  orp_s32 n, di, m;
  orp_s16 di16;
  int neg;
  A = fx_mul(o->p2e20, C_M05);
  X = fx_sub(o->p2e30, A);
  M1 = fx_dbl(fx_from_int(snap[1]));
  M2 = fx_dbl(fx_mul(fx_from_int(snap[2]), C_002));
  if (fx_cmp(X, C_0) < 0) X = C_0;
  y = fx_from_int(snap[0]);
  if (fx_cmp(y, C_100) < 0) y = fx_div(C_8000, y);
  else {
    orp_f80 q = fx_mul(fx_mul(fx_sub(y, C_100), C_80), C_KSPD);
    q = fx_sub(C_1, q);
    y = fx_div(C_80, q);
    if (fx_cmp(y, C_10) < 0) y = C_10;
  }
  y = fx_div(C_80, y);
  y = fx_mul(y, C_10);
  o->p2e60 = fx_dbl(y);
  if (fx_cmp(y, C_1) < 0) o->p2e60 = C_1;
  n = fx_ftol(o->p2e60);
  o->dur18 = U32(o->dur18 - (orp_u32)n);
  if ((orp_s32)o->dur18 < n) o->dur18 = (orp_u32)n;
  if (o->p2e68) o->p2e48 = o->p2e50;
  else o->p2e48 = fx_dbl(fx_neg(fx_div(X, fx_from_int((orp_s32)o->dur18))));
  v = fx_add(fx_mul(o->p2e48, o->p2e60), o->p2e30);
  o->p2e30 = fx_dbl(v);
  o->p2e28 = fx_dbl(fx_add(v, o->p2e40));
  o->p2e38 = fx_dbl(fx_sub(v, o->p2e40));
  if (ph0->acc < ph0->nacc && o->t1c >= (orp_u32)(orp_s32)ph0->x8) {
    if (!o->p2e68)
      o->p2e58 = fx_dbl(fx_add(fx_mul(ph0->accv[ph0->acc], o->p2e60), o->p2e58));
    if ((orp_s32)(orp_s16)S16(o->t1c) > (orp_s32)ph0->acct[ph0->acc] + ph0->x8) ph0->acc++;
  }
  di = fx_ftol(fx_add(o->p2e58, o->p2e30));
  o->t1c = U32(o->t1c + (orp_u32)fx_ftol(o->p2e60));
  di16 = S16(di);
  if (fx_cmp(fx_from_int(di16), o->p2e28) > 0) {
    di16 = S16(fx_ftol(o->p2e28));
    o->p2e58 = o->p2e40;
  }
  m = fx_ftol(o->p2e38);
  if (di16 < S16(m)) {
    o->p2e58 = fx_dbl(fx_neg(o->p2e40));
    di16 = S16(m);
  }
  {
    orp_f80 mul = C_1, c = fx_mul(fx_from_int(di16), M2);
    neg = fx_cmp(c, C_0) < 0;
    if (neg) c = fx_abs(c);
    while (fx_cmp(c, C_1200) > 0) {
      c = fx_sub(c, C_1200);
      mul = fx_add(mul, mul);
    }
    {
      orp_s32 idx = fx_ftol(c);
      orp_f80 pv = (idx >= 0 && idx < 1200) ? o->ptab[idx] : (idx == 1200 ? o->p2e20 : C_0);
      mul = fx_mul(mul, pv);
    }
    if (neg) mul = fx_div(C_1, mul);
    mul = fx_mul(mul, M1);
    return fx_ftol(mul);
  }
}

/* 0x23205590: prepare the targets of the next phrase */
static orp_s16 process_phrase(OrpEngine *e, OrpPhrase *ph)
{
  OrpOut *o = &e->out;
  orp_s16 cnt = 0, bx;
  int k;
  for (k = 0; k < 2; k++) ph->t[k] = ph->t[ph->n - 2 + k];
  o->t1c = 0;
  ph->n = 2; ph->total = 0;
  o->p2e6a = 0;
  if (o->nunits != 0) {
    while (o->u[o->cur].flags & 0xb000) {
      unit_cmds(e, &o->u[o->cur], ph);
      if (unit_advance(o)) cnt++;
      o->nunits--;
      if (o->nunits == 0) break;
    }
  }
  o->a87c = o->a878;
  o->a880 = o->a878 = o->cur - 1;
  if (o->u[o->a880].ph != 0xff) {
    for (;;) {
      o->a880++; o->x20++;
      if (o->u[o->a880].ph == 0xff) break;
      if (o->u[o->a880].flags & 0x5000) break;
    }
  }
  bx = cnt;
  if (o->nunits != 0 && o->u[o->cur].flags != 0x4000) {
    unit_class(e, ph);
    bx = S16(build_targets(e, ph) + cnt);
    pause_targets(e, ph);
    a878_advance(o);
  } else {
    unit_class(e, ph);
    pause_targets(e, ph);
  }
  if (bx != 0) accents(e, ph);
  if (o->frames == 0) pitch_init(e, fx_dbl(fx_mul(fx_from_int(SNAP2(e)[8 / 4]), C_002)));
  o->frames++;
  return bx;
}

/* ------------------------------------------------------------------ */
/* frame generator (object 0x2322bb30)                                 */
/* ------------------------------------------------------------------ */
#define TA(p, i) SEGW(p, 0x02 + 2 * (i))   /* target value         */
#define TB(p, i) SEGW(p, 0x1c + 2 * (i))   /* locus offset         */
#define TC(p, i) SEGW(p, 0x36 + 2 * (i))   /* locus percentage     */
#define TD(p, i) SEGW(p, 0x50 + 2 * (i))   /* transition in (ms)   */
#define TE(p, i) SEGW(p, 0x6a + 2 * (i))   /* transition out (ms)  */

/* 0x23206460 */
void orp_fg_reset(OrpEngine *e)
{
  OrpFrameGen *g = &e->fg;
  const orp_u8 *d = seg_default();
  g->seg[0] = g->seg[1] = g->seg[2] = -1;
  g->x20 = -1;
  g->sp[0] = g->sp[1] = g->sp[2] = d;
  g->x24 = NULL;
  memcpy(g->t154, k_fr_b30, sizeof(g->t154));
  memcpy(g->t134, g->t154, sizeof(g->t134));
  memcpy(g->t114, g->t154, sizeof(g->t114));
  memcpy(g->frame, g->t154, sizeof(g->frame));
  memcpy(g->td4, k_fr_b08, sizeof(g->td4));
  memcpy(g->tf4, g->td4, sizeof(g->tf4));
  memcpy(g->tb4, g->td4, sizeof(g->tb4));
  g->t = 0; g->x2a = 0; g->x1c = 0; g->x1e = 0;
  g->dur[0] = g->dur[1] = 10;
  g->ti = 2;
  g->state = 4;
}

/* transition time scaled by the speech rate (part of 0x23206bd0) */
static orp_s16 trans_time(OrpEngine *e, orp_s16 d)
{
  orp_f80 x = fx_from_int(SNAP(e)[0]), v = fx_from_int((orp_s32)d + 10), r;
  orp_s16 a;
  if (fx_cmp(x, C_100) < 0) r = fx_div(fx_mul(v, C_100), x);
  else {
    r = fx_sub(x, C_100);
    r = fx_mul(r, v);
    r = fx_mul(r, C_KSPD);
    r = fx_sub(C_1, r);
    r = fx_div(v, r);
    if (fx_cmp(r, C_10) < 0) r = C_10;
  }
  a = S16(fx_ftol(r) - 10);
  if (a < d) d = S16(orp_div((orp_s32)a + 5, 10) * 10);
  return d;
}

/* 0x23210d00: linear interpolation in 1/32 steps */
static orp_s32 lerp32(orp_s32 a, orp_s32 b, orp_s32 c, orp_s32 x, orp_s32 d)
{
  orp_s32 n = (b - a) << 5, w = d - c, s = x - c;
  if (n == 0 || s == 0) return a;
  if (w <= 0) return b;
  return (orp_div(n, w) * s + (a << 5)) >> 5;
}

/* 0x23210d60: slope in 1/32 steps */
static orp_s32 slope32(orp_s32 a, orp_s32 b, orp_s32 c, orp_s32 d)
{
  orp_s32 n = (b - a) << 5, w = d - c;
  if (w <= 0) return 0;
  return orp_div(n, w);
}

/* 0x23206bd0: set up the 13 parameter tracks for the current segment */
static void fg_tracks(OrpEngine *e)
{
  OrpFrameGen *g = &e->fg;
  const orp_u8 *s0 = g->sp[0], *s1 = g->sp[1], *s2 = g->sp[2];
  const orp_u8 *lA, *lB, *lC, *lT, *rA, *rB, *rC, *rT;
  int lt_e, rt_e, i;
  g->t = 0;
  if (g->dur[0] <= 10) g->dur[0] = 10;
  if (SEGW(s0, 0) > SEGW(s1, 0)) { lA = s1; lB = s0; lC = s0; lT = s0; lt_e = 1; }
  else { lA = s0; lB = s1; lC = s1; lT = s1; lt_e = 0; }
  if (SEGW(s2, 0) > SEGW(s1, 0)) { rT = s2; rB = s2; rC = s2; rA = s1; rt_e = 1; }
  else { rT = s1; rB = s1; rC = s1; rA = s2; rt_e = 0; }
  for (i = 0; i < 13; i++) {
    orp_s16 ld, rd, st, L, R, A1;
    g->st[i] = 1;
    ld = lt_e ? TE(lT, i) : TD(lT, i);
    rd = rt_e ? TE(rT, i) : TD(rT, i);
    if (ld > 0) ld = trans_time(e, ld);
    if (rd > 0) rd = trans_time(e, rd);
    st = S16((orp_s32)g->dur[0] - ld - rd);
    L = S16(orp_div((orp_s32)TC(lC, i) * TA(lA, i), 100) + TB(lB, i));
    R = S16(orp_div((orp_s32)TC(rC, i) * TA(rA, i), 100) + TB(rB, i));
    g->t114[i] = L;
    g->t154[i] = R;
    A1 = TA(s1, i);
    g->t134[i] = A1;
    if (st > 0) {
      g->mode[i] = 2;
    } else {
      orp_s32 dl = (orp_s32)L - A1, dr = (orp_s32)R - A1;
      st = 0;
      if (ld > 0 && rd > 0 && ((dl >= 0) == (dr >= 0))) {
        orp_s32 s1v = slope32(L, A1, 0, ld), s2v = slope32(A1, R, 0, rd), den = s1v - s2v, tp;
        orp_s16 d0;
        g->mode[i] = 1;
        tp = den ? orp_div((((orp_s32)R - L) << 5) - s2v * g->dur[0], den) : 0;
        d0 = g->dur[0];
        if (!(tp > 0 && tp < d0)) {
          tp = orp_div((orp_s32)d0 - rd + ld, 2);
          if (!(tp > 0 && tp < d0)) tp = orp_div(d0, 2);
        }
        ld = S16(tp);
        rd = S16(d0 - tp);
        g->t134[i] = S16(((tp * s1v) >> 5) + L);
      } else {
        g->mode[i] = 0;
        g->t134[i] = R;
        ld = g->dur[0];
        rd = 0;
      }
    }
    g->tb4[i] = ld;
    g->tf4[i] = rd;
    g->td4[i] = st;
  }
  if (e->dbg_fg) e->dbg_fg(e->dbg_ctx, g);
}

/* 0x232069c0: phase of track i */
static void fg_phase(OrpFrameGen *g, int i)
{
  if (g->st[i] == 1) {
    if (g->t >= g->tb4[i]) {
      if (g->mode[i] == 0) g->st[i] = 1;
      else if (g->mode[i] == 1) g->st[i] = 2;
      else if (g->mode[i] == 2) g->st[i] = 3;
    }
  } else if (g->st[i] == 3) {
    if ((orp_s32)g->t >= (orp_s32)g->dur[0] - g->tf4[i]) g->st[i] = 2;
  }
}

/* 0x232068f0: interpolate the tracks for the current time */
static void fg_interp(OrpEngine *e, const orp_s32 *snap)
{
  OrpFrameGen *g = &e->fg;
  int i;
  for (i = 0; i < 13; i++) {
    fg_phase(g, i);
    switch (g->st[i]) {
    case 1: g->frame[i] = S16(lerp32(g->t114[i], g->t134[i], 0, g->t, g->tb4[i])); break;
    case 2: g->frame[i] = S16(lerp32(g->t134[i], g->t154[i], (orp_s32)g->dur[0] - g->tf4[i], g->t, g->dur[0])); break;
    case 3: g->frame[i] = g->t134[i]; break;
    default: break;
    }
    if (g->frame[i] < 0) g->frame[i] = 0;
  }
  g->frame[12] = S16(orp_div(snap[7] * (orp_s32)g->frame[12], 100));
  g->frame[15] = S16(snap[17]);
}

/* 0x23206a40: next segment target; returns 0 at the end of the speech */
static int fg_advance(OrpEngine *e, const orp_s32 *snap)
{
  OrpFrameGen *g = &e->fg;
  OrpOut *o = &e->out;
  OrpPhrase *ph = PH(e);
  orp_s32 vt;
  if (g->ti >= ph->n) {
    OrpPhrase *old = ph;
    e->phcur ^= 1;
    ph = PH(e);
    if (o->nunits == 0) {
      if (!start_phrase(e, ph)) return 0;
    }
    ph->x30 = old->x30;
    ph->x34 = old->x34;
    process_phrase(e, ph);
    g->ti = 2;
  }
  g->seg[0] = g->seg[1]; g->seg[1] = g->seg[2]; g->seg[2] = -1;
  g->sp[0] = g->sp[1]; g->sp[1] = g->sp[2]; g->sp[2] = seg_default();
  g->dur[0] = g->dur[1]; g->dur[1] = 10;
  if (ph->n > 2) {
    g->dur[1] = (orp_s16)ph->t[g->ti].dur;
    while (g->dur[1] == 0 && g->ti < ph->n - 1) {
      g->x1e = S16(g->x1e + ph->t[g->ti].x4);
      g->ti++;
      g->dur[1] = (orp_s16)ph->t[g->ti].dur;
    }
    g->x1e = S16(g->x1e + ph->t[g->ti].x4);
    vt = snap[8];
    g->seg[2] = (orp_s16)ph->t[g->ti].seg;
    if (g->seg[2] != -1) {
      const OrpLang *L = e->olang;
      orp_s32 k = SEGW(L->p238, 6 * (orp_s32)g->seg[2]);
      g->sp[2] = L->lists[vt].p + 0x84 * k;
    }
  }
  g->ti++;
  return 1;
}

static void snap_rotate(OrpEngine *e)
{
  OrpOut *o = &e->out;
  e->snapcur ^= 1;
  e->phb00 = e->phcur;
  /* marks: B -> A, B emptied */
  {
    orp_u32 *t = o->mk[0]; orp_u32 tc = o->mkcap[0];
    o->mk[0] = o->mk[1]; o->mkcap[0] = o->mkcap[1]; o->mkn[0] = o->mkn[1];
    o->mk[1] = t; o->mkcap[1] = tc; o->mkn[1] = 0;
  }
  memcpy(SNAP2(e), e->params.out, sizeof(SNAP2(e)));
}

/* 0x23206530: produce the next 10 ms frame, NULL at the end */
const orp_s16 *orp_fg_next(OrpEngine *e)
{
  OrpFrameGen *g = &e->fg;
  if (g->state == 4) g->state = 0;
  if (g->t >= g->dur[0] && g->state <= 3) {
    switch (g->state) {
    case 0:
      snap_rotate(e);
      if (!fg_advance(e, SNAP2(e))) {
        g->seg[0] = g->seg[1]; g->seg[1] = g->seg[2]; g->seg[2] = -1;
        g->sp[0] = g->sp[1]; g->sp[1] = g->sp[2]; g->sp[2] = seg_default();
        g->dur[0] = g->dur[1]; g->dur[1] = 10;
        g->state = 3;
      }
      g->x1e = (orp_s16)e->sfx.qn;
      if (g->x1e > 0) {
        g->x24 = g->sp[2]; g->sp[2] = seg_default();
        g->x20 = g->seg[2]; g->seg[2] = -1;
        g->x22 = g->dur[1]; g->dur[1] = 20;
        g->state = 1;
      } else g->x24 = NULL;
      break;
    case 1:
      g->sp[0] = g->sp[1]; g->sp[1] = g->sp[2]; g->sp[2] = seg_default();
      g->seg[0] = g->seg[1]; g->seg[1] = g->seg[2]; g->seg[2] = -1;
      g->dur[0] = g->dur[1]; g->dur[1] = 20;
      g->state = 2;
      break;
    case 2:
      g->x1c = g->x1e;
      g->sp[0] = g->sp[1]; g->sp[1] = g->sp[2]; g->sp[2] = g->x24;
      g->seg[0] = g->seg[1]; g->seg[1] = g->seg[2]; g->seg[2] = g->x20;
      g->x1e = 0;
      g->dur[0] = g->dur[1]; g->dur[1] = g->x22;
      g->x24 = NULL;
      g->state = 0;
      break;
    case 3:
      snap_rotate(e);
      g->seg[0] = g->seg[1]; g->seg[1] = g->seg[2]; g->seg[2] = -1;
      g->dur[0] = g->dur[1];
      g->sp[0] = g->sp[1]; g->sp[1] = g->sp[2]; g->sp[2] = seg_default();
      g->dur[1] = 10;
      if (g->seg[0] == -1) {
        phrase_init(PH(e));
        phrase_init(PH0(e));
        g->state = 4;
      }
      break;
    }
    fg_tracks(e);
  }
  if (g->state == 4) {
    g->t = S16(g->t + 10);
    return NULL;
  }
  {
    const orp_s32 *snap = SNAP(e);
    orp_s32 bx = (orp_s16)snap[16], di, cx;
    if (g->seg[1] == -1) { di = 100; cx = 140; }
    else {
      orp_s32 pd = (orp_s16)pitch_next(e, snap), c2 = S16(2 * pd);
      di = pd;
      cx = 2 * pd - orp_div((c2 - (pd >> 1)) * bx, 100);
    }
    g->frame[13] = S16(di);
    g->frame[14] = S16(orp_div((orp_s32)S16(cx) * 100, 60));
    fg_interp(e, snap);
    g->t = S16(g->t + 10);
    return g->frame;
  }
}

/* ------------------------------------------------------------------ */
/* audio output                                                        */
/* ------------------------------------------------------------------ */
/* 0x23204d20: append samples (scaled by vol) to the output buffer; a NULL
 * buffer or a full buffer sends the buffer to the audio device. */
int orp_out_audio(OrpEngine *e, const orp_s16 *buf, orp_s16 vol, orp_s32 n)
{
  OrpOut *o = &e->out;
  orp_s32 i;
  o->sent = 0;
  if ((orp_u32)n > o->ocap - o->ofill + 1 || n == 0 || buf == NULL) {
    if (e->sink) e->sink(e->sink_ctx, o->obuf, o->ofill, o->mk[2], o->mkn[2]);
    o->ocap = 0x1394;
    o->ofill = 0;
    o->mkn[2] = 0;
    o->sent = 1;
  }
  o->retry = 0;
  if (buf == NULL || n == 0) return 1;
  if (o->mkn[0]) {
    orp_u32 k;
    mk_reserve(o, 2, o->mkn[2] + o->mkn[0]);
    for (k = 0; k < o->mkn[0]; k++) {
      orp_u32 *d = o->mk[2] + 4 * o->mkn[2];
      d[0] = o->mk[0][4 * k];
      d[1] = o->mk[0][4 * k + 1];
      d[2] = o->ofill;
      o->mkn[2]++;
    }
    o->mkn[0] = 0;
  }
  switch (vol) {
  case 100: for (i = 0; i < n; i++) o->obuf[o->ofill++] = buf[i]; break;
  case 50: for (i = 0; i < n; i++) o->obuf[o->ofill++] = (orp_s16)(buf[i] >> 1); break;
  case 25: for (i = 0; i < n; i++) o->obuf[o->ofill++] = (orp_s16)(buf[i] >> 2); break;
  case 0: for (i = 0; i < n; i++) o->obuf[o->ofill++] = 0; break;
  default:
    for (i = 0; i < n; i++) o->obuf[o->ofill++] = (orp_s16)S16(orp_div((orp_s32)buf[i] * vol, 100));
    break;
  }
  return 1;
}

/* 0x23205120: produce audio until one buffer has been sent */
void orp_out_produce(OrpEngine *e)
{
  OrpOut *o = &e->out;
  OrpFrameGen *g = &e->fg;
  int more = 1;
  if (!(e->g2bb28 & 1)) { e->g2bb28 |= 1; e->vol = e->sfx_volume; }
  if (o->pending == 0 && o->ofill == 0 && g->state == 4) { o->active = 0; return; }
  if (o->busy) return;
  o->busy = 1;
  if (!o->active) {
    orp_fg_reset(e);
    phrase_init(PH0(e));
    phrase_init(PH(e));
    o->first = 1; o->retry = 0; o->active = 1; o->started = 0;
  }
  if (o->retry && o->synn) {
    if (!orp_out_audio(e, o->last, e->vol, o->synn)) { o->busy = 0; return; }
  }
  for (;;) {
    const orp_s16 *b;
    int r;
    if (g->x1c > 0) {
      orp_s16 cnt = 0;
      b = orp_sfx_chunk(&e->sfx, 0x400, &cnt);
      o->synn = cnt;
      o->last = b;
      if (e->sfx.pos == 0) g->x1c--;
      if (b) e->vol = S16(orp_div((orp_s32)e->sfx_volume * e->mixvol, 100));
    } else {
      const orp_s16 *f = orp_fg_next(e);
      more = f != NULL;
      e->vol = e->sfx_volume;
      if (f) {
        orp_synth_frame(e->syn, f, SNAP(e)[9], o->listkind == 0);
        o->synn = orp_synth_generate(e->syn, o->first, o->synbuf);
        o->first = 0;
        o->last = b = o->synbuf;
      } else {
        o->last = NULL; o->started = 0; o->synn = 0; b = NULL;
      }
    }
    r = orp_out_audio(e, b, e->vol, o->synn);
    if (o->sent || !r || !more) break;
  }
  o->busy = 0;
}
